#include <algorithm>
#include <atomic>
#include <bit>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <type_traits>
#include <utility>

#ifdef SWAP_WINDOW_AND_GL_THREAD
#include <thread>
#endif

/* Keep the heavy address-mapping helpers out of the hot inline path: they
 * are pasted into tens of thousands of generated memory accesses otherwise. */
#ifndef NOINLINE
    #define NOINLINE __attribute__((__noinline__))
#endif
#define ALWAYS_INLINE inline __attribute__((__always_inline__))

using namespace std;

#ifdef __SANITIZE_ADDRESS__
extern "C" unsigned char __asan_address_is_poisoned(void const volatile *addr);
#endif

#ifdef _WIN32
    #include <windows.h>
#endif
#ifndef bswap_32
    #define bswap_32(val) __builtin_bswap32(val) //<byteswap.h> is not available on macOS
#endif

static_assert(std::endian::native == std::endian::little, "This game is compatible only with little-endian CPUs!");
#if UINTPTR_MAX > UINT32_MAX
    #define NFS_GUEST64 1
#else
    #define NFS_GUEST64 0
#endif
#if defined(i386) || defined(__i386__) || defined(__i386) || \
    defined(__x86_64__) || defined(_M_X64)
    #define CPU_X86
#endif
/* AArch64 allows unaligned loads/stores for Normal memory, including the
 * FP/SIMD forms, so only 32-bit ARM still needs the volatile copy. */
#if defined(CPU_X86) || defined(__aarch64__) || defined(_M_ARM64)
    #define MAYBE_VOLATILE
#else
    #define MAYBE_VOLATILE volatile // Prevent unaligned memory access by e.g. VFP
#endif

/*
 * Guest address space.
 *
 * In 32-bit builds guest addresses are ordinary host pointers with no
 * translation overhead. In 64-bit builds every address stored by the game is a
 * 32-bit handle; Guest::ptrOf()/addrOf() translate it to/from a real pointer.
 * The original EXE addresses from the disassembly are irrelevant - labels are
 * identified by their offset inside _data/_bss, which is stable for both modes.
 */
namespace Guest
{
    /* Objects whose wrapper cannot report a size get ObjDefaultSize, which is
     * large enough for the QFS archives mapped whole by MapViewOfFile.  The
     * generated Game-context allocation also uses it on 32-bit. */
    constexpr uint32_t ObjDefaultSize = 2u << 20;

#if NFS_GUEST64
    constexpr uint32_t DataBase  = 0x00400000u;
    constexpr uint32_t BssBase   = 0x00500000u;
    constexpr uint32_t StackBase = 0x00700000u;
    /* Synthetic host handles live at the very top of the 32-bit range.  The
     * guest never uses such high addresses (they were kernel space in the
     * original EXE), so its own pointer arithmetic cannot accidentally land
     * in the object/function regions any more.  Everything below is backed
     * directly by the flat arena. */
    constexpr uint32_t FuncBase  = 0xB0000000u;
    constexpr uint32_t ObjBase   = 0xC0000000u;
    /* Opaque host objects get a *range* of guest addresses rather than a fixed
     * stride slot.  Handles are still allocated from the top of the 32-bit
     * range, but ptrOf() decodes them with a binary search over the ranges, so
     * the size no longer has to be the same for every object. */
    constexpr uint32_t ObjLimit      = 0xFFFFFFFFu; //<FFFFFFFF is the INVALID_HANDLE_VALUE sentinel
    constexpr size_t   StackSize = 1u << 20;
    constexpr size_t   MaxFuncs  = 4096;
    constexpr size_t   MaxObjs   = 512;
    constexpr size_t   MaxStacks = 512; //<thread contexts created by sub_489AE0 each get a 1 MiB stack

    struct ObjRange
    {
        uint32_t base, end; //<half-open guest range, sorted by base
        void *host;
    };
    struct ObjFreeRun { uint32_t base, end; };

    class SpinLock //<no libstdc++ runtime dependency
    {
        std::atomic_flag flag = ATOMIC_FLAG_INIT;
    public:
        void lock()   { while (flag.test_and_set(std::memory_order_acquire)) {} }
        void unlock() { flag.clear(std::memory_order_release); }
    };
    class SpinLockGuard
    {
        SpinLock &lock_;
    public:
        SpinLockGuard(SpinLock &l) : lock_(l) { lock_.lock(); }
        ~SpinLockGuard() { lock_.unlock(); }
    };
    extern SpinLock registryMutex; //<guards all handle registrations
    extern uint8_t *stacks[MaxStacks];
    extern size_t freeStacks[MaxStacks]; //<recycled stack slots, guarded by registryMutex
    extern size_t freeStackCount;
    extern std::atomic<size_t> stackCount;
    extern void *funcs[MaxFuncs];
    extern ObjRange objRanges[MaxObjs]; //<guarded by registryMutex
    extern std::atomic<size_t> objRangeCount; //<published with release after the range is filled
    extern ObjFreeRun objFreeRuns[MaxObjs];
    extern size_t objFreeRunCount;
    extern uint32_t objNextBase;
    extern std::atomic<size_t> funcCount;
    extern uint8_t *arena; //<4 GiB of reserved (virtual) address space for guest handles
    void initArena();
    void commitArena(uint8_t *ptr, size_t size); //<back pages on Windows; no-op elsewhere
# ifdef _WIN32
    /* Windows backs arena pages on demand.  One bit per 64 KiB chunk keeps
     * the check cheap: the slow path commits the chunk and sets the bit. */
    constexpr uint32_t CommitChunkShift = 16;
    constexpr uint32_t CommitChunkCount = 1u << (32 - CommitChunkShift);
    extern std::atomic<uint64_t> committedChunks[CommitChunkCount / 64];
    inline bool isArenaCommitted(uint32_t addr)
    {
        const uint32_t chunk = addr >> CommitChunkShift;
        return (committedChunks[chunk >> 6].load(std::memory_order_relaxed) >> (chunk & 63)) & 1;
    }
    void commitArenaChunk(uint32_t addr);
# endif

    inline uint8_t *resolveArena(uint32_t addr)
    {
# ifdef _WIN32
        if (!isArenaCommitted(addr))
            commitArenaChunk(addr);
# endif
        return arena + addr;
    }

    NOINLINE uint32_t addrOf(void *ptr);
    NOINLINE uint32_t addrOfSized(void *ptr, size_t size); //<0 = ObjDefaultSize
    uint32_t funcHandle(void *fn);
    void registerFunc(uint32_t handle, void *fn);
    void freeHandle(uint32_t handle);
    void guestFree(uint32_t addr); //<recycle pages of a freed guest allocation
#endif

    void *ptrOf(uint32_t addr);
    void *funcPtr(uint32_t addr);
    void *guestAlloc(size_t size); //<allocate guest-visible memory inside the arena
}

#if NFS_GUEST64
static inline uint8_t *resolve(uint32_t addr) { return Guest::resolveArena(addr); }
static inline uint8_t *resolve(int32_t addr) { return Guest::resolveArena((uint32_t)addr); }
#else
static inline uint8_t *resolve(uint32_t addr) { return (uint8_t *)(uintptr_t)addr; }
static inline uint8_t *resolve(int32_t addr) { return (uint8_t *)(uintptr_t)(uint32_t)addr; }
#endif
template<typename T> static inline uint8_t *resolve(T *ptr) { return (uint8_t *)ptr; }

