#include "win32/dinput.hpp"

#include "abi/guest.hpp"
#include "abi/win32.hpp"
#include "app/config.hpp"
#include "app/wrapper.hpp"
#include "glide/glide.hpp"
#include "platform/window.hpp"
#include "win32/user32.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#include <SDL3/SDL.h>

/* Game globals exported by the generated NFS2SE.cpp. */
extern void* dword_557540;
extern void* mousePositionX;
extern void* mousePositionY;
extern void* inControlAssignMode;
extern void* inPauseMenu;

extern "C" std::int32_t wrap_stdcall2_ret(void* game, void* function, void* argument0, void* argument1);

namespace nfs::win32 {

JoystickConfig& joystickConfig()
{
    static JoystickConfig config;
    return config;
}

namespace dinput_detail {

std::int16_t convertForce(std::int32_t magnitude)
{
    return static_cast<std::int16_t>((SDL_min(magnitude, 10000) * 0x7FFF) / 10000);
}

std::uint32_t convertDuration(std::uint32_t durationMilliseconds)
{
    if (durationMilliseconds == SDL_HAPTIC_INFINITY)
    {
        return SDL_HAPTIC_INFINITY;
    }

    return durationMilliseconds / 1000;
}

std::array<std::int16_t, 3> accelerometerAxisValues(const std::array<float, 3>& acceleration, int rotationDegrees)
{
    float x = acceleration[0];
    float y = acceleration[1];
    switch (rotationDegrees)
    {
    case 90:
        x = -acceleration[1];
        y = acceleration[0];
        break;
    case 180:
        x = -acceleration[0];
        y = -acceleration[1];
        break;
    case 270:
        x = acceleration[1];
        y = -acceleration[0];
        break;
    default:
        break;
    }

    const std::array<float, 3> normalized = {
        -x / SDL_STANDARD_GRAVITY,
        y / SDL_STANDARD_GRAVITY,
        acceleration[2] / SDL_STANDARD_GRAVITY,
    };
    std::array<std::int16_t, 3> result{};
    for (std::size_t index = 0; index < result.size(); ++index)
    {
        result[index] = static_cast<std::int16_t>(std::clamp(normalized[index], -1.0F, 1.0F) * 32767.0F);
    }
    return result;
}

WindowDisplayMapping windowDisplayMapping(
    int windowWidth,
    int windowHeight,
    int pixelWidth,
    int pixelHeight,
    int displayMode,
    bool fullAspectFrame)
{
    if (windowWidth <= 0)
    {
        windowWidth = 640;
    }
    if (windowHeight <= 0)
    {
        windowHeight = 480;
    }
    if (pixelWidth <= 0)
    {
        pixelWidth = windowWidth;
    }
    if (pixelHeight <= 0)
    {
        pixelHeight = windowHeight;
    }

    const nfs::glide::DisplayRect pixelRect =
        displayMode == nfs::app::DISPLAY_MODE_WIDESCREEN && !fullAspectFrame
            ? nfs::glide::fitDisplayRect(pixelWidth, pixelHeight, false)
            : nfs::glide::displayRectForMode(pixelWidth, pixelHeight, displayMode);
    if (pixelRect.width <= 0 || pixelRect.height <= 0)
    {
        return WindowDisplayMapping{
            0.0F,
            0.0F,
            static_cast<float>(windowWidth),
            static_cast<float>(windowHeight),
            static_cast<float>(windowWidth),
            static_cast<float>(windowHeight),
        };
    }

    const float windowPerPixelX = static_cast<float>(windowWidth) / static_cast<float>(pixelWidth);
    const float windowPerPixelY = static_cast<float>(windowHeight) / static_cast<float>(pixelHeight);
    return WindowDisplayMapping{
        static_cast<float>(pixelRect.x) * windowPerPixelX,
        static_cast<float>(pixelRect.y) * windowPerPixelY,
        static_cast<float>(pixelRect.width) * windowPerPixelX,
        static_cast<float>(pixelRect.height) * windowPerPixelY,
        static_cast<float>(windowWidth),
        static_cast<float>(windowHeight),
    };
}

float windowToGameX(const WindowDisplayMapping& mapping, float windowX)
{
    return (windowX - mapping.left) * 640.0F / mapping.width;
}

float windowToGameY(const WindowDisplayMapping& mapping, float windowY)
{
    return (windowY - mapping.top) * 480.0F / mapping.height;
}

float gameToWindowX(const WindowDisplayMapping& mapping, float gameX)
{
    return mapping.left + gameX * mapping.width / 640.0F;
}

float gameToWindowY(const WindowDisplayMapping& mapping, float gameY)
{
    return mapping.top + gameY * mapping.height / 480.0F;
}

float normalizedDeltaToGameX(const WindowDisplayMapping& mapping, float deltaX)
{
    return deltaX * mapping.windowWidth * 640.0F / mapping.width;
}

float normalizedDeltaToGameY(const WindowDisplayMapping& mapping, float deltaY)
{
    return deltaY * mapping.windowHeight * 480.0F / mapping.height;
}

}

}

namespace {

using nfs::win32::JoystickConfig;
using nfs::win32::joystickConfig;

nfs::win32::dinput_detail::WindowDisplayMapping currentDisplayMapping()
{
    int windowWidth = 640;
    int windowHeight = 480;
    int pixelWidth = 640;
    int pixelHeight = 480;
    if (nfs::app::g_window)
    {
        SDL_Window* handle = nfs::app::g_window->handle();
        if (!SDL_GetWindowSize(handle, &windowWidth, &windowHeight))
        {
            windowWidth = 640;
            windowHeight = 480;
        }
        if (!SDL_GetWindowSizeInPixels(handle, &pixelWidth, &pixelHeight))
        {
            pixelWidth = windowWidth;
            pixelHeight = windowHeight;
        }
    }
    return nfs::win32::dinput_detail::windowDisplayMapping(
        windowWidth,
        windowHeight,
        pixelWidth,
        pixelHeight,
        nfs::app::g_displayMode.load(std::memory_order_relaxed),
        nfs::app::g_presentedFullAspect.load(std::memory_order_acquire));
}

constexpr std::uint32_t MOUSE_GUID = 0x6F1D2B60;
constexpr std::uint32_t JOYSTICK_GUID = 0x6F1D2B70;
constexpr std::uint32_t FORCE_CONSTANT = 0x13541C20;
constexpr std::uint32_t FORCE_SQUARE = 0x13541C22;
constexpr std::uint32_t FORCE_SPRING = 0x13541C27;

constexpr std::uint32_t DINPUT_MAGIC = 0x4944494Fu;
constexpr std::uint32_t INVALID_ARGUMENT = 0x80070057u;
constexpr std::uint32_t OUT_OF_MEMORY = 0x8007000Eu;

struct Guid
{
    std::uint32_t a;
    std::uint32_t b;
    std::uint32_t c;
    std::uint32_t d;
};

static_assert(sizeof(Guid) == 16);

struct DeviceInstance
{
    std::uint32_t size;
    Guid guidInstance;
    Guid guidProduct;
    std::uint32_t devType;
    char instanceName[nfs::abi::MAX_PATH];
    char productName[nfs::abi::MAX_PATH];
    Guid guidForceFeedbackDriver;
    std::uint16_t usagePage;
    std::uint16_t usage;
};

static_assert(sizeof(DeviceInstance) == 580);
static_assert(offsetof(DeviceInstance, guidInstance) == 4);
static_assert(offsetof(DeviceInstance, instanceName) == 40);
static_assert(offsetof(DeviceInstance, usagePage) == 576);

struct DeviceCaps
{
    std::uint32_t size;
    std::uint32_t flags;
    std::uint32_t devType;
    std::uint32_t axes;
    std::uint32_t buttons;
    std::uint32_t povCount;
    std::uint32_t forceFeedbackSamplePeriod;
    std::uint32_t forceFeedbackMinTimeResolution;
    std::uint32_t firmwareRevision;
    std::uint32_t hardwareRevision;
    std::uint32_t forceFeedbackDriverVersion;
};

static_assert(sizeof(DeviceCaps) == 44);

struct DeviceObjectInstance
{
    std::uint32_t size;
    Guid guidType;
    std::uint32_t offset;
    std::uint32_t type;
    std::uint32_t flags;
    char name[nfs::abi::MAX_PATH];
    std::uint32_t forceFeedbackMaxForce;
    std::uint32_t forceFeedbackForceResolution;
    std::uint16_t collectionNumber;
    std::uint16_t designatorIndex;
    std::uint16_t usagePage;
    std::uint16_t usage;
    std::uint32_t dimension;
    std::uint16_t exponent;
    std::uint16_t reserved;
};

static_assert(sizeof(DeviceObjectInstance) == 316);
static_assert(offsetof(DeviceObjectInstance, name) == 32);

struct PropertyHeader
{
    std::uint32_t size;
    std::uint32_t headerSize;
    std::uint32_t object;
    std::uint32_t how;
};

static_assert(sizeof(PropertyHeader) == 16);

struct PropertyDword
{
    PropertyHeader header;
    std::uint32_t data;
};

static_assert(sizeof(PropertyDword) == 20);

struct DeviceObjectData
{
    std::uint32_t offset;
    std::uint32_t data;
    std::uint32_t timestamp;
    std::uint32_t sequence;
};

static_assert(sizeof(DeviceObjectData) == 16);

struct JoyState
{
    std::int32_t axes[8];
    std::uint32_t pov[4];
    std::uint8_t buttons[32];
};

static_assert(sizeof(JoyState) == 80);
static_assert(offsetof(JoyState, pov) == 32);
static_assert(offsetof(JoyState, buttons) == 48);

struct ConstantForce
{
    std::int32_t magnitude;
};

struct PeriodicForce
{
    std::uint32_t magnitude;
    std::int32_t offset;
    std::uint32_t phase;
    std::uint32_t period;
};

struct ConditionForce
{
    std::int32_t offset;
    std::int32_t positiveCoefficient;
    std::int32_t negativeCoefficient;
    std::uint32_t positiveSaturation;
    std::uint32_t negativeSaturation;
    std::uint32_t deadBand;
};

/* Guest-visible DIEFFECT layout: all pointers are 32-bit guest addresses. */
struct EffectParameters
{
    std::uint32_t size;
    std::uint32_t flags;
    std::uint32_t duration;
    std::uint32_t samplePeriod;
    std::uint32_t gain;
    std::uint32_t triggerButton;
    std::uint32_t triggerRepeatInterval;
    std::uint32_t axesCount;
    std::uint32_t axes;
    std::uint32_t direction;
    std::uint32_t envelope;
    std::uint32_t typeSpecificParametersSize;
    std::uint32_t typeSpecificParameters;
};

static_assert(sizeof(EffectParameters) == 52);
static_assert(offsetof(EffectParameters, axes) == 32);
static_assert(offsetof(EffectParameters, direction) == 36);
static_assert(offsetof(EffectParameters, typeSpecificParameters) == 48);

enum class ObjectType : std::uint32_t
{
    Root = 1,
    Device = 2,
    Effect = 3,
};

struct ComObject
{
    explicit ComObject(ObjectType objectType)
        : type(objectType)
    {
    }

