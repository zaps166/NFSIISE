#include "platform/file.hpp"
#include "platform/gl_context.hpp"
#include "platform/mapping.hpp"
#include "platform/window.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <SDL3/SDL.h>

using namespace std::chrono_literals;

namespace {

constexpr int DEFAULT_WIDTH = 640;
constexpr int DEFAULT_HEIGHT = 480;
constexpr const char* WINDOW_TITLE = "NFS II SE - platform test";

constexpr const char* VERTEX_SHADER_DESKTOP = R"(#version 110
attribute vec2 aPosition;
attribute vec3 aColor;
varying vec3 vColor;

void main()
{
    vColor = aColor;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

constexpr const char* FRAGMENT_SHADER_DESKTOP = R"(#version 110
varying vec3 vColor;

void main()
{
    gl_FragColor = vec4(vColor, 1.0);
}
)";

constexpr const char* VERTEX_SHADER_ES = R"(#version 100
attribute vec2 aPosition;
attribute vec3 aColor;
varying vec3 vColor;

void main()
{
    vColor = aColor;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

constexpr const char* FRAGMENT_SHADER_ES = R"(#version 100
precision mediump float;
varying vec3 vColor;

void main()
{
    gl_FragColor = vec4(vColor, 1.0);
}
)";

struct Options
{
    bool gles = false;
    bool vsync = true;
    bool selfTest = false;
    bool help = false;
    int width = DEFAULT_WIDTH;
    int height = DEFAULT_HEIGHT;
    int frames = 0;
};

struct SdlRuntime
{
    ~SdlRuntime()
    {
        SDL_Quit();
    }
};

struct TempFileGuard
{
    std::filesystem::path path;