#ifdef SWAP_WINDOW_AND_GL_THREAD
/* Access guest memory by address; compiler atomics also cover older Apple
 * libc++ builds that do not provide std::atomic_ref. */
static inline bool loadWindowThreadReady(uint32_t addr)
{
    return __atomic_load_n(reinterpret_cast<volatile int8_t *>(resolve(addr)), __ATOMIC_ACQUIRE) != 0;
}
static inline void storeWindowThreadReady(uint32_t addr, int8_t value)
{
    __atomic_store_n(reinterpret_cast<volatile int8_t *>(resolve(addr)), value, __ATOMIC_RELEASE);
}
#endif

static inline uint32_t gaddr(uint32_t val) { return val; }
static inline uint32_t gaddr(int32_t val) { return (uint32_t)val; }
template<typename T> static inline uint32_t gaddr(T *ptr)
{
#if NFS_GUEST64
    return Guest::addrOf((void *)ptr);
#else
    return (uint32_t)(uintptr_t)ptr;
#endif
}
template<typename R, typename... A> static inline uint32_t gaddr(R (*fn)(A...))
{
#if NFS_GUEST64
    return Guest::funcHandle((void *)fn);
#else
    return (uint32_t)(uintptr_t)fn;
#endif
}

void initGuestFuncs(); //<emitted by the generator, registers game function handles

/*
 * 32-bit-style vsprintf replacement.
 *
 * The game passes a "va_list" that is really a pointer to its own 32-bit
 * stack, which only has the right representation on x86-32.  Rather than
 * depending on the host ABI, walk the format string here and give every
 * conversion to snprintf() with one correctly typed argument.  All actual
 * formatting is still done by libc, so this behaves the same on x86-64,
 * AArch64 and in the original 32-bit build.
 */
static NOINLINE int guestSprintf(char *s, const char *fmt, uint32_t vaAddr)
{
    uint8_t *arg = (uint8_t *)Guest::ptrOf(vaAddr);

    const auto read32 = [&arg]() -> uint32_t {
        uint32_t v;
        memcpy(&v, arg, sizeof(v));
        arg += 4;
        return v;
    };
    const auto read64 = [&arg]() -> uint64_t {
        uint64_t v;
        memcpy(&v, arg, sizeof(v));
        arg += 8;
        return v;
    };
    const auto readDouble = [&arg]() -> double {
        uint64_t bits;
        memcpy(&bits, arg, sizeof(bits));
        arg += 8;
        double d;
        memcpy(&d, &bits, sizeof(d));
        return d;
    };

    int total = 0;
    const char *run = fmt;
    const char *p = fmt;
    while (*p)
    {
        if (*p != '%')
        {
            ++p;
            continue;
        }
        if (p > run)
        {
            const size_t len = (size_t)(p - run);
            memcpy(s + total, run, len);
            total += (int)len;
        }
        const char *beg = p++;
        while (*p && strchr("-+ #0", *p)) ++p;
        /* Width and precision may come from the guest stack ("*"); the
         * arguments are consumed in order, before the conversion value. */
        bool starWidth = false, starPrec = false;
        int widthArg = 0, precArg = 0;
        if (*p == '*')
        {
            starWidth = true;
            widthArg = (int32_t)read32();
            ++p;
        }
        else
            while (isdigit((unsigned char)*p)) ++p;
        if (*p == '.')
        {
            ++p;
            if (*p == '*')
            {
                starPrec = true;
                precArg = (int32_t)read32();
                ++p;
            }
            else
                while (isdigit((unsigned char)*p)) ++p;
        }
        int length = 0; //<0 = none, 1 = h, 2 = hh, -1 = l, -2 = ll/q, -3 = L
        while (*p && strchr("hlLq", *p))
        {
            switch (*p)
            {
            case 'h': length = length == 1 ? 2 : 1; break;
            case 'l': length = length == -1 ? -2 : -1; break;
            case 'q': length = -2; break;
            case 'L': length = -3; break;
            }
            ++p;
        }
        if (!*p)
            break;

        if (*p == '%') //%% consumes no argument
        {
            s[total++] = '%';
            ++p;
            run = p;
            continue;
        }

        char spec[64];
        size_t specLen = (size_t)(p - beg + 1);
        if (specLen >= sizeof(spec))
        {
            /* Keep the conversion character; dropping it would leave an
             * invalid format string for snprintf(). */
            beg = p - (sizeof(spec) - 2);
            specLen = sizeof(spec) - 1;
        }
        memcpy(spec, beg, specLen);
        spec[specLen] = '\0';

        char tmp[512];
        int n = 0;
        /* The "*" arguments precede the converted value in the argument
         * list; pass them first, in that order. */
        const auto emit = [&](auto value) {
            if (starWidth && starPrec)
                n = snprintf(tmp, sizeof(tmp), spec, widthArg, precArg, value);
            else if (starWidth)
                n = snprintf(tmp, sizeof(tmp), spec, widthArg, value);
            else if (starPrec)
                n = snprintf(tmp, sizeof(tmp), spec, precArg, value);
            else
                n = snprintf(tmp, sizeof(tmp), spec, value);
        };
        switch (*p)
        {
            case 's':
            {
                const uint32_t handle = read32();
                const char *const str = handle ? (const char *)Guest::ptrOf(handle) : nullptr;
                emit(str ? str : "");
                break;
            }
            case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
            case 'a': case 'A':
                /* The game was built with MSVC, where long double is the
                 * same 8-byte double; drop the "L" glibc would interpret
                 * as an 80-bit value. */
                if (length == -3)
                {
                    spec[specLen - 2] = spec[specLen - 1];
                    spec[specLen - 1] = '\0';
                    --specLen;
                }
                emit(readDouble());
                break;
            case 'p':
            {
                /* MSVC prints guest %p as an 8-digit hex address, so keep
                 * that shape instead of exposing a 64-bit host pointer. */
                if (specLen == 2)
                {
                    spec[0] = '%';
                    spec[1] = '0';
                    spec[2] = '8';
                    spec[3] = 'X';
                    spec[4] = '\0';
                    specLen = 4;
                }
                else
                    spec[specLen - 1] = 'X';
                emit(read32());
                break;
            }
            case 'n':
            {
                /* Never hand %n to snprintf: it would write a host int
                 * through a 32-bit guest pointer. */
                const uint32_t handle = read32();
                if (handle)
                {
                    void *const dst = Guest::ptrOf(handle);
                    const int32_t count = total;
                    if (length == 1)
                    {
                        const int16_t v = (int16_t)count;
                        memcpy(dst, &v, sizeof(v));
                    }
                    else if (length == 2)
                    {
                        const int8_t v = (int8_t)count;
                        memcpy(dst, &v, sizeof(v));
                    }
                    else if (length == -2)
                    {
                        const int64_t v = count;
                        memcpy(dst, &v, sizeof(v));
                    }
                    else
                        memcpy(dst, &count, sizeof(count)); //<guest long is 32-bit
                }
                break;
            }
            case 'd': case 'i':
            {
                if (length == 1)
                    emit((int)(int16_t)read32());
                else if (length == 2)
                    emit((int)(int8_t)read32());
                else if (length == -1)
                    emit((long)(int32_t)read32()); //<guest long is 32-bit
                else if (length == -2)
                    emit((long long)(int64_t)read64());
                else
                    emit((int32_t)read32());
                break;
            }
            case 'u': case 'o': case 'x': case 'X':
            {
                if (length == 1)
                    emit((unsigned)(uint16_t)read32());
                else if (length == 2)
                    emit((unsigned)(uint8_t)read32());
                else if (length == -1)
                    emit((unsigned long)read32());
                else if (length == -2)
                    emit((unsigned long long)read64());
                else
                    emit((uint32_t)read32());
                break;
            }
            default:
                /* %c and anything else: a promoted 32-bit integer slot. */
                emit((int32_t)read32());
                break;
        }
        if (n > 0)
        {
            /* snprintf() returns the untruncated length; copying it verbatim
             * would read past tmp when the formatted value is very long. */
            const size_t toCopy = (size_t)n < sizeof(tmp) - 1 ? (size_t)n : sizeof(tmp) - 1;
            memcpy(s + total, tmp, toCopy);
            total += (int)toCopy;
        }
        ++p;
        run = p;
    }
    if (p > run)
    {
        const size_t len = (size_t)(p - run);
        memcpy(s + total, run, len);
        total += (int)len;
    }
    s[total] = '\0';
    return total;
}