    std::uint32_t magic = DINPUT_MAGIC;
    std::uint32_t references = 1;
    ObjectType type;
};

struct RootObject final : ComObject
{
    explicit RootObject(void* gameThread)
        : ComObject(ObjectType::Root), game(gameThread)
    {
    }

    void* game;
};

struct EffectObject;

struct DeviceObject final : ComObject
{
    DeviceObject()
        : ComObject(ObjectType::Device)
    {
    }

    Guid guid{};
    std::uint32_t lastX = 0;
    std::uint32_t lastY = 0;
    std::uint8_t escapePressed = 0;
    std::uint8_t resetPressed = 0;
    std::array<std::uint8_t, 4> dpadPressed{};
    SDL_Joystick* joystick = nullptr;
    bool accelerometer = false;
    bool rumble = false;
    bool useCartesian = false;
    std::uint8_t gain = 255;
    SDL_Haptic* haptic = nullptr;
    std::vector<EffectObject*> effects;
};

struct EffectObject final : ComObject
{
    EffectObject()
        : ComObject(ObjectType::Effect)
    {
    }

    Guid guid{};
    SDL_HapticEffect effect{};
    bool playing = false;
    std::uint8_t* gain = nullptr;
    SDL_Joystick* joystick = nullptr;
    SDL_Haptic* haptic = nullptr;
    SDL_HapticEffectID effectIndex = -1;
    bool useCartesian = false;
    std::int16_t constantToSineDivider = 0;
    DeviceObject* owner = nullptr;
};

std::mutex g_objectMutex;
std::unordered_map<void*, ObjectType> g_objects;

bool registerObject(void* pointer, ObjectType type)
{
    const std::lock_guard<std::mutex> lock(g_objectMutex);
    return g_objects.emplace(pointer, type).second;
}

void unregisterObject(void* pointer)
{
    const std::lock_guard<std::mutex> lock(g_objectMutex);
    g_objects.erase(pointer);
}

std::optional<ObjectType> findObjectType(void* pointer)
{
    if (pointer == nullptr)
    {
        return std::nullopt;
    }

    const std::lock_guard<std::mutex> lock(g_objectMutex);
    const auto found = g_objects.find(pointer);
    if (found == g_objects.end())
    {
        return std::nullopt;
    }

    return found->second;
}

ComObject* findObject(void* pointer, ObjectType type)
{
    const auto found = findObjectType(pointer);
    if (!found || *found != type)
    {
        return nullptr;
    }

    return static_cast<ComObject*>(pointer);
}

template <typename T>
T* resolveObject(void* pointer, ObjectType type)
{
    return static_cast<T*>(findObject(pointer, type));
}

template <typename T, typename... Args>
T* createObject(Args&&... args)
{
    void* memory = nfs::abi::guestAlloc(sizeof(T));
    if (memory == nullptr)
    {
        return nullptr;
    }

    auto* object = new (memory) T(std::forward<Args>(args)...);
    bool registered = false;
    try
    {
        registered = registerObject(object, object->type);
    }
    catch (const std::bad_alloc&)
    {
        registered = false;
    }

    if (!registered)
    {
        object->~T();
        nfs::abi::guestFree(memory);
        return nullptr;
    }

    return object;
}

template <typename T>
void destroyObject(T* object)
{
    if (object == nullptr)
    {
        return;
    }

    const std::uint32_t handle = nfsGuestAddr(object);
    unregisterObject(object);
    object->~T();
    nfsGuestFree(handle);
}

SDL_ThreadID g_mainThread = 0;
std::atomic<void*> g_dinputGameThread{nullptr};
std::array<bool, 2> g_joystickSlotsOpen{};
std::array<SDL_JoystickID, 2> g_joystickIds{};
std::array<std::array<std::uint8_t, 32>, 2> g_buttonsPressedCount{};

#ifdef __ANDROID__
SDL_Sensor* g_accelerometerSensor = nullptr;
bool g_accelerometerTried = false;

void closeAccelerometer()
{
    if (g_accelerometerSensor != nullptr)
    {
        SDL_CloseSensor(g_accelerometerSensor);
        g_accelerometerSensor = nullptr;
    }
    g_accelerometerTried = false;
}

bool ensureAccelerometerOpen()
{
    if (g_accelerometerSensor != nullptr)
    {
        return true;
    }
    if (g_accelerometerTried)
    {
        return false;
    }
    g_accelerometerTried = true;

    if (!SDL_WasInit(SDL_INIT_SENSOR))
    {
        std::fprintf(stderr, "warning: SDL sensor subsystem is not initialized\n");
        return false;
    }

    int sensorCount = 0;
    SDL_SensorID* sensors = SDL_GetSensors(&sensorCount);
    if (sensors == nullptr)
    {
        std::fprintf(stderr, "warning: cannot enumerate Android sensors: %s\n", SDL_GetError());
        return false;
    }

    for (int i = 0; i < sensorCount; ++i)
    {
        if (SDL_GetSensorTypeForID(sensors[i]) != SDL_SENSOR_ACCEL)
        {
            continue;
        }
        g_accelerometerSensor = SDL_OpenSensor(sensors[i]);
        if (g_accelerometerSensor != nullptr)
        {
            break;
        }
        std::fprintf(stderr, "warning: cannot open Android accelerometer: %s\n", SDL_GetError());
    }

    SDL_free(sensors);
    return g_accelerometerSensor != nullptr;
}

int accelerometerRotationDegrees()
{
    const SDL_DisplayID displayId = SDL_GetPrimaryDisplay();
    if (displayId == 0)
    {
        return 0;
    }

    const SDL_DisplayOrientation natural = SDL_GetNaturalDisplayOrientation(displayId);
    const SDL_DisplayOrientation current = SDL_GetCurrentDisplayOrientation(displayId);
    int rotation = 0;
    switch (current)
    {
    case SDL_ORIENTATION_PORTRAIT:
        rotation = 0;
        break;
    case SDL_ORIENTATION_LANDSCAPE:
        rotation = 90;
        break;
    case SDL_ORIENTATION_PORTRAIT_FLIPPED:
        rotation = 180;
        break;
    case SDL_ORIENTATION_LANDSCAPE_FLIPPED:
        rotation = 270;
        break;
    default:
        return 0;
    }

    /* SDL offsets native display rotation by 90 degrees for tablets with a
     * natural landscape orientation; undo it to recover Android's
     * Display.getRotation() value. */
    if (natural == SDL_ORIENTATION_LANDSCAPE)
    {
        rotation = (rotation + 270) % 360;
    }
    return rotation;
}

std::array<std::int16_t, 3> readAccelerometerAxes()
{
    if (g_accelerometerSensor == nullptr)
    {
        return {};
    }

    std::array<float, 3> values{};
    if (!SDL_GetSensorData(g_accelerometerSensor, values.data(), static_cast<int>(values.size())))
    {
        return {};
    }
    return nfs::win32::dinput_detail::accelerometerAxisValues(values, accelerometerRotationDegrees());
}
#endif

void simulateKey(SDL_Keycode keycode, SDL_Scancode scancode, bool pressed, std::uint8_t& lastPressed)
{
    if (pressed && lastPressed == 0)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.key = keycode;
        event.key.scancode = scancode;
        SDL_PushEvent(&event);
        lastPressed = 1;
    }
    else if (!pressed && lastPressed != 0)
    {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_UP;
        event.key.key = keycode;
        event.key.scancode = scancode;
        SDL_PushEvent(&event);
        lastPressed = 0;
    }
}