    ~TempFileGuard()
    {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

void printHelp()
{
    std::printf(
        "nfs2se_platform_test - SDL3/OpenGL platform smoke test\n"
        "\n"
        "Options:\n"
        "  --gles2          create an OpenGL ES 2.0 context (default: GL 2.0)\n"
        "  --width N        window width (default: %d)\n"
        "  --height N       window height (default: %d)\n"
        "  --vsync          enable vsync (default)\n"
        "  --no-vsync       disable vsync\n"
        "  --frames N       quit after N rendered frames (0 = run until closed)\n"
        "  --selftest       run the file/mapping self-test and exit\n"
        "  --help           show this help\n"
        "\n"
        "Keys: Escape quit, F11 fullscreen, V toggle vsync\n",
        DEFAULT_WIDTH,
        DEFAULT_HEIGHT);
}

bool parseInt(const char* text, int& value)
{
    char* end = nullptr;
    errno = 0;
    const long parsed = std::strtol(text, &end, 10);
    if (errno != 0 || end == text || *end != '\0' || parsed < 0 || parsed > std::numeric_limits<int>::max())
    {
        return false;
    }

    value = static_cast<int>(parsed);
    return true;
}

bool parseArgs(int argc, char** argv, Options& options, std::string& error)
{
    for (int index = 1; index < argc; ++index)
    {
        const std::string_view arg = argv[index];

        if (arg == "--gles2")
        {
            options.gles = true;
        }
        else if (arg == "--vsync")
        {
            options.vsync = true;
        }
        else if (arg == "--no-vsync")
        {
            options.vsync = false;
        }
        else if (arg == "--selftest")
        {
            options.selfTest = true;
        }
        else if (arg == "--help")
        {
            options.help = true;
        }
        else if (arg == "--width" || arg == "--height" || arg == "--frames")
        {
            if (index + 1 >= argc)
            {
                error = std::string(arg) + " requires a value";
                return false;
            }

            int value = 0;
            if (!parseInt(argv[++index], value))
            {
                error = "invalid value for " + std::string(arg);
                return false;
            }

            if (arg == "--width")
            {
                options.width = value;
            }
            else if (arg == "--height")
            {
                options.height = value;
            }
            else
            {
                options.frames = value;
            }
        }
        else
        {
            error = "unknown argument: " + std::string(arg);
            return false;
        }
    }

    if (!options.selfTest && (options.width <= 0 || options.height <= 0))
    {
        error = "window dimensions must be positive";
        return false;
    }

    return true;
}

bool writeAll(nfs::platform::File& file, std::span<const std::byte> data, std::string& error)
{
    std::size_t offset = 0;
    while (offset < data.size())
    {
        const std::int64_t written = file.write(data.subspan(offset), error);
        if (written <= 0)
        {
            if (written == 0 && error.empty())
            {
                error = "short write";
            }
            return false;
        }
        offset += static_cast<std::size_t>(written);
    }
    return true;
}

bool readAll(nfs::platform::File& file, std::span<std::byte> data, std::string& error)
{
    std::size_t offset = 0;
    while (offset < data.size())
    {
        const std::int64_t got = file.read(data.subspan(offset), error);
        if (got <= 0)
        {
            if (got == 0 && error.empty())
            {
                error = "unexpected end of file";
            }
            return false;
        }
        offset += static_cast<std::size_t>(got);
    }
    return true;
}

bool fileSelfTest(std::string& error)
{
    using nfs::platform::File;
    using nfs::platform::FileCreate;
    using nfs::platform::FileMode;
    using nfs::platform::MappedFile;
    using nfs::platform::SeekOrigin;

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "nfs2se-platform-selftest.bin";
    TempFileGuard guard{path};

    auto file = File::open(path, FileMode::ReadWrite, FileCreate::CreateOrTruncate, error);
    if (!file)
    {
        return false;
    }

    const std::array<std::byte, 8> first{
        std::byte{0x01}, std::byte{0x02}, std::byte{0x03}, std::byte{0x04},
        std::byte{0x05}, std::byte{0x06}, std::byte{0x07}, std::byte{0x08}
    };
    const std::array<std::byte, 4> second{
        std::byte{0x11}, std::byte{0x12}, std::byte{0x13}, std::byte{0x14}
    };

    if (!writeAll(*file, first, error) || !writeAll(*file, second, error))
    {
        return false;
    }

    if (file->size(error) != first.size() + second.size())
    {
        if (error.empty())
        {
            error = "unexpected file size after writes";
        }
        return false;
    }

    if (file->seek(0, SeekOrigin::Begin, error) < 0)
    {
        return false;
    }

    std::array<std::byte, 12> readBack{};
    if (!readAll(*file, readBack, error))
    {
        return false;
    }

    if (!std::equal(first.begin(), first.end(), readBack.begin()) || !std::equal(second.begin(), second.end(), readBack.begin() + 8))
    {
        error = "file contents do not match what was written";
        return false;
    }

    if (!file->truncate(first.size(), error))
    {
        return false;
    }

    if (file->size(error) != first.size())
    {
        if (error.empty())
        {
            error = "unexpected file size after truncate";
        }
        return false;
    }

    {
        auto mapping = MappedFile::map(*file, MappedFile::Access::ReadOnly, error);
        if (!mapping)
        {
            return false;
        }
        if (mapping->size() != first.size())
        {
            error = "mapped size does not match the file size";
            return false;
        }
        if (!std::equal(first.begin(), first.end(), mapping->bytes().begin()))
        {
            error = "mapped contents do not match the file contents";
            return false;
        }
    }

    {
        auto mapping = MappedFile::map(*file, MappedFile::Access::ReadWrite, error);
        if (!mapping)
        {
            return false;
        }
        mapping->bytes()[0] = std::byte{0xAA};
    }

    if (file->seek(0, SeekOrigin::Begin, error) < 0)
    {
        return false;
    }

    std::byte firstByte{};
    const std::span<std::byte> oneByte(&firstByte, 1);
    if (!readAll(*file, oneByte, error))
    {
        return false;
    }
    if (firstByte != std::byte{0xAA})
    {
        error = "writable mapping did not update the file";
        return false;
    }

    return true;
}

std::string glString(const nfs::platform::GlApi& api, GLenum name)
{
    const GLubyte* value = api.getString(name);
    if (value == nullptr)
    {
        return "<unknown>";
    }
    return reinterpret_cast<const char*>(value);
}

std::optional<GLuint> compileShader(const nfs::platform::GlApi& api, GLenum type, const char* source, std::string& error)
{
    const GLuint shader = api.createShader(type);
    if (shader == 0)
    {
        error = "glCreateShader failed";
        return std::nullopt;
    }

    const GLchar* sources[] = {source};
    api.shaderSource(shader, 1, sources, nullptr);
    api.compileShader(shader);

    GLint status = GL_FALSE;
    api.getShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (status == GL_FALSE)
    {
        GLint logLength = 0;
        api.getShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        api.getShaderInfoLog(shader, static_cast<GLsizei>(log.size()), nullptr, log.data());
        api.deleteShader(shader);
        error = std::string("shader compilation failed: ") + log.data();
        return std::nullopt;
    }

    return shader;
}

std::optional<GLuint> createProgram(const nfs::platform::GlApi& api, const char* vertexSource, const char* fragmentSource, std::string& error)
{
    const auto vertexShader = compileShader(api, GL_VERTEX_SHADER, vertexSource, error);
    if (!vertexShader)
    {
        return std::nullopt;
    }

    const auto fragmentShader = compileShader(api, GL_FRAGMENT_SHADER, fragmentSource, error);
    if (!fragmentShader)
    {
        api.deleteShader(*vertexShader);
        return std::nullopt;
    }

    const GLuint program = api.createProgram();
    if (program == 0)
    {
        api.deleteShader(*vertexShader);
        api.deleteShader(*fragmentShader);
        error = "glCreateProgram failed";
        return std::nullopt;
    }

    api.attachShader(program, *vertexShader);
    api.attachShader(program, *fragmentShader);
    api.linkProgram(program);
    api.deleteShader(*vertexShader);
    api.deleteShader(*fragmentShader);

    GLint status = GL_FALSE;
    api.getProgramiv(program, GL_LINK_STATUS, &status);
    if (status == GL_FALSE)
    {
        GLint logLength = 0;
        api.getProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> log(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        api.getProgramInfoLog(program, static_cast<GLsizei>(log.size()), nullptr, log.data());
        api.deleteProgram(program);
        error = std::string("program link failed: ") + log.data();
        return std::nullopt;
    }

    return program;
}

int runPlatformTest(const Options& options)
{
    std::string error;

    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SdlRuntime sdlRuntime;

    nfs::platform::WindowConfig windowConfig;
    windowConfig.title = WINDOW_TITLE;
    windowConfig.width = options.width;
    windowConfig.height = options.height;

    auto window = nfs::platform::Window::create(windowConfig, error);
    if (!window)
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    const nfs::platform::GlApiKind apiKind = options.gles ? nfs::platform::GlApiKind::Es : nfs::platform::GlApiKind::Desktop;
    auto context = nfs::platform::GlContext::create(window->handle(), apiKind, error);
    if (!context)
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    if (!context->makeCurrent(error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    const nfs::platform::GlApi& gl = context->api();
    std::printf("API:      %s\n", options.gles ? "OpenGL ES" : "OpenGL");
    std::printf("Vendor:   %s\n", glString(gl, GL_VENDOR).c_str());
    std::printf("Renderer: %s\n", glString(gl, GL_RENDERER).c_str());
    std::printf("Version:  %s\n", glString(gl, GL_VERSION).c_str());
    std::printf("GLSL:     %s\n", glString(gl, GL_SHADING_LANGUAGE_VERSION).c_str());

    if (!context->setVsync(options.vsync, error))
    {
        std::fprintf(stderr, "warning: %s\n", error.c_str());
    }

    const char* vertexSource = options.gles ? VERTEX_SHADER_ES : VERTEX_SHADER_DESKTOP;
    const char* fragmentSource = options.gles ? FRAGMENT_SHADER_ES : FRAGMENT_SHADER_DESKTOP;
    const auto program = createProgram(gl, vertexSource, fragmentSource, error);
    if (!program)
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    const GLint positionLocation = gl.getAttribLocation(*program, "aPosition");
    const GLint colorLocation = gl.getAttribLocation(*program, "aColor");
    if (positionLocation < 0 || colorLocation < 0)
    {
        std::fprintf(stderr, "shader attributes were not found\n");
        gl.deleteProgram(*program);
        return 1;
    }

    const std::array<float, 15> vertices{
        -0.8F, -0.8F, 0.95F, 0.25F, 0.20F,
        0.8F, -0.8F, 0.20F, 0.85F, 0.35F,
        0.0F, 0.9F, 0.30F, 0.35F, 0.95F
    };

    bool running = true;
    bool vsync = options.vsync;
    int frames = 0;
    const auto startTime = std::chrono::steady_clock::now();

    while (running)
    {
        SDL_Event event;
        while (SDL_PollEvent(&event))
        {
            if (event.type == SDL_EVENT_QUIT)
            {
                running = false;
            }
            else if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat)
            {
                if (event.key.scancode == SDL_SCANCODE_ESCAPE)
                {
                    running = false;
                }
                else if (event.key.scancode == SDL_SCANCODE_F11)
                {
                    window->toggleFullscreen();
                }
                else if (event.key.scancode == SDL_SCANCODE_V)
                {
                    vsync = !vsync;
                    if (!context->setVsync(vsync, error))
                    {
                        std::fprintf(stderr, "warning: %s\n", error.c_str());
                    }
                    else
                    {
                        std::printf("vsync: %s\n", vsync ? "on" : "off");
                    }
                }
            }
        }

        if (!running)
        {
            break;
        }

        int width = 0;
        int height = 0;
        window->sizeInPixels(width, height);
        if (width <= 0 || height <= 0)
        {
            std::this_thread::sleep_for(10ms);
            continue;
        }

        gl.viewport(0, 0, width, height);

        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
        const float pulse = static_cast<float>(0.5 + 0.5 * std::sin(seconds * 1.5));
        gl.clearColor(0.04F + 0.04F * pulse, 0.05F, 0.09F + 0.03F * pulse, 1.0F);
        gl.clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        gl.useProgram(*program);
        gl.enableVertexAttribArray(static_cast<GLuint>(positionLocation));
        gl.enableVertexAttribArray(static_cast<GLuint>(colorLocation));
        gl.vertexAttribPointer(static_cast<GLuint>(positionLocation), 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(5 * sizeof(float)), vertices.data());
        gl.vertexAttribPointer(static_cast<GLuint>(colorLocation), 3, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(5 * sizeof(float)), vertices.data() + 2);
        gl.drawArrays(GL_TRIANGLES, 0, 3);

        if (!context->swap())
        {
            std::fprintf(stderr, "SDL_GL_SwapWindow failed: %s\n", SDL_GetError());
            running = false;
        }

        ++frames;
        if (options.frames > 0 && frames >= options.frames)
        {
            running = false;
        }
    }

    gl.deleteProgram(*program);

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
    std::printf("Rendered %d frame(s) in %.2f s\n", frames, elapsed);
    return 0;
}

}

int main(int argc, char** argv)
{
    Options options;
    std::string error;

    if (!parseArgs(argc, argv, options, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }

    if (options.help)
    {
        printHelp();
        return 0;
    }

    if (options.selfTest)
    {
        if (!fileSelfTest(error))
        {
            std::fprintf(stderr, "file self-test failed: %s\n", error.c_str());
            return 1;
        }
        std::printf("file self-test: OK\n");
        return 0;
    }

    return runPlatformTest(options);
}