/* Convert an array of 32-bit guest handles into host pointers (e.g. Event *[]). */
static inline void *const *guestHandleArray(uint32_t addr, uint32_t count)
{
    /* Win32 allows at most MAXIMUM_WAIT_OBJECTS (64) wait handles.  A larger
     * guest count is invalid input, not a reason to write past buf; the
     * wrapper turns the nullptr into WAIT_FAILED. */
    if (count > 64)
        return nullptr;
    static thread_local void *buf[64];
    const uint8_t *const src = (const uint8_t *)Guest::ptrOf(addr);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t handle;
        memcpy(&handle, src + (size_t)i * sizeof(handle), sizeof(handle));
        buf[i] = Guest::ptrOf(handle);
    }
    return buf;
}

#define ASSERT_SIZE(size,val) \
    static_assert(sizeof(GuestValueT<decltype(val)>) == size, "Size of the argument doesn't match!")

#define ASSERT_SIZES(val1,val2) \
    static_assert(sizeof(GuestValueT<decltype(val1)>) == sizeof(GuestValueT<decltype(val2)>), "Both arguments must have the same size!")

#define SIGNED(val) \
    ((make_signed_t<GuestValueT<decltype(val)>>)guestValue(val))
#define UNSIGNED(val) \
    ((make_unsigned_t<GuestValueT<decltype(val)>>)guestValue(val))

#define GET_TYPE(val) \
    GuestValueT<decltype(val)>

#define Fn(type) \
    NOINLINE type

#ifdef NDEBUG
    #define FnInl(type) \
        ALWAYS_INLINE type
#else
    #define FnInl(type) \
        Fn(type)
#endif

/* Small guest functions: let LTO decide whether to inline them.  The
 * generated code is one huge TU, so a plain inline hint avoids forcing
 * the body into every call site like FnInl would. */
#ifdef NDEBUG
    #define FnSmall(type) inline type
#else
    #define FnSmall(type) Fn(type)
#endif

#define packed \
    __attribute__((__packed__))

/* Standard-defined byte-wise guest memory access. */
template<typename T>
struct GuestCellAccess
{
    static FnInl(T) get(const uint8_t *p)
    {
        T value;
        memcpy(&value, p, sizeof(T));
        return value;
    }
    static FnInl(void) set(uint8_t *p, const T value)
    {
        memcpy(p, &value, sizeof(T));
    }
};

/* Proxy returned by the toXX helpers: reading fetches the cell and writing
 * stores it. */
template<typename T>
struct GuestRef
{
    uint8_t *ptr;

    FnInl(GuestRef)(uint8_t *p) : ptr(p) {}
    GuestRef(const GuestRef &) = default;

    FnInl(operator T() const)
    {
        return GuestCellAccess<T>::get(ptr);
    }

    FnInl(GuestRef &) operator=(const T value)
    {
        GuestCellAccess<T>::set(ptr, value);
        return *this;
    }

    FnInl(GuestRef &) operator=(const GuestRef &other)
    {
        return *this = (T)other;
    }
};

template<typename T> struct GuestValue { using type = T; };
template<typename T> struct GuestValue<GuestRef<T>> { using type = T; };
template<typename T> struct IsGuestRef : false_type {};
template<typename T> struct IsGuestRef<GuestRef<T>> : true_type {};

template<typename T>
using GuestValueT = typename GuestValue<decay_t<T>>::type;

template<typename V>
FnInl(GuestValueT<V>) guestValueImpl(const V &v, true_type)
{
    return (GuestValueT<V>)v;
}
template<typename V>
FnInl(GuestValueT<V>) guestValueImpl(const V &v, false_type)
{
    /* Take the address and copy bytes for plain lvalues (notably CPU register
     * union members passed as int16_t&/int8_t&): a direct typed load through
     * the reference would lose the union alias metadata under GCC TBAA. */
    GuestValueT<V> value;
    memcpy(&value, &v, sizeof(value));
    return value;
}
template<typename V>
FnInl(GuestValueT<V>) guestValue(const V &v)
{
    return guestValueImpl(v, IsGuestRef<decay_t<V>>{});
}

template<typename D>
FnInl(void) writeGuestImpl(D &&dst, const GuestValueT<D> val, true_type)
{
    dst = val;
}
template<typename D>
FnInl(void) writeGuestImpl(D &&dst, const GuestValueT<D> val, false_type)
{
    memcpy((void *)&dst, &val, sizeof(val));
}
template<typename D, typename V>
FnInl(void) writeGuest(D &&dst, const V value)
{
    const GuestValueT<D> val = (GuestValueT<D>)value;
    writeGuestImpl((D &&)dst, val, IsGuestRef<decay_t<D>>{});
}

template<typename T>
FnInl(void) swap(T &a, GuestRef<T> b)
{
    const T av = guestValue(a);
    const T bv = (T)b;
    writeGuest(a, bv);
    b = av;
}
template<typename T>
FnInl(void) swap(GuestRef<T> a, T &b)
{
    const T av = (T)a;
    const T bv = guestValue(b);
    a = bv;
    writeGuest(b, av);
}

struct FPU
{
    static constexpr uint16_t C0 = 0b0000000100000000;
    static constexpr uint16_t C2 = 0b0000010000000000;
    static constexpr uint16_t C3 = 0b0100000000000000;
    static constexpr uint16_t IE = 0b0000000000000001; //<invalid operation

    FPU()
    {
        init();
    }

    FnInl(void) init()
    {
        control.word = 0x037F;
        status.flags = 0x0000;
        status.top = 0;
    }