void maybeInitEffect(DeviceObject* device, EffectObject* effect)
{
    if (effect->joystick != nullptr || effect->haptic != nullptr)
    {
        return;
    }

    if (device->rumble)
    {
        /* Map square and constant forces to rumble; this API is too simple to
         * combine forces smoothly, and spring effects are not supported. */
        switch (effect->guid.a)
        {
        case FORCE_CONSTANT:
        case FORCE_SQUARE:
            effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_LEFTRIGHT);
            break;
        default:
            return;
        }
        effect->joystick = device->joystick;
    }
    else if (device->haptic != nullptr)
    {
        const char* effectName = nullptr;
        const std::uint32_t query = SDL_GetHapticFeatures(device->haptic);
        switch (effect->guid.a)
        {
        case FORCE_CONSTANT:
            /* Use a sine effect instead of constant force if the device does
             * not expose a constant-force actuator. */
            if ((query & SDL_HAPTIC_CONSTANT) != 0)
            {
                effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_CONSTANT);
            }
            else if ((query & SDL_HAPTIC_SINE) != 0)
            {
                effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_SINE);
            }
            effectName = "Constant";
            break;
        case FORCE_SQUARE:
            /* SDL does not expose a square effect; sine is the closest. */
            if ((query & SDL_HAPTIC_SINE) != 0)
            {
                effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_SINE);
            }
            effectName = "Sine";
            break;
        case FORCE_SPRING:
            if ((query & SDL_HAPTIC_SPRING) != 0)
            {
                effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_SPRING);
            }
            effectName = "Spring";
            break;
        default:
            break;
        }

        const std::int32_t joystickIndex = static_cast<std::int32_t>(device->guid.b);
        if (effect->effect.type != 0)
        {
            effect->haptic = device->haptic;
            effect->useCartesian = device->useCartesian;
            if (effect->guid.a == FORCE_CONSTANT && effect->effect.type == SDL_HAPTIC_SINE)
            {
                std::printf("Effect: \"%s\" will be converted to effect: \"Sine\"\n", effectName != nullptr ? effectName : "unknown");
                std::fflush(stdout);
            }
        }
        else
        {
            std::printf("Effect: \"%s\" not found for joystick: %d\n", effectName != nullptr ? effectName : "unknown", joystickIndex);
            std::fflush(stdout);
        }
    }
}

void ensureJoystickOpen(DeviceObject* device)
{
    const std::int32_t joystickIndex = static_cast<std::int32_t>(device->guid.b);
    if (joystickIndex < 0 || joystickIndex > 1)
    {
        return;
    }
    const std::size_t slot = static_cast<std::size_t>(joystickIndex);

    SDL_Joystick* joystick = device->joystick;

    if (joystick != nullptr && !SDL_JoystickConnected(joystick))
    {
        if (device->haptic != nullptr)
        {
            std::printf("Closed haptic for joystick index: %d\n", joystickIndex);
            std::fflush(stdout);
            SDL_CloseHaptic(device->haptic);
            device->haptic = nullptr;
        }

        for (EffectObject* effect : device->effects)
        {
            std::memset(&effect->effect, 0, sizeof(SDL_HapticEffect));
            effect->playing = false;
            effect->joystick = nullptr;
            effect->haptic = nullptr;
            effect->effectIndex = -1;
        }

        SDL_CloseJoystick(joystick);
        device->joystick = nullptr;
        joystick = nullptr;
        g_joystickSlotsOpen[slot] = false;
        g_joystickIds[slot] = 0;
        device->rumble = false;

        std::printf("Closed joystick at index: %d\n", joystickIndex);
        std::fflush(stdout);
    }

#ifdef __ANDROID__
    if (device->accelerometer)
    {
        if (g_accelerometerSensor == nullptr)
        {
            device->accelerometer = false;
            g_joystickSlotsOpen[slot] = false;
            g_joystickIds[slot] = 0;
        }
    }
#endif

    if (joystick == nullptr)
    {
        if (joystickIndex == 1 && !g_joystickSlotsOpen[0])
        {
            return;
        }

        int joystickCount = 0;
        SDL_JoystickID* joysticks = SDL_GetJoysticks(&joystickCount);

#ifdef __ANDROID__
        if (device->accelerometer)
        {
            if (joystickCount == 0)
            {
                SDL_free(joysticks);
                return;
            }

            /* A real joystick takes priority over the accelerometer, matching
             * the legacy wrapper behavior. */
            std::printf("Closed joystick at index: %d\n", joystickIndex);
            std::fflush(stdout);
            device->accelerometer = false;
            g_joystickSlotsOpen[slot] = false;
            g_joystickIds[slot] = 0;
            closeAccelerometer();
        }
#endif

        if (joysticks != nullptr)
        {
            const SDL_JoystickID anotherId = g_joystickIds[static_cast<std::size_t>(1 - joystickIndex)];
            for (int i = 0; i < joystickCount; ++i)
            {
                const char* name = SDL_GetJoystickNameForID(joysticks[i]);
#ifndef __ANDROID__
                if (name != nullptr && std::strstr(name, "SynPS/2") != nullptr)
                {
                    continue;
                }
#else
                (void)name;
#endif
                if (joysticks[i] == anotherId)
                {
                    continue;
                }

                const char* path = SDL_GetJoystickPathForID(joysticks[i]);
                device->joystick = joystick = SDL_OpenJoystick(joysticks[i]);
                if (device->joystick != nullptr)
                {
                    const char* joystickName = SDL_GetJoystickName(joystick);
                    g_joystickSlotsOpen[slot] = true;
                    g_joystickIds[slot] = joysticks[i];
                    std::printf("Joystick \"%s\" opened at system index: %d at index: %d at: %s\n",
                                joystickName != nullptr ? joystickName : "(unknown)",
                                i,
                                joystickIndex,
                                path != nullptr ? path : "(unknown)");
                    std::fflush(stdout);
                }

                break;
            }
            SDL_free(joysticks);
        }

        if (joystick == nullptr)
        {
#ifdef __ANDROID__
            if (joystickIndex == 0 && joystickCount == 0 && ensureAccelerometerOpen())
            {
                device->accelerometer = true;
                g_joystickSlotsOpen[0] = false;
                g_joystickIds[0] = 0;
                std::printf("Joystick \"Android Accelerometer\" opened at index: 0\n");
                std::fflush(stdout);
            }
#endif
            return;
        }

        device->haptic = SDL_OpenHapticFromJoystick(joystick);
        if (device->haptic != nullptr)
        {
            std::printf("Haptic opened for joystick index: %d", joystickIndex);
        }
        else
        {
            /* Try to open haptics by matching the name with the joystick. */
            const char* joystickName = SDL_GetJoystickName(joystick);
            int hapticCount = 0;
            SDL_HapticID* haptics = SDL_GetHaptics(&hapticCount);
            for (int i = 0; haptics != nullptr && i < hapticCount; ++i)
            {
                if (SDL_GetHapticFromID(haptics[i]) != nullptr)
                {
                    continue;
                }

                const char* name = SDL_GetHapticNameForID(haptics[i]);
                if (name != nullptr && joystickName != nullptr && std::strcmp(name, joystickName) == 0)
                {
                    device->haptic = SDL_OpenHaptic(haptics[i]);
                    if (device->haptic != nullptr)
                    {
                        std::printf("Haptic \"%s\" opened at system index: %d for joystick index: %d", name, i, joystickIndex);
                    }
                    break;
                }
            }
            SDL_free(haptics);
        }

        if (device->haptic != nullptr)
        {
            const int hapticAxisCount = SDL_GetNumHapticAxes(device->haptic);

            if (hapticAxisCount == 1)
            {
                device->useCartesian = true;
            }
#ifdef __linux__
            else if (hapticAxisCount == 2 && SDL_GetJoystickType(joystick) == SDL_JOYSTICK_TYPE_WHEEL)
            {
                device->useCartesian = true; // Linux detects the Logitech G29 as a 2-axis haptic device.
            }
#endif
            else
            {
                device->useCartesian = false;
            }

            std::printf(", num axes: %d, %s coordinates\n", hapticAxisCount, device->useCartesian ? "cartesian" : "polar");
            std::fflush(stdout);

            if (device->gain < 100)
            {
                SDL_SetHapticGain(device->haptic, device->gain);
            }
        }
        else if (SDL_GetJoystickType(joystick) == SDL_JOYSTICK_TYPE_GAMEPAD)
        {
            const SDL_PropertiesID properties = SDL_GetJoystickProperties(joystick);
            device->rumble = properties != 0 && SDL_GetBooleanProperty(properties, SDL_PROP_JOYSTICK_CAP_RUMBLE_BOOLEAN, false);
            if (device->rumble)
            {
                std::printf("Using rumble for joystick index: %d\n", joystickIndex);
                std::fflush(stdout);
            }
        }

        for (EffectObject* effect : device->effects)
        {
            maybeInitEffect(device, effect);
        }
    }
}

void maybeRestartEffect(EffectObject* effect)
{
    if (!effect->playing)
    {
        return;
    }

    if (effect->joystick != nullptr)
    {
        const SDL_HapticLeftRight* leftRight = &effect->effect.leftright;
        const std::uint32_t gain = SDL_min(*effect->gain, 100u);
        if (gain > 0)
        {
            SDL_RumbleJoystick(effect->joystick,
                               static_cast<std::uint16_t>(leftRight->large_magnitude * gain / 100u),
                               static_cast<std::uint16_t>(leftRight->small_magnitude * gain / 100u),
                               leftRight->length);
        }
    }
    else if (effect->haptic != nullptr && effect->effectIndex >= 0)
    {
        SDL_RunHapticEffect(effect->haptic, effect->effectIndex, 1);
    }
}

void maybeStopEffect(EffectObject* effect, bool pause)
{
    if (!effect->playing)
    {
        return;
    }

    if (effect->joystick != nullptr)
    {
        SDL_RumbleJoystick(effect->joystick, 0, 0, 0);
    }
    else if (effect->haptic != nullptr && effect->effectIndex >= -1)
    {
        SDL_StopHapticEffect(effect->haptic, effect->effectIndex);
    }

    if (!pause)
    {
        effect->playing = false;
    }
}

void setEffect(EffectObject* effect, const EffectParameters& parameters)
{
    const std::uint32_t length = nfs::win32::dinput_detail::convertDuration(parameters.duration);
    switch (effect->guid.a)
    {
    case FORCE_CONSTANT: {
        const auto* constant = static_cast<const ConstantForce*>(nfsGuestPtr(parameters.typeSpecificParameters));
        switch (effect->effect.type)
        {
        case SDL_HAPTIC_CONSTANT: {
            SDL_HapticConstant* sdlConstant = &effect->effect.constant;
            sdlConstant->length = length;
            sdlConstant->level = nfs::win32::dinput_detail::convertForce(constant->magnitude);
            if (effect->useCartesian)
            {
                sdlConstant->direction.type = SDL_HAPTIC_CARTESIAN;
                const auto* directionValues = static_cast<const std::uint32_t*>(nfsGuestPtr(parameters.direction));
                const std::int32_t direction = static_cast<std::int32_t>(directionValues[0] / 100);
                if (direction > 0 && direction < 180)
                {
                    std::int32_t temporary = direction;
                    if (temporary > 90)
                    {
                        temporary = 180 - temporary;
                    }
                    sdlConstant->level = static_cast<std::int16_t>(sdlConstant->level * temporary / 90);
                    sdlConstant->direction.dir[0] = 1;
                }
                else if (direction > 180 && direction < 360)
                {
                    std::int32_t temporary = direction - 180;
                    if (temporary > 90)
                    {
                        temporary = 180 - temporary;
                    }
                    sdlConstant->level = static_cast<std::int16_t>(sdlConstant->level * temporary / 90);
                    sdlConstant->direction.dir[0] = -1;
                }
                else if ((SDL_GetHapticFeatures(effect->haptic) & SDL_HAPTIC_SINE) != 0)
                {
                    /* At 0 or 180 degrees the direction cannot be determined;
                     * use a sine force instead. */
                    const SDL_HapticEffect backup = effect->effect;
                    std::memset(&effect->effect, 0, sizeof(SDL_HapticEffect));
                    effect->effect.type = static_cast<SDL_HapticEffectType>(SDL_HAPTIC_SINE);
                    effect->constantToSineDivider = 2;
                    setEffect(effect, parameters);
                    effect->constantToSineDivider = 0;
                    effect->effect = backup;
                    return;
                }
                else
                {
                    /* Disable the effect if sine is unavailable at 0/180. */
                    sdlConstant->level = 0;
                }
            }
            else
            {
                sdlConstant->direction.type = SDL_HAPTIC_POLAR;
                const auto* directionValues = static_cast<const std::uint32_t*>(nfsGuestPtr(parameters.direction));
                sdlConstant->direction.dir[0] = static_cast<std::int32_t>(directionValues[0]);
            }
            break;
        }
        case SDL_HAPTIC_SINE: {
            /* Convert constant force to sine force. */
            SDL_HapticPeriodic* sdlPeriodic = &effect->effect.periodic;
            sdlPeriodic->length = length;
            sdlPeriodic->period = 75;
            sdlPeriodic->magnitude = nfs::win32::dinput_detail::convertForce(constant->magnitude);
            if (effect->constantToSineDivider > 0)
            {
                sdlPeriodic->magnitude = static_cast<std::int16_t>(sdlPeriodic->magnitude / effect->constantToSineDivider);
            }
            sdlPeriodic->direction.type = SDL_HAPTIC_CARTESIAN;
            break;
        }
        case SDL_HAPTIC_LEFTRIGHT: {
            SDL_HapticLeftRight* leftRight = &effect->effect.leftright;
            leftRight->length = length;
            leftRight->large_magnitude = static_cast<std::uint16_t>(nfs::win32::dinput_detail::convertForce(SDL_abs(constant->magnitude)));
            leftRight->small_magnitude = leftRight->large_magnitude;
            break;
        }
        default:
            break;
        }
        break;
    }
    case FORCE_SQUARE: {
        const auto* periodic = static_cast<const PeriodicForce*>(nfsGuestPtr(parameters.typeSpecificParameters));
        switch (effect->effect.type)
        {
        case SDL_HAPTIC_SINE: {
            SDL_HapticPeriodic* sdlPeriodic = &effect->effect.periodic;
            sdlPeriodic->length = length;
            sdlPeriodic->period = static_cast<std::uint16_t>(nfs::win32::dinput_detail::convertDuration(periodic->period));
            sdlPeriodic->magnitude = nfs::win32::dinput_detail::convertForce(static_cast<std::int32_t>(periodic->magnitude));
            sdlPeriodic->offset = nfs::win32::dinput_detail::convertForce(periodic->offset);
            sdlPeriodic->phase = static_cast<std::uint16_t>(periodic->phase);
            sdlPeriodic->direction.type = SDL_HAPTIC_CARTESIAN;
            break;
        }
        case SDL_HAPTIC_LEFTRIGHT: {
            SDL_HapticLeftRight* leftRight = &effect->effect.leftright;
            leftRight->length = length;
            leftRight->large_magnitude = static_cast<std::uint16_t>(nfs::win32::dinput_detail::convertForce(static_cast<std::int32_t>(periodic->magnitude)));
            leftRight->small_magnitude = leftRight->large_magnitude;
            break;
        }
        default:
            break;
        }
        break;
    }
    case FORCE_SPRING: {
        const auto* condition = static_cast<const ConditionForce*>(nfsGuestPtr(parameters.typeSpecificParameters));
        SDL_HapticCondition* sdlCondition = &effect->effect.condition;
        sdlCondition->length = length;
        sdlCondition->center[0] = nfs::win32::dinput_detail::convertForce(condition[0].offset);
        const std::int32_t value = static_cast<std::int32_t>(SDL_abs(sdlCondition->center[0]));
        sdlCondition->right_sat[0] = static_cast<std::uint16_t>(value * 2);
        sdlCondition->left_sat[0] = static_cast<std::uint16_t>(value * 2);
        sdlCondition->right_coeff[0] = static_cast<std::int16_t>(value);
        sdlCondition->left_coeff[0] = static_cast<std::int16_t>(value);
        sdlCondition->direction.type = effect->useCartesian ? SDL_HAPTIC_CARTESIAN : SDL_HAPTIC_POLAR;
        break;
    }
    default:
        break;
    }

    if (effect->haptic != nullptr)
    {
        if (effect->effectIndex >= 0 && !SDL_UpdateHapticEffect(effect->haptic, effect->effectIndex, &effect->effect))
        {
            /* Usually happens when the effect type changed. */
            SDL_DestroyHapticEffect(effect->haptic, effect->effectIndex);
            effect->effectIndex = -1;
        }
        if (effect->effectIndex < 0)
        {
            effect->effectIndex = SDL_CreateHapticEffect(effect->haptic, &effect->effect);
            if (effect->effectIndex < 0)
            {
                std::printf("%s (effect type: 0x%.2X)\n", SDL_GetError(), static_cast<unsigned int>(effect->effect.type));
                std::fflush(stdout);
            }
        }
    }
}