    template<typename T>
    FnInl(void) storeValue(T &&val, const double value)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FPU store requires floating-point!");
        writeGuest(val, (V)value);
    }
    template<typename T>
    FnInl(void) store(T &&val)
    {
        storeValue(val, st(0));
    }

    FnInl(double &) st(const int32_t idx)
    {
        return regs[(status.top + idx) & 0x7];
    }
    FnInl(bool) isSinglePrecision() const
    {
        return (control.word & 0x0300) == 0;
    }
    FnInl(double) roundPrecision(const double value) const
    {
        /* The game switches between single (frontend) and extended (race)
         * precision with fldcw; emulate single-precision rounding for the
         * former and keep double as the extended approximation. */
        return roundPrecision(value, isSinglePrecision());
    }
    FnInl(double) roundPrecision(const double value, const bool singlePrecision) const
    {
        if (singlePrecision)
            return (double)(float)value;
        return value;
    }
    static NOINLINE double chopFallback(const double value)
    {
        return std::trunc(value);
    }
    static FnInl(double) chopValue(const double value)
    {
        /* __CHP switches x87 to truncation for frndint.  Keep the common
         * integer range in integer registers instead of calling libm trunc. */
        if (value > -2147483649.0 && value < 2147483648.0)
        {
            if (value > -1.0 && value < 1.0)
                return std::copysign(0.0, value);
            return (double)(int32_t)value;
        }
        return chopFallback(value);
    }
    FnInl(double) frndintValue(const double value) const
    {
        /* x87 FRNDINT follows the RC bits (10-11) of the control word.
         * The host floating-point environment keeps the default
         * round-to-nearest-even mode for the RC=0 case. */
        switch ((control.word >> 10) & 0x3)
        {
        case 1:
            return std::floor(value);
        case 2:
            return std::ceil(value);
        case 3:
            return chopValue(value);
        default:
            return std::nearbyint(value);
        }
    }
    FnInl(void) chop()
    {
        st(0) = chopValue(st(0));
    }

    FnInl(void) push(const double val)
    {
        status.top = (status.top - 1) & 0x7;
        regs[status.top] = val;
    }
    FnInl(void) pop()
    {
        status.top = (status.top + 1) & 0x7;
    }

    FnInl(void) compare(const double val1, const double val2)
    {
        if (val1 == val2)
        {
            status.flags = C3;
        }
        else if (val1 > val2)
        {
            status.flags = 0x0000;
        }
        else if (val1 < val2)
        {
            status.flags = C0;
        }
        else
        {
            status.flags = C3 | C2 | C0;
        }
    }

    double regs[8] = {}; //Real x87 has 80-bit (long double) registers

    struct
    {
        uint16_t word;
    } control;

    struct
    {
        uint16_t flags; //Doesn't contain "top" value, because it's not needed here
        uint16_t top;
    } status;
};

struct CPU
{
    CPU()
    {
#if NFS_GUEST64
        stackId = 0;
        stack = nullptr;
        {
            Guest::SpinLockGuard lock(Guest::registryMutex);
            const bool reused = Guest::freeStackCount != 0;
            size_t id;
            if (reused)
                id = Guest::freeStacks[--Guest::freeStackCount];
            else
            {
                id = Guest::stackCount.load();
                if (id >= Guest::MaxStacks)
                {
                    /* The per-thread guest stack pool is fixed and has no
                     * cleanup path; fail loudly instead of returning with
                     * esp == 0 and no flags. */
                    fprintf(stderr, "nfs2se: out of guest stacks (%zu)\n", Guest::MaxStacks);
                    abort();
                }
            }
            stackBase = Guest::StackBase + (uint32_t)id * Guest::StackSize;
            stack = Guest::arena + stackBase; //<the arena backs the whole guest address space
            Guest::stacks[id] = stack;
            if (!reused)
                Guest::stackCount.store(id + 1);
            stackId = id;
        }
        /* Windows reserves the arena uncommitted; back this stack now so guest
         * accesses never fault.  Keep the syscall outside the registry lock. */
        Guest::commitArena(stack, Guest::StackSize);
        esp = (int32_t)(stackBase + Guest::StackSize);
#else
        const size_t stack_size = 1 << 20;
        stack = (uint8_t *)malloc(stack_size);
        esp = (int32_t)stack + stack_size;
#endif

        flags.setWord(0x0202);
    }
    ~CPU()
    {
#if NFS_GUEST64
        if (stack)
        {
            Guest::SpinLockGuard lock(Guest::registryMutex);
            if (stackId < Guest::MaxStacks && Guest::stacks[stackId] == stack)
            {
                Guest::stacks[stackId] = nullptr;
                Guest::freeStacks[Guest::freeStackCount++] = stackId;
            }
        }
#else
        free(stack);
#endif
    }

    uint8_t *stack;
#if NFS_GUEST64
    size_t stackId;
    uint32_t stackBase = 0;
#endif

    union { int32_t eax = 0; int16_t  ax; struct { int8_t al; int8_t ah; }; };
    union { int32_t ebx = 0; int16_t  bx; struct { int8_t bl; int8_t bh; }; };
    union { int32_t ecx = 0; int16_t  cx; struct { int8_t cl; int8_t ch; }; };
    union { int32_t edx = 0; int16_t  dx; struct { int8_t dl; int8_t dh; }; };
    union { int32_t esp = 0; int16_t  sp; };
    union { int32_t ebp = 0; int16_t  bp; };
    union { int32_t esi = 0; int16_t  si; };
    union { int32_t edi = 0; int16_t  di; };

    int16_t cs = 0, ds = 0, es = 0, fs = 0, gs = 0, ss = 0;

    struct Flags
    {
        FnInl(uint16_t) getWord()
        {
            return ((uint16_t)getHi() << 8) | (uint16_t)getLo();
        }
        FnInl(void) setWord(uint16_t word)
        {
            pending = PENDING_NONE;
            setHi(word >> 8);
            setLo(word & 0xFF);
        }

        FnInl(uint8_t) getLo()
        {
            materializeCfOf();
            uint8_t lo = 0;
            lo |= (uint8_t)cf << 0;
            lo |= (uint8_t)u1 << 1;
            lo |= (uint8_t)pf << 2;
            lo |= (uint8_t)u2 << 3;
            lo |= (uint8_t)af << 4;
            lo |= (uint8_t)u3 << 5;
            lo |= (uint8_t)zf << 6;
            lo |= (uint8_t)sf << 7;
            return lo;
        }
        FnInl(void) setLo(uint8_t lo)
        {
            pending = PENDING_NONE;
            cf = (lo >> 0) & 1;
            u1 = (lo >> 1) & 1;
            pf = (lo >> 2) & 1;
            u2 = (lo >> 3) & 1;
            af = (lo >> 4) & 1;
            u3 = (lo >> 5) & 1;
            zf = (lo >> 6) & 1;
            sf = (lo >> 7) & 1;
        }