void detachEffect(EffectObject* effect)
{
    DeviceObject* owner = effect->owner;
    if (owner != nullptr)
    {
        std::vector<EffectObject*>& effects = owner->effects;
        for (std::size_t i = 0; i < effects.size(); ++i)
        {
            if (effects[i] == effect)
            {
                effects[i] = effects.back();
                effects.pop_back();
                break;
            }
        }
        effect->owner = nullptr;
    }
}

void destroyEffect(EffectObject* effect)
{
    detachEffect(effect);
    maybeStopEffect(effect, false);
    destroyObject(effect);
}

}

namespace nfs::win32 {

void shutdownDirectInput()
{
    std::vector<std::pair<void*, ObjectType>> objects;
    {
        const std::lock_guard<std::mutex> lock(g_objectMutex);
        objects.reserve(g_objects.size());
        for (const auto& [pointer, type] : g_objects)
        {
            objects.emplace_back(pointer, type);
        }
    }

    /* Devices own their effects, so destroy them first while the joystick and
     * haptic handles are still open for stopping active effects. */
    for (const auto& [pointer, type] : objects)
    {
        if (type != ObjectType::Device || findObject(pointer, ObjectType::Device) == nullptr)
        {
            continue;
        }

        auto* device = static_cast<DeviceObject*>(pointer);
        while (!device->effects.empty())
        {
            destroyEffect(device->effects.back());
        }

        if (device->guid.a == JOYSTICK_GUID)
        {
            if (device->haptic != nullptr)
            {
                SDL_CloseHaptic(device->haptic);
                device->haptic = nullptr;
            }
            if (device->joystick != nullptr)
            {
                SDL_CloseJoystick(device->joystick);
                device->joystick = nullptr;
            }
            device->accelerometer = false;

            const std::int32_t joystickIndex = static_cast<std::int32_t>(device->guid.b);
            if (joystickIndex >= 0 && joystickIndex <= 1)
            {
                g_joystickSlotsOpen[static_cast<std::size_t>(joystickIndex)] = false;
                g_joystickIds[static_cast<std::size_t>(joystickIndex)] = 0;
            }
        }

        destroyObject(device);
    }

    for (const auto& [pointer, type] : objects)
    {
        if (type == ObjectType::Effect && findObject(pointer, ObjectType::Effect) != nullptr)
        {
            destroyEffect(static_cast<EffectObject*>(pointer));
        }
    }

    for (const auto& [pointer, type] : objects)
    {
        if (type == ObjectType::Root && findObject(pointer, ObjectType::Root) != nullptr)
        {
            destroyObject(static_cast<RootObject*>(pointer));
        }
    }

#ifdef __ANDROID__
    closeAccelerometer();
#endif
    g_joystickSlotsOpen = {};
    g_joystickIds = {};
    g_buttonsPressedCount = {};
    g_mainThread = 0;
    g_dinputGameThread.store(nullptr, std::memory_order_release);
}

}

extern "C" {

std::int32_t GetCapabilities(void* thisPointer, void* deviceCapsPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr || deviceCapsPointer == nullptr)
    {
        return 0;
    }

    if (device->guid.a == JOYSTICK_GUID)
    {
        auto* caps = static_cast<DeviceCaps*>(deviceCapsPointer);
        std::memset(&caps->flags, 0, sizeof(DeviceCaps) - sizeof(std::uint32_t));
        caps->flags = 0x100; // DIDC_FORCEFEEDBACK
        caps->buttons = 32;
        caps->axes = 6;
    }

    return 0;
}

std::int32_t SetProperty(void* thisPointer, void* propertyGuid, void* propertyHeaderPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr)
    {
        return 0;
    }

    /* DIPROP_FFGAIN is a marker value (7), not a real GUID pointer. */
    if (propertyGuid == nfsGuestPtr(7) && propertyHeaderPointer != nullptr)
    {
        const auto* property = static_cast<const PropertyDword*>(propertyHeaderPointer);
        device->gain = static_cast<std::uint8_t>(property->data / 100);
        if (device->haptic != nullptr)
        {
            SDL_SetHapticGain(device->haptic, device->gain);
        }
    }

    return 0;
}