        FnInl(uint8_t) getHi()
        {
            materializeCfOf();
            uint8_t hi = 0;
            hi |= (uint8_t)u4 << 0;
            hi |= (uint8_t)u5 << 1;
            hi |= (uint8_t)df << 2;
            hi |= (uint8_t)of << 3;
            hi |= (uint8_t)u6 << 4;
            return hi;
        }
        FnInl(void) setHi(uint8_t hi)
        {
            pending = PENDING_NONE;
            u4 = (hi >> 0) & 1;
            u5 = (hi >> 1) & 1;
            df = (hi >> 2) & 1;
            of = (hi >> 3) & 1;
            u6 = (hi >> 4) & 1;
        }

        /* CF and OF are the expensive flags: keep the last add/sub operands
         * and compute them only when a consumer asks (jcc, adc/sbb, pushf).
         * ZF/SF stay eager - generated code reads flags.zf directly. */
        enum : uint8_t { PENDING_NONE = 0, PENDING_ADD, PENDING_SUB };
        uint8_t pending = PENDING_NONE;
        uint32_t pendA = 0, pendB = 0, pendR = 0;
        uint8_t pendWidth = 4;
        uint8_t pendCin = 0;

        FnInl(void) materializeCfOf()
        {
            if (pending == PENDING_NONE)
                return;
            const uint32_t bits = (uint32_t)pendWidth * 8;
            const uint32_t mask = bits == 32 ? 0xFFFFFFFFu : ((1u << bits) - 1);
            const uint32_t a = pendA & mask;
            const uint32_t b = pendB & mask;
            const uint32_t r = pendR & mask;
            const uint32_t sign = 1u << (bits - 1);
            if (pending == PENDING_ADD)
            {
                if (pendCin)
                {
                    /* a + b + 1: b may be all ones, so b + 1 carries
                     * into bit `bits`; the two-operand identity cannot
                     * see that.  Derive CF/OF from the carries. */
                    const uint32_t lowMask = (1u << (bits - 1)) - 1;
                    const uint64_t sum = (uint64_t)a + b + 1;
                    const bool carryIn = ((((uint64_t)(a & lowMask) + (b & lowMask) + 1) >> (bits - 1)) & 1) != 0;
                    cf = ((sum >> bits) & 1) != 0;
                    of = carryIn != cf;
                }
                else
                {
                    cf = r < a;
                    of = ((a ^ r) & (b ^ r) & sign) != 0;
                }
            }
            else
            {
                if (pendCin)
                {
                    /* a - b - 1: CF is the borrow out of bit `bits`,
                     * OF is the XOR of that and the borrow into the
                     * sign bit. */
                    const uint32_t lowMask = (1u << (bits - 1)) - 1;
                    const bool borrowIn = (uint64_t)(a & lowMask) < ((uint64_t)(b & lowMask) + 1);
                    cf = (uint64_t)a < ((uint64_t)b + 1);
                    of = borrowIn != cf;
                }
                else
                {
                    cf = a < b;
                    of = ((a ^ b) & (a ^ r) & sign) != 0;
                }
            }
            pending = PENDING_NONE;
        }
        FnInl(bool) getCf()
        {
            materializeCfOf();
            return cf;
        }
        FnInl(bool) getOf()
        {
            materializeCfOf();
            return of;
        }
        FnInl(void) setCfEager(bool val)
        {
            pending = PENDING_NONE;
            cf = val;
        }
        FnInl(void) setOfEager(bool val)
        {
            pending = PENDING_NONE;
            of = val;
        }

        bool cf;
        bool u1; //1
        bool pf;
        bool u2;
        bool af;
        bool u3;
        bool zf;
        bool sf;
        bool u4;
        bool u5; //1
        bool df;
        bool of;
        bool u6;
    } flags;

    FPU fpu;
};

struct Application : public CPU
{
    /* AF and PF flags are ignored */

    template<typename T>
    static FnInl(bool) getMSB(const T val)
    {
        using V = GuestValueT<T>;
        const V v = guestValue(val);
        return (v & numeric_limits<make_signed_t<V>>::min()) != 0;
    }

#if NFS_GUEST64
    /* Arena memory needs no decoder.  On Windows the chunk bitmap commits
     * pages on first touch, matching the POSIX arena's zero pages. */
    FnInl(uint8_t *) resolve(uint32_t addr) const
    {
        return Guest::resolveArena(addr);
    }
    FnInl(uint8_t *) resolve(int32_t addr) const
    {
        return resolve((uint32_t)addr);
    }
    template<typename T>
    FnInl(uint8_t *) resolve(T *ptr) const
    {
        return (uint8_t *)ptr;
    }
#endif

    template<typename T>
    FnInl(GuestRef<double>) to64f(const T addr)
    {
        return GuestRef<double>(resolve(addr));
    }
    template<typename T>
    FnInl(GuestRef<float>) to32f(const T addr)
    {
        return GuestRef<float>(resolve(addr));
    }
    template<typename T>
    FnInl(GuestRef<int64_t>) to64i(const T addr)
    {
        return GuestRef<int64_t>(resolve(addr));
    }
    template<typename T>
    FnInl(GuestRef<int32_t>) to32i(const T addr)
    {
        return GuestRef<int32_t>(resolve(addr));
    }
    template<typename T>
    FnInl(GuestRef<int16_t>) to16i(const T addr)
    {
        return GuestRef<int16_t>(resolve(addr));
    }
    template<typename T>
    FnInl(GuestRef<int8_t>) to8i(const T addr)
    {
        return GuestRef<int8_t>(resolve(addr));
    }
    FnInl(int64_t) getEdxEax()
    {
        return ((uint64_t)UNSIGNED(edx) << 32) | (uint64_t)UNSIGNED(eax);
    }

    FnInl(bool) ja()
    {
        return !flags.getCf() && !flags.zf;
    }
    FnInl(bool) jb()
    {
        return flags.getCf();
    }
    FnInl(bool) jbe()
    {
        return flags.getCf() || flags.zf;
    }
    FnInl(bool) jg()
    {
        return !flags.zf && (flags.sf == flags.getOf());
    }
    FnInl(bool) jge()
    {
        return flags.sf == flags.getOf();
    }
    FnInl(bool) jl()
    {
        return flags.sf != flags.getOf();
    }
    FnInl(bool) jle()
    {
        return flags.zf || (flags.sf != flags.getOf());
    }
    FnInl(bool) jnb()
    {
        return !flags.getCf();
    }
    FnInl(bool) jns()
    {
        return !flags.sf;
    }
    FnInl(bool) jnz()
    {
        return !flags.zf;
    }
    FnInl(bool) js()
    {
        return flags.sf;
    }
    FnInl(bool) jz()
    {
        return flags.zf;
    }

    template<typename T>
    FnInl(void) call(const T addr)
    {
        using V = GuestValueT<T>;
        const V target = guestValue(addr);
#if NFS_GUEST64
        void (*fn)(void *) = (void (*)(void *))Guest::funcPtr(gaddr(target));
#else
        void (*fn)(void *) = (void (*)(void *))(uintptr_t)target;
#endif
        esp -= 4;
        fn(this);
        esp += 4;
    }

    template<typename T>
    FnInl(void) set_ZF_SF_flags(const T val)
    {
        using V = GuestValueT<T>;
        const V v = guestValue(val);
        flags.zf = !v;
        flags.sf = getMSB(v);
    }
    FnInl(void) clr_CF_OF_flags()
    {
        flags.pending = Flags::PENDING_NONE;
        flags.of = flags.cf = 0;
    }

    template<typename T>
    FnInl(void) push32(const T val)
    {
#if !NFS_GUEST64
        /* 64-bit pointers are intentionally narrowed to guest handles by
         * gaddr(); on 32-bit every pushed value must still be exactly 4 B. */
        ASSERT_SIZE(4, val);
#endif
        esp -= 4;
        to32i(esp) = (int32_t)gaddr(guestValue(val));
    }
    template<typename T>
    FnInl(void) push16(const T val)
    {
        ASSERT_SIZE(2, val);
        esp -= 4;
        to32i(esp) = UNSIGNED(val);
    }

    template<typename T>
    FnInl(void) pop32(T &&val)
    {
        ASSERT_SIZE(4, val);
        writeGuest(val, to32i(esp));
        esp += 4;
    }
    template<typename T>
    FnInl(void) pop16(T &&val)
    {
        ASSERT_SIZE(2, val);
        writeGuest(val, to32i(esp));
        esp += 4;
    }

    FnInl(void) pusha()
    {
        const int32_t tmp = esp;
        push32(eax);
        push32(ecx);
        push32(edx);
        push32(ebx);
        push32(tmp);
        push32(ebp);
        push32(esi);
        push32(edi);
    }
    FnInl(void) popa()
    {
        int32_t tmp;
        pop32(edi);
        pop32(esi);
        pop32(ebp);
        pop32(tmp);
        pop32(ebx);
        pop32(edx);
        pop32(ecx);
        pop32(eax);
        esp = tmp;
    }

    FnInl(void) pushf()
    {
        push16(flags.getWord());
    }
    FnInl(void) popf()
    {
        uint16_t word;
        pop16(word);
        flags.setWord(word);
    }

    FnInl(void) leave()
    {
        esp = ebp;
        pop32(ebp);
    }

    FnInl(void) sahf()
    {
        flags.setLo((ah & 0xD7) | 0x02);
    }
    FnInl(void) lahf()
    {
        ah = (flags.getLo() & 0xD7) | 0x02;
    }

    template<typename T>
    FnInl(void) setnbe(T &&val) //seta
    {
        writeGuest(val, (int8_t)(!flags.getCf() && !flags.zf));
    }

    template<bool cf, typename T1, typename T2>
    FnInl(GuestValueT<T1>) addHelper(const T1 val1, const T2 val2, const unsigned cin = 0)
    {
        using V1 = GuestValueT<T1>;
        ASSERT_SIZES(val1, val2);
        const V1 a = guestValue(val1);
        const V1 b = (V1)guestValue(val2);
        /* Guest arithmetic wraps modulo 2^n; keep the addition unsigned so
         * always_inline cannot exploit signed-overflow UB. */
        const V1 val = (V1)(UNSIGNED(a) + UNSIGNED(b) + cin);
        set_ZF_SF_flags(val);
        if (cf)
        {
            flags.pending = Flags::PENDING_ADD;
            flags.pendA = (uint32_t)UNSIGNED(a);
            flags.pendB = (uint32_t)UNSIGNED(b);
            flags.pendR = (uint32_t)UNSIGNED(val);
            flags.pendWidth = (uint8_t)sizeof(V1);
            flags.pendCin = (uint8_t)cin;
        }
        else
        {
            /* INC/DEC preserve CF from the previous operation. */
            const bool oldCf = flags.getCf();
            flags.of = (getMSB(a) != getMSB(val)) && (getMSB(a) == getMSB(b));
            flags.cf = oldCf;
        }
        return val;
    }
    template<bool cf, typename T1, typename T2>
    FnInl(GuestValueT<T1>) subHelper(const T1 val1, const T2 val2, const unsigned cin = 0)
    {
        using V1 = GuestValueT<T1>;
        ASSERT_SIZES(val1, val2);
        const V1 a = guestValue(val1);
        const V1 b = (V1)guestValue(val2);
        const V1 val = (V1)(UNSIGNED(a) - UNSIGNED(b) - cin);
        set_ZF_SF_flags(val);
        if (cf)
        {
            flags.pending = Flags::PENDING_SUB;
            flags.pendA = (uint32_t)UNSIGNED(a);
            flags.pendB = (uint32_t)UNSIGNED(b);
            flags.pendR = (uint32_t)UNSIGNED(val);
            flags.pendWidth = (uint8_t)sizeof(V1);
            flags.pendCin = (uint8_t)cin;
        }
        else
        {
            const bool oldCf = flags.getCf();
            flags.of = (getMSB(a) != getMSB(val)) && (getMSB(a) != getMSB(b));
            flags.cf = oldCf;
        }
        return val;
    }

    template<typename T1, typename T2>
    FnInl(void) add(T1 &&val1, const T2 val2)
    {
        writeGuest(val1, addHelper<true>(guestValue(val1), guestValue(val2)));
    }
    template<typename T1, typename T2>
    FnInl(void) sub(T1 &&val1, const T2 val2)
    {
        writeGuest(val1, subHelper<true>(guestValue(val1), guestValue(val2)));
    }

    template<typename T>
    FnInl(void) inc(T &&val)
    {
        using V = GuestValueT<T>;
        writeGuest(val, addHelper<false>(guestValue(val), (V)1));
    }
    template<typename T>
    FnInl(void) dec(T &&val)
    {
        using V = GuestValueT<T>;
        writeGuest(val, subHelper<false>(guestValue(val), (V)1));
    }

    template<typename T1, typename T2>
    FnInl(void) adc(T1 &&val1, const T2 val2)
    {
        writeGuest(val1, addHelper<true>(guestValue(val1), guestValue(val2), flags.getCf()));
    }
    template<typename T1, typename T2>
    FnInl(void) sbb(T1 &&val1, const T2 val2)
    {
        writeGuest(val1, subHelper<true>(guestValue(val1), guestValue(val2), flags.getCf()));
    }

    template<typename T1, typename T2>
    FnInl(void) and_(T1 &&val1, const T2 val2)
    {
        ASSERT_SIZES(val1, val2);
        const GuestValueT<T1> val = (GuestValueT<T1>)(UNSIGNED(val1) & UNSIGNED(val2));
        writeGuest(val1, val);
        set_ZF_SF_flags(val);
        clr_CF_OF_flags();
    }
    template<typename T1, typename T2>
    FnInl(void) or_(T1 &&val1, const T2 val2)
    {
        ASSERT_SIZES(val1, val2);
        const GuestValueT<T1> val = (GuestValueT<T1>)(UNSIGNED(val1) | UNSIGNED(val2));
        writeGuest(val1, val);
        set_ZF_SF_flags(val);
        clr_CF_OF_flags();
    }
    template<typename T1, typename T2>
    FnInl(void) xor_(T1 &&val1, const T2 val2)
    {
        ASSERT_SIZES(val1, val2);
        const GuestValueT<T1> val = (GuestValueT<T1>)(UNSIGNED(val1) ^ UNSIGNED(val2));
        writeGuest(val1, val);
        set_ZF_SF_flags(val);
        clr_CF_OF_flags();
    }