std::int32_t Acquire(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t Unacquire(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t GetDeviceState(void* thisPointer, std::int32_t dataSize, void* dataPointer)
{
#ifdef __ANDROID__
    nfs::win32::pumpEvents();
#endif
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    if (dataPointer == nullptr || dataSize != static_cast<std::int32_t>(sizeof(JoyState)))
    {
        return 0;
    }

    auto* state = static_cast<JoyState*>(dataPointer);
    /* Always write a neutral state: the game reads this buffer unconditionally
     * after the call and treats stale values as controller activity. */
    std::memset(state, 0, sizeof(*state));
    SDL_memset4(state->axes, 0x8000, 8);
    SDL_memset4(state->pov, 0xFFFFFFFFu, 4);

    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr)
    {
        return 0;
    }

    if (device->guid.a != JOYSTICK_GUID)
    {
        return 0;
    }

    SDL_Joystick* joystick = device->joystick;
    const bool accelerometer = device->accelerometer;
    if (joystick == nullptr && !accelerometer)
    {
        return 0;
    }

    const std::int32_t joystickIndex = static_cast<std::int32_t>(device->guid.b);
    if (joystickIndex < 0 || joystickIndex > 1)
    {
        return 0;
    }

    std::array<std::int16_t, 3> accelerometerAxes{};
#ifdef __ANDROID__
    if (accelerometer)
    {
        accelerometerAxes = readAccelerometerAxes();
    }
#endif

    const JoystickConfig& config = joystickConfig();
    int buttonCount = accelerometer ? 0 : std::min(SDL_GetNumJoystickButtons(joystick), 32);
    const int axisCount = accelerometer ? 3 : std::min(SDL_GetNumJoystickAxes(joystick), 6);
    const int hatCount = accelerometer ? 0 : SDL_GetNumJoystickHats(joystick);

    if (config.escapeButton[static_cast<std::size_t>(joystickIndex)] >= 0 && config.escapeButton[static_cast<std::size_t>(joystickIndex)] < buttonCount)
    {
        const int button = config.escapeButton[static_cast<std::size_t>(joystickIndex)];
        simulateKey(SDLK_ESCAPE, SDL_SCANCODE_ESCAPE, SDL_GetJoystickButton(joystick, button), device->escapePressed);
    }
    if (config.resetButton[static_cast<std::size_t>(joystickIndex)] >= 0 && config.resetButton[static_cast<std::size_t>(joystickIndex)] < buttonCount)
    {
        const int button = config.resetButton[static_cast<std::size_t>(joystickIndex)];
        simulateKey(static_cast<SDL_Keycode>(static_cast<SDL_Keycode>(SDLK_F11) + static_cast<SDL_Keycode>(joystickIndex)),
                    static_cast<SDL_Scancode>(static_cast<SDL_Scancode>(SDL_SCANCODE_F11) + static_cast<SDL_Scancode>(joystickIndex)),
                    SDL_GetJoystickButton(joystick, button),
                    device->resetPressed);
    }

    if (hatCount > 0)
    {
        std::array<std::uint8_t, 4> pressed{};
        switch (SDL_GetJoystickHat(joystick, 0))
        {
        case SDL_HAT_CENTERED:
            break;
        case SDL_HAT_UP:
            pressed[3] = 1;
            buttonCount = 0;
            break;
        case SDL_HAT_RIGHT:
            pressed[0] = 1;
            buttonCount = 0;
            break;
        case SDL_HAT_DOWN:
            pressed[2] = 1;
            buttonCount = 0;
            break;
        case SDL_HAT_LEFT:
            pressed[1] = 1;
            buttonCount = 0;
            break;
        default:
            buttonCount = 0;
            break;
        }
        for (int i = 0; i < 4; ++i)
        {
            simulateKey(static_cast<SDL_Keycode>(static_cast<SDL_Keycode>(SDLK_RIGHT) + static_cast<SDL_Keycode>(i)),
                        static_cast<SDL_Scancode>(static_cast<SDL_Scancode>(SDL_SCANCODE_RIGHT) + static_cast<SDL_Scancode>(i)),
                        pressed[static_cast<std::size_t>(i)] != 0,
                        device->dpadPressed[static_cast<std::size_t>(i)]);
        }
    }
    else
    {
        for (int i = 0; i < 4; ++i)
        {
            const int button = config.dpadButtons[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(i)];
            if (button >= 0 && button < buttonCount)
            {
                simulateKey(static_cast<SDL_Keycode>(static_cast<SDL_Keycode>(SDLK_RIGHT) + static_cast<SDL_Keycode>(i)),
                            static_cast<SDL_Scancode>(static_cast<SDL_Scancode>(SDL_SCANCODE_RIGHT) + static_cast<SDL_Scancode>(i)),
                            SDL_GetJoystickButton(joystick, button),
                            device->dpadPressed[static_cast<std::size_t>(i)]);
            }
        }
    }

    /* Delay the button state in control-assign mode so an axis that doubles as
     * a button is detected first. */
    std::uint8_t assignMode = 0;
    if (inControlAssignMode != nullptr)
    {
        assignMode = *static_cast<const std::uint8_t*>(inControlAssignMode);
    }
    const bool delayButtons = assignMode != 0;

    for (int i = 0; i < buttonCount; ++i)
    {
        bool ignore = false;
        if (i == config.escapeButton[static_cast<std::size_t>(joystickIndex)] || i == config.resetButton[static_cast<std::size_t>(joystickIndex)])
        {
            ignore = true;
        }
        else
        {
            for (int j = 0; j < 4; ++j)
            {
                if (i == config.dpadButtons[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(j)])
                {
                    ignore = true;
                }
            }
        }

        if (!ignore)
        {
            constexpr std::uint8_t MaxPressedCount = 50;
            const std::uint8_t pressed = SDL_GetJoystickButton(joystick, i) ? 1 : 0;
            std::uint8_t& pressedCount = g_buttonsPressedCount[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(i)];
            if (pressed != 0)
            {
                if (delayButtons && pressedCount < MaxPressedCount)
                {
                    ++pressedCount;
                }
            }
            else if (pressedCount > 0)
            {
                --pressedCount;
            }

            if ((!delayButtons && pressedCount == 0) || pressedCount == MaxPressedCount)
            {
                state->buttons[i] = static_cast<std::uint8_t>(pressed << 7);
            }
        }
    }

    std::uint32_t inPause = 0;
    if (inPauseMenu != nullptr)
    {
        inPause = *static_cast<const std::uint32_t*>(inPauseMenu);
    }
    const bool isGameThread = (g_mainThread != SDL_GetCurrentThreadID());
    const bool menuActive = !isGameThread || inPause != 0;
    if (delayButtons || !menuActive || (hatCount <= 0 && !config.disableAxesInMenu))
    {
        for (int i = 0; i < axisCount; ++i)
        {
            const std::int32_t mappedAxis = config.axes[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(i)];
            if (mappedAxis < 0)
            {
                continue;
            }

            std::int16_t rawAxis = 0;
            if (accelerometer)
            {
                if (mappedAxis < static_cast<std::int32_t>(accelerometerAxes.size()))
                {
                    rawAxis = accelerometerAxes[static_cast<std::size_t>(mappedAxis)];
                }
            }
            else
            {
                rawAxis = SDL_GetJoystickAxis(joystick, mappedAxis);
            }

            std::int32_t& axis = state->axes[static_cast<std::size_t>(i < 3 ? i : i + 2)];
            axis = static_cast<std::int32_t>(static_cast<std::uint16_t>(rawAxis) ^ 0x8000u);
            if (config.axes[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(i + 6)] > 0)
            {
                axis = (axis >> 1) + 32768;
            }
            else if (config.axes[static_cast<std::size_t>(joystickIndex)][static_cast<std::size_t>(i + 6)] < 0)
            {
                axis = 65535 - (axis >> 1);
            }
        }
    }

    return 0;
}

std::int32_t GetDeviceData(void* thisPointer, std::int32_t objectDataSize, void* objectDataPointer, void* countPointer, std::int32_t flags)
{
#ifdef __ANDROID__
    nfs::win32::pumpEvents();
#endif
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)objectDataSize;
    (void)flags;

    if (objectDataPointer == nullptr || countPointer == nullptr)
    {
        return 0;
    }

    auto* count = static_cast<std::uint32_t*>(countPointer);
    if (*count < 3)
    {
        return 0;
    }

    /* Zero the guest buffer before device lookup so the game sees zeros on
     * later failures. */
    auto* objects = static_cast<DeviceObjectData*>(objectDataPointer);
    std::memset(objects, 0, static_cast<std::size_t>(*count) * sizeof(DeviceObjectData));

    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr)
    {
        return 0;
    }

    /* Mouse only. This implementation forces the absolute cursor position. */
    if (device->guid.a != MOUSE_GUID)
    {
        return 0;
    }

    objects[0].offset = 0;  // Mouse X
    objects[1].offset = 4;  // Mouse Y
    objects[2].offset = 12; // Mouse click
    for (std::uint32_t i = 3; i < *count; ++i)
    {
        objects[i].offset = 8; // Nothing
    }

    const std::uint32_t gameX = mousePositionX != nullptr ? *static_cast<const std::uint32_t*>(mousePositionX) : 0;
    const std::uint32_t gameY = mousePositionY != nullptr ? *static_cast<const std::uint32_t*>(mousePositionY) : 0;
    const nfs::win32::dinput_detail::WindowDisplayMapping mapping = currentDisplayMapping();

    if (gameX != device->lastX || gameY != device->lastY)
    {
        /* Move the mouse cursor when the game changes its own cursor position. */
        if (nfs::app::g_window)
        {
            const float x = nfs::win32::dinput_detail::gameToWindowX(mapping, static_cast<float>(gameX));
            const float y = nfs::win32::dinput_detail::gameToWindowY(mapping, static_cast<float>(gameY));
            SDL_WarpMouseInWindow(nfs::app::g_window->handle(), x + 0.5F, y + 0.5F);
        }
        nfs::win32::discardTouchDelta();
        device->lastX = gameX;
        device->lastY = gameY;
    }
    else
    {
        const nfs::win32::TouchDelta touch = nfs::win32::consumeTouchDelta();
        if (touch.active)
        {
            const float nextX = std::clamp(
                static_cast<float>(device->lastX) +
                    nfs::win32::dinput_detail::normalizedDeltaToGameX(mapping, touch.deltaX),
                0.0F,
                640.0F);
            const float nextY = std::clamp(
                static_cast<float>(device->lastY) +
                    nfs::win32::dinput_detail::normalizedDeltaToGameY(mapping, touch.deltaY),
                0.0F,
                480.0F);
            device->lastX = static_cast<std::uint32_t>(nextX + 0.5F);
            device->lastY = static_cast<std::uint32_t>(nextY + 0.5F);
            objects[0].data = device->lastX - gameX;
            objects[1].data = device->lastY - gameY;
        }
        else
        {
            static std::int32_t lastMouseButton = 0;
            float relativeX = 0.0F;
            float relativeY = 0.0F;
            const SDL_MouseButtonFlags mouseButton = SDL_GetRelativeMouseState(&relativeX, &relativeY) & SDL_BUTTON_LMASK;
            if (relativeX != 0.0F || relativeY != 0.0F)
            {
                float mouseX = 0.0F;
                float mouseY = 0.0F;
                SDL_GetMouseState(&mouseX, &mouseY);

                const float gameMouseX = std::clamp(
                    nfs::win32::dinput_detail::windowToGameX(mapping, mouseX),
                    0.0F,
                    640.0F);
                const float gameMouseY = std::clamp(
                    nfs::win32::dinput_detail::windowToGameY(mapping, mouseY),
                    0.0F,
                    480.0F);
                device->lastX = static_cast<std::uint32_t>(gameMouseX + 0.5F);
                device->lastY = static_cast<std::uint32_t>(gameMouseY + 0.5F);
                objects[0].data = device->lastX - gameX;
                objects[1].data = device->lastY - gameY;
            }

            if (lastMouseButton == 0)
            {
                objects[2].data = static_cast<std::uint32_t>(-static_cast<std::int32_t>(mouseButton));
            }
            lastMouseButton = static_cast<std::int32_t>(mouseButton);
        }
    }

    return 0;
}

std::int32_t SetDataFormat(void* thisPointer, void* dataFormat)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)dataFormat;
    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t SetEventNotification(void* thisPointer, void* eventHandle)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)eventHandle;
    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t SetCooperativeLevel(void* thisPointer, void* windowHandle, std::int32_t flags)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)windowHandle;
    (void)flags;
    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t CreateEffect(void* thisPointer, void* effectGuid, void* effectParametersPointer, void* effectOutPointer, void* outer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)outer;

    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr || effectGuid == nullptr || effectParametersPointer == nullptr || effectOutPointer == nullptr)
    {
        return static_cast<std::int32_t>(INVALID_ARGUMENT);
    }

    *static_cast<std::uint32_t*>(effectOutPointer) = 0;

    auto* effect = createObject<EffectObject>();
    if (effect == nullptr)
    {
        return static_cast<std::int32_t>(OUT_OF_MEMORY);
    }

    effect->owner = device;
    effect->gain = &device->gain;
    effect->effectIndex = -1;
    std::memcpy(&effect->guid, effectGuid, sizeof(Guid));

    try
    {
        device->effects.push_back(effect);
    }
    catch (const std::bad_alloc&)
    {
        destroyObject(effect);
        return static_cast<std::int32_t>(OUT_OF_MEMORY);
    }

    *static_cast<std::uint32_t*>(effectOutPointer) = nfsGuestAddr(effect);

    maybeInitEffect(device, effect);
    setEffect(effect, *static_cast<const EffectParameters*>(effectParametersPointer));

    return 0;
}

std::int32_t GetObjectInfo(void* thisPointer, void* objectInstancePointer, std::int32_t object, std::int32_t how)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)object;
    (void)how;

    if (resolveObject<DeviceObject>(thisPointer, ObjectType::Device) == nullptr || objectInstancePointer == nullptr)
    {
        return 0;
    }

    auto* instance = static_cast<DeviceObjectInstance*>(objectInstancePointer);
    std::memset(&instance->guidType, 0, sizeof(DeviceObjectInstance) - sizeof(std::uint32_t));
    return 0;
}

std::int32_t SendForceFeedbackCommand(void* thisPointer, std::int32_t flags)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr)
    {
        return 0;
    }

    switch (flags)
    {
    case 0x01: // DISFFC_RESET
    case 0x02: // DISFFC_STOPALL
        for (EffectObject* effect : device->effects)
        {
            maybeStopEffect(effect, false);
        }
        break;
    case 0x04: // DISFFC_PAUSE
    case 0x20: // DISFFC_SETACTUATORSOFF
        for (EffectObject* effect : device->effects)
        {
            maybeStopEffect(effect, true);
        }
        break;
    case 0x08: // DISFFC_CONTINUE
    case 0x10: // DISFFC_SETACTUATORSON
        for (EffectObject* effect : device->effects)
        {
            if (effect->guid.a == FORCE_SQUARE)
            {
                maybeRestartEffect(effect);
            }
        }
        break;
    default:
        break;
    }

    return 0;
}

std::int32_t Poll(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* device = resolveObject<DeviceObject>(thisPointer, ObjectType::Device);
    if (device == nullptr)
    {
        return 0;
    }

    SDL_UpdateJoysticks();
    ensureJoystickOpen(device);

    return 0;
}

std::int32_t CreateDevice(void* thisPointer, void* deviceGuid, void* deviceOutPointer, void* outer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)outer;

    if (resolveObject<RootObject>(thisPointer, ObjectType::Root) == nullptr || deviceGuid == nullptr || deviceOutPointer == nullptr)
    {
        return static_cast<std::int32_t>(INVALID_ARGUMENT);
    }

    *static_cast<std::uint32_t*>(deviceOutPointer) = 0;

    auto* device = createObject<DeviceObject>();
    if (device == nullptr)
    {
        return static_cast<std::int32_t>(OUT_OF_MEMORY);
    }

    std::memcpy(&device->guid, deviceGuid, sizeof(Guid));
    device->gain = 255;

    if (device->guid.a != MOUSE_GUID && device->guid.a != JOYSTICK_GUID)
    {
        destroyObject(device);
        return static_cast<std::int32_t>(0xFFFFFFFFu);
    }

    *static_cast<std::uint32_t*>(deviceOutPointer) = nfsGuestAddr(device);
    return 0;
}