    template<typename T1, typename T2>
    FnInl(void) cmp(const T1 val1, const T2 val2)
    {
        subHelper<true>(val1, val2);
    }
    template<typename T1, typename T2>
    FnInl(void) test(const T1 val1, const T2 val2)
    {
        ASSERT_SIZES(val1, val2);
        const GuestValueT<T1> val = (GuestValueT<T1>)(UNSIGNED(val1) & UNSIGNED(val2));
        set_ZF_SF_flags(val);
        clr_CF_OF_flags();
    }

    FnInl(void) div8(const uint8_t val)
    {
        const uint8_t quotient  = UNSIGNED(ax) / val;
        const uint8_t remainder = UNSIGNED(ax) % val;
        ah = remainder;
        al = quotient;
    } //flags undefined, no exceptions
    FnInl(void) div32(const uint32_t val)
    {
        const uint64_t edx_eax = getEdxEax();
        eax = edx_eax / val;
        edx = edx_eax % val;
    } //flags undefined, no exceptions
    FnInl(void) idiv32(const int32_t val)
    {
        const int64_t edx_eax = getEdxEax();
        eax = edx_eax / val;
        edx = edx_eax % val;
    } //flags undefined, no exceptions

    // mul32/imul32 do not update CF/OF in this emulation.
    FnInl(void) mul32(const uint32_t val)
    {
        const uint64_t edx_eax = (uint64_t)UNSIGNED(eax) * (uint64_t)val;
        eax = edx_eax;
        edx = edx_eax >> 32;
    }
    FnInl(void) imul32(const int32_t val)
    {
        const uint64_t edx_eax = (int64_t)eax * (int64_t)val;
        eax = edx_eax;
        edx = edx_eax >> 32;
    }
    template<typename T1, typename T2>
    FnInl(void) imul32(T1 &&val1, const T2 val2)
    {
        /* x86 truncates the signed product to 32 bits; multiply unsigned so
         * the compiler does not treat the overflow as undefined. */
        writeGuest(val1, (int32_t)(UNSIGNED(val1) * UNSIGNED(val2)));
    }
    template<typename T1, typename T2, typename T3>
    FnInl(void) imul32(T1 &&val1, const T2 val2, const T3 val3)
    {
        writeGuest(val1, (int32_t)(UNSIGNED(val2) * UNSIGNED(val3)));
    }
    template<typename T1, typename T2>
    FnInl(void) imul16(T1 &&val1, const T2 val2)
    {
        using V1 = GuestValueT<T1>;
        writeGuest(val1, (V1)(UNSIGNED(val1) * UNSIGNED(val2)));
    }

    template<typename T1, typename T2>
    FnInl(void) shr(T1 &&val1, const T2 val2)
    {
        /* x86 masks the count to 5 bits and leaves the flags untouched for
         * count 0.  Do the shift on an unsigned value so left shifts and the
         * carry extraction cannot overflow a signed type. */
        using V1 = GuestValueT<T1>;
        const uint32_t count = (uint32_t)guestValue(val2) & 31u;
        if (count == 0)
            return;
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        const uint32_t val = UNSIGNED(val1);
        if (count == 1)
            flags.setOfEager(getMSB(val1));
        flags.setCfEager(count <= width ? (val >> (count - 1)) & 1u : 0u);
        const V1 result = (V1)(count < width ? (val >> count) : 0u);
        writeGuest(val1, result);
        set_ZF_SF_flags(result);
    }
    template<typename T1, typename T2>
    FnInl(void) sar(T1 &&val1, const T2 val2)
    {
        using V1 = GuestValueT<T1>;
        const uint32_t count = (uint32_t)guestValue(val2) & 31u;
        if (count == 0)
            return;
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        const int32_t val = SIGNED(val1);
        if (count == 1)
            flags.setOfEager(0);
        int32_t result;
        if (count >= width)
        {
            result = val < 0 ? -1 : 0;
            flags.setCfEager(val < 0);
        }
        else
        {
            flags.setCfEager((val >> (count - 1)) & 1);
            result = val >> count;
        }
        const V1 stored = (V1)result;
        writeGuest(val1, stored);
        set_ZF_SF_flags(stored);
    }
    template<typename T1, typename T2>
    FnInl(void) shl(T1 &&val1, const T2 val2)
    {
        using V1 = GuestValueT<T1>;
        const uint32_t count = (uint32_t)guestValue(val2) & 31u;
        if (count == 0)
            return;
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        const uint32_t val = UNSIGNED(val1);
        const bool carry = count <= width ? ((val >> (width - count)) & 1u) != 0 : false;
        const V1 stored = (V1)((uint32_t)val << count);
        writeGuest(val1, stored);
        flags.setCfEager(carry);
        if (count == 1)
            flags.setOfEager(carry != getMSB(stored));
        set_ZF_SF_flags(stored);
    }

    template<typename T1, typename T2>
    FnInl(void) rol(T1 &&val1, const T2 val2)
    {
        using V1 = GuestValueT<T1>;
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        uint32_t count = (uint32_t)guestValue(val2) & 31u;
        count %= width;
        if (count == 0)
            return;
        const uint32_t val = UNSIGNED(val1);
        writeGuest(val1, (V1)((val << count) | (val >> (width - count))));
    }
    template<typename T1, typename T2>
    FnInl(void) ror(T1 &&val1, const T2 val2)
    {
        using V1 = GuestValueT<T1>;
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        uint32_t count = (uint32_t)guestValue(val2) & 31u;
        count %= width;
        if (count == 0)
            return;
        const uint32_t val = UNSIGNED(val1);
        writeGuest(val1, (V1)((val >> count) | (val << (width - count))));
    }

    template<typename T>
    FnInl(void) neg(T &&val)
    {
        writeGuest(val, (GuestValueT<T>)(0u - UNSIGNED(val)));
    }

    template<typename T1, typename T2, typename T3>
    FnInl(void) shrd(T1 &&val1, const T2 val2, const T3 cnt)
    {
        using V1 = GuestValueT<T1>;
        ASSERT_SIZES(val1, val2);
        const uint32_t width = (uint32_t)(sizeof(V1) << 3);
        const uint32_t count = (uint32_t)guestValue(cnt) & 31u;
        if (count == 0)
            return;
        const uint32_t val1u = UNSIGNED(val1);
        const uint32_t val2u = UNSIGNED(val2);
        const V1 result = count >= width ? (V1)0 : (V1)((val1u >> count) | (val2u << (width - count)));
        writeGuest(val1, result);
    }

    template<typename T>
    FnInl(void) bsr(T &&val1, const uint32_t val2)
    {
        if (val2)
        {
            writeGuest(val1, (GuestValueT<T>)(0x1F - __builtin_clz(val2)));
            flags.zf = 0;
        }
        else
        {
            flags.zf = 1;
        }
    }

    /* DF flag is ignored */