std::int32_t EnumDevices(void* thisPointer, std::int32_t deviceType, void* callback, void* reference, std::int32_t flags)
{
    (void)thisPointer;
    (void)flags;

    if (deviceType != 4 /* DIDEVTYPE_JOYSTICK */ || callback == nullptr || nfs::app::shuttingDown())
    {
        return 0;
    }

    void* gameThread = g_dinputGameThread.load(std::memory_order_acquire);

    auto* instance = static_cast<DeviceInstance*>(nfs::abi::guestAlloc(sizeof(DeviceInstance)));
    if (instance == nullptr)
    {
        return 0;
    }

    for (std::int32_t i = 0; i < 2; ++i)
    {
        if (nfs::app::shuttingDown())
        {
            break;
        }
        std::memset(instance, 0, sizeof(*instance));
        instance->guidInstance.a = JOYSTICK_GUID;
        instance->guidInstance.b = static_cast<std::uint32_t>(i);
        if (wrap_stdcall2_ret(gameThread, callback, instance, reference) == 0)
        {
            break;
        }
    }

    nfs::abi::guestFree(instance);
    return 0;
}

std::int32_t QueryInterface(void* thisPointer, void* interfaceId, void* objectPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)interfaceId;

    if (objectPointer == nullptr)
    {
        return static_cast<std::int32_t>(INVALID_ARGUMENT);
    }

    const auto type = findObjectType(thisPointer);
    if (type)
    {
        ++static_cast<ComObject*>(thisPointer)->references;
    }

    *static_cast<std::uint32_t*>(objectPointer) = type ? nfsGuestAddr(thisPointer) : 0;
    return 0;
}

std::int32_t Release(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    const auto type = findObjectType(thisPointer);
    if (!type)
    {
        return 0;
    }

    auto* object = static_cast<ComObject*>(thisPointer);
    if (--object->references != 0)
    {
        return 0;
    }

    switch (*type)
    {
    case ObjectType::Root:
        destroyObject(static_cast<RootObject*>(object));
        break;
    case ObjectType::Device: {
        auto* device = static_cast<DeviceObject*>(object);

        /* The device owns every effect that the game has not released,
         * including effects created on the mouse device. */
        while (!device->effects.empty())
        {
            destroyEffect(device->effects.back());
        }

        if (device->guid.a == JOYSTICK_GUID)
        {
            const std::int32_t joystickIndex = static_cast<std::int32_t>(device->guid.b);

            if (device->haptic != nullptr)
            {
                SDL_CloseHaptic(device->haptic);
                device->haptic = nullptr;
            }
            if (device->joystick != nullptr)
            {
                SDL_CloseJoystick(device->joystick);
                device->joystick = nullptr;
            }
            device->accelerometer = false;

            if (joystickIndex >= 0 && joystickIndex <= 1)
            {
                g_joystickSlotsOpen[static_cast<std::size_t>(joystickIndex)] = false;
                g_joystickIds[static_cast<std::size_t>(joystickIndex)] = 0;
            }
        }

        destroyObject(device);
        break;
    }
    case ObjectType::Effect:
        destroyEffect(static_cast<EffectObject*>(object));
        break;
    }

    return 0;
}

std::int32_t SetParameters(void* thisPointer, void* effectPointer, std::int32_t flags)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)flags;

    auto* effect = resolveObject<EffectObject>(thisPointer, ObjectType::Effect);
    if (effect == nullptr || effectPointer == nullptr)
    {
        return 0;
    }

    setEffect(effect, *static_cast<const EffectParameters*>(effectPointer));
    maybeRestartEffect(effect);
    return 0;
}

std::int32_t Start(void* thisPointer, std::int32_t iterations, std::int32_t flags)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)iterations;
    (void)flags;

    auto* effect = resolveObject<EffectObject>(thisPointer, ObjectType::Effect);
    if (effect == nullptr)
    {
        return 0;
    }

    effect->playing = true;
    maybeRestartEffect(effect);
    return 0;
}

std::int32_t Stop(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* effect = resolveObject<EffectObject>(thisPointer, ObjectType::Effect);
    if (effect == nullptr)
    {
        return 0;
    }

    maybeStopEffect(effect, false);
    return 0;
}

std::int32_t Download(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    if (resolveObject<EffectObject>(thisPointer, ObjectType::Effect) == nullptr)
    {
        return 0;
    }

    return 0;
}

std::int32_t Unload(void* thisPointer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    auto* effect = resolveObject<EffectObject>(thisPointer, ObjectType::Effect);
    if (effect == nullptr)
    {
        return 0;
    }

    maybeStopEffect(effect, false);
    return 0;
}

std::int32_t DirectInputCreateA_wrap(void* gameThread, void* instance, std::int32_t version, void* directInputPointer, void* outer)
{
    nfs::app::SdlCallGuard guard;
    if (!guard)
    {
        return 0;
    }
    (void)instance;
    (void)version;
    (void)outer;

    if (directInputPointer == nullptr)
    {
        return static_cast<std::int32_t>(INVALID_ARGUMENT);
    }

    *static_cast<std::uint32_t*>(directInputPointer) = 0;

    auto* root = createObject<RootObject>(gameThread);
    if (root == nullptr)
    {
        return static_cast<std::int32_t>(OUT_OF_MEMORY);
    }

    *static_cast<std::uint32_t*>(directInputPointer) = nfsGuestAddr(root);
    g_dinputGameThread.store(gameThread, std::memory_order_release);

    if (!SDL_Init(SDL_INIT_JOYSTICK | SDL_INIT_HAPTIC))
    {
        std::fprintf(stderr, "SDL joystick and haptic init failed: %s\n", SDL_GetError());
    }

#ifdef __ANDROID__
    if (!SDL_InitSubSystem(SDL_INIT_SENSOR))
    {
        std::fprintf(stderr, "warning: SDL sensor init failed: %s\n", SDL_GetError());
    }
    else
    {
        /* Sensor state is polled by DirectInput; keep update events out of the
         * game's message queue. */
        SDL_SetEventEnabled(SDL_EVENT_SENSOR_UPDATE, false);
    }
#endif

    SDL_SetJoystickEventsEnabled(false);
    g_mainThread = SDL_GetCurrentThreadID();

    return 0;
}

std::int32_t processAxes(std::int32_t inputValue)
{
    std::int32_t result = 0;

    const auto* axisValues = static_cast<const std::int32_t*>(dword_557540);
    if (axisValues == nullptr)
    {
        return 0;
    }

    const std::uint32_t value = static_cast<std::uint32_t>(inputValue);
    std::int32_t axis = axisValues[static_cast<std::size_t>(((value >> 20) << 4) + ((value >> 16) & 7u))];

    std::int32_t vh = inputValue & 0xFF00;
    std::int32_t vl = (inputValue & 0xFF) << 8;
    if (vh == 0x6800)
    {
        /* 0 in the middle of the axis value, left direction. */
        std::int32_t threshold = 0x8000;
        if (joystickConfig().applyDeadzone)
        {
            threshold = vh;
        }

        /* Swap values for one-quarter and three-quarter. */
        if (vl == 0x4E00)
        {
            vl = 0x1A00;
        }
        else if (vl == 0x1A00)
        {
            vl = 0x4E00;
        }

        if (axis < threshold)
        {
            result = (threshold - axis) / ((threshold - vl) >> 8);
        }
    }
    else if (vh == 0x9800)
    {
        /* 0 in the middle of the axis value, right direction. */
        std::int32_t threshold = 0x8000;
        if (joystickConfig().applyDeadzone)
        {
            threshold = vh;
        }

        /* Swap values for one-quarter and three-quarter. */
        if (vl == 0xB200)
        {
            vl = 0xE600;
        }
        else if (vl == 0xE600)
        {
            vl = 0xB200;
        }

        vl += 0x100;

        if (axis > threshold)
        {
            result = (axis - threshold) / ((vl - threshold) >> 8);
        }
    }
    else if (vh == 0x1400 || vl == 0x1400)
    {
        /* Full axis. */
        std::int32_t threshold = 0x0000;

        if (vl == 0x1400)
        {
            /* The axis is reversed: swap the axis value and swap vl/vh. */
            axis = 0xFFFF - axis;
            vl = vl ^ vh;
            vh = vl ^ vh;
            vl = vl ^ vh;
        }

        /* Swap values for one-quarter and three-quarter. */
        if (vl == 0xB600)
        {
            vl = 0x4A00;
        }
        else if (vl == 0x4A00)
        {
            vl = 0xB600;
        }

        if (joystickConfig().applyDeadzone)
        {
            threshold = vh;
        }

        result = (axis - threshold) / ((vl - threshold) >> 8);
    }

    return std::clamp(result, 0, 255);
}

}