    FnInl(void) movsb()
    {
#ifdef __SANITIZE_ADDRESS__
        /* Diagnostic builds only: the original game performs a 1-byte write
         * just past a 4096-byte buffer (sub_4B2824).  Harmless on glibc, but
         * it is the first ASan report and hides every later error.  Skip
         * accesses to poisoned bytes so ASan can continue to the real bug. */
        uint8_t *dst = resolve(edi), *src = resolve(esi);
        if (!__asan_address_is_poisoned(dst) && !__asan_address_is_poisoned(src))
            *dst = *src;
#else
        to8i(edi) = to8i(esi);
#endif
        esi += 1;
        edi += 1;
    }
    FnInl(void) movsw()
    {
        to16i(edi) = to16i(esi);
        esi += 2;
        edi += 2;
    }
    FnInl(void) movsd()
    {
        to32i(edi) = to32i(esi);
        esi += 4;
        edi += 4;
    }

    FnInl(void) stosb()
    {
        to8i(edi) = al;
        edi += 1;
    }
    FnInl(void) stosd()
    {
        to32i(edi) = eax;
        edi += 4;
    }

    FnInl(void) scasb()
    {
        const int8_t val = al - (int8_t)to8i(edi);
        set_ZF_SF_flags(val);
        edi += 1;
    }

    FnInl(void) cmpsb()
    {
        cmp(to8i(esi), to8i(edi));
        esi += 1;
        edi += 1;
    }

    FnInl(void) cpuid()
    {
        /* The C++ port has no MMX/SSE instruction model: the generator
         * clears every MMX function body.  Report no supported CPUID leaves
         * so the game always takes its scalar (no-MMX) fallback path. */
        eax = 0;
        ebx = 0;
        ecx = 0;
        edx = 0;
    }

    /* FPU */

    FnInl(void) finit()
    {
        fpu.init();
    }

    template<typename T>
    FnInl(void) fnstsw(T &&val)
    {
        writeGuest(val, fpu.status.flags);
    }

    template<typename T>
    FnInl(void) fstcw(T &&val)
    {
        writeGuest(val, fpu.control.word);
    }
    FnInl(void) fldcw(const int16_t val)
    {
        fpu.control.word = val;
    }

    FnInl(void) fldz()
    {
        fpu.push(0.0);
    }
    FnInl(void) fld1()
    {
        fpu.push(1.0);
    }

    FnInl(void) fchs()
    {
        fpu.st(0) = -fpu.st(0);
    }

    FnInl(void) frndint()
    {
        fpu.st(0) = fpu.frndintValue(fpu.st(0));
    }

    FnInl(void) fcompp()
    {
        fpu.compare(fpu.st(0), fpu.st(1));
        fpu.pop();
        fpu.pop();
    }

    template<typename T>
    FnInl(double) x87Fild(const T &val)
    {
        using V = GuestValueT<T>;
        static_assert(!is_floating_point<V>::value, "FILD requires integer!");
        alignas(max<size_t>(sizeof(V), 4)) MAYBE_VOLATILE const V valAligned = guestValue(val);
        assert((uintptr_t)&valAligned % 4 == 0);
        return (double)valAligned;
    }
    template<typename T>
    FnInl(void) fild(const T &val)
    {
        fpu.push(x87Fild(val));
    }
    template<typename T>
    FnInl(void) fld(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FLD requires floating-point!");
        fpu.push(guestValue(val));
    }
    FnInl(void) fld_st(const int32_t num)
    {
        fpu.push(fpu.st(num));
    }

    template<typename T>
    FnInl(void) fistpValue(T &&val, const double v)
    {
        using V = GuestValueT<T>;
        static_assert(!is_floating_point<V>::value, "FISTP requires integer!");
        /* Real FISTP converts with the current rounding mode (the game uses
         * truncation) and writes the integer indefinite value, setting IE,
         * when the rounded result does not fit.  A plain C++ cast would be
         * undefined behaviour instead. */
        bool fits;
        if (sizeof(V) == 8)
            fits = v >= -9223372036854775808.0 && v < 9223372036854775808.0;
        else if (sizeof(V) == 4)
            fits = v > -2147483649.0 && v < 2147483648.0;
        else if (sizeof(V) == 2)
            fits = v > -32769.0 && v < 32768.0;
        else
            fits = v > -129.0 && v < 128.0;
        if (fits)
            writeGuest(val, (V)v);
        else
        {
            writeGuest(val, numeric_limits<V>::min());
            fpu.status.flags |= FPU::IE;
        }
    }
    template<typename T>
    FnInl(void) fistp(T &&val)
    {
        const double v = fpu.st(0);
        fpu.pop();
        fistpValue(val, v);
    }
    template<typename T>
    FnInl(void) fstp(T &&val)
    {
        fpu.store(val);
        fpu.pop();
    }
    FnInl(void) fstp_st(const int32_t num)
    {
        fpu.st(num) = fpu.st(0);
        fpu.pop();
    }
    template<typename T>
    FnInl(void) fst(T &&val)
    {
        fpu.store(val);
    }
    FnInl(void) fst_st(const int32_t num)
    {
        fpu.st(num) = fpu.st(0);
    }

    FnInl(void) fsqrt()
    {
        fpu.st(0) = fpu.roundPrecision(sqrt(fpu.st(0)));
    }
    FnInl(void) fcos()
    {
        fpu.st(0) = fpu.roundPrecision(cos(fpu.st(0)));
    }
    FnInl(void) fptan()
    {
        fpu.st(0) = fpu.roundPrecision(tan(fpu.st(0)));
        fpu.push(1.0);
    }

    FnInl(void) fxch_st(const int32_t num)
    {
        swap(fpu.st(0), fpu.st(num));
    }

    template<typename T>
    FnInl(void) fcomp(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FCOMP requires floating-point!");
        fpu.compare(fpu.st(0), guestValue(val));
        fpu.pop();
    }
    FnInl(void) fcomp_st(const int32_t num)
    {
        fpu.compare(fpu.st(0), fpu.st(num));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fadd(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FADD requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(fpu.st(0) + guestValue(val));
    }
    FnInl(void) fadd_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) + fpu.st(num2));
    }
    FnInl(void) faddp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) + fpu.st(num2));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fsub(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FSUB requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(fpu.st(0) - guestValue(val));
    }
    FnInl(void) fsub_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) - fpu.st(num2));
    }
    FnInl(void) fsubp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) - fpu.st(num2));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fsubr(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FSUBR requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(guestValue(val) - fpu.st(0));
    }
    FnInl(void) fsubrp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num2) - fpu.st(num1));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fmul(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FMUL requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(fpu.st(0) * guestValue(val));
    }
    FnInl(void) fmul_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) * fpu.st(num2));
    }
    FnInl(void) fmulp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) * fpu.st(num2));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fdiv(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FDIV requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(fpu.st(0) / guestValue(val));
    }
    FnInl(void) fdiv_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) / fpu.st(num2));
    }
    FnInl(void) fdivp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num1) / fpu.st(num2));
        fpu.pop();
    }

    template<typename T>
    FnInl(void) fdivr(const T val)
    {
        using V = GuestValueT<T>;
        static_assert(is_floating_point<V>::value, "FDIVR requires floating-point!");
        fpu.st(0) = fpu.roundPrecision(guestValue(val) / fpu.st(0));
    }
    FnInl(void) fdivrp_st(const int32_t num1, const int32_t num2)
    {
        fpu.st(num1) = fpu.roundPrecision(fpu.st(num2) / fpu.st(num1));
        fpu.pop();
    }
};
