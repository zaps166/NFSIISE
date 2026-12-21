/* Guest address-space and wrapper ABI implementation. */

#if NFS_GUEST64
# ifndef _WIN32
#include <sys/mman.h>
#  ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#  endif
#  ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#  endif
# endif
#endif

namespace Guest
{
#if NFS_GUEST64
    uint8_t *arena = nullptr;
#ifdef _WIN32
    std::atomic<uint64_t> committedChunks[CommitChunkCount / 64] = {};
    static SpinLock commitMutex;
#endif
    SpinLock registryMutex;
    uint8_t *stacks[MaxStacks] = {};
    size_t freeStacks[MaxStacks] = {};
    size_t freeStackCount = 0;
    std::atomic<size_t> stackCount = {};
    void *funcs[MaxFuncs] = {};
    ObjRange objRanges[MaxObjs] = {};
    std::atomic<size_t> objRangeCount = {};
    /* Seqlock for lock-free ptrOf() readers: writers bump this before and
     * after every mutation of objRanges[], readers retry on a change. */
    std::atomic<uint32_t> objGen = {};
    ObjFreeRun objFreeRuns[MaxObjs] = {};
    size_t objFreeRunCount = 0;
    uint32_t objNextBase = ObjBase;
    std::atomic<size_t> funcCount = {};

    void initArena()
    {
        /* Reserve the whole 32-bit address space as anonymous pages.  The
         * pages are materialised on first write, so the resident set stays
         * small; the reservation only guarantees that guest pointer
         * arithmetic can never land in unrelated host memory. */
        constexpr size_t arenaSize = 1ull << 32;
# ifdef _WIN32
        /* Windows has no mmap(); reserve the same contiguous 32-bit address
         * window.  Committing all 4 GiB up front can fail on machines with a
         * small pagefile, so the pages the guest can reach are committed when
         * their allocation is created (data/bss, stacks and guest heap). */
        arena = (uint8_t *)VirtualAlloc(nullptr, arenaSize,
            MEM_RESERVE, PAGE_NOACCESS);
        if (!arena)
            arena = (uint8_t *)VirtualAlloc(nullptr, arenaSize,
                MEM_RESERVE, PAGE_READWRITE);
        if (!arena)
            fprintf(stderr, "nfs2se: VirtualAlloc reserve 4GiB failed (err=%lu)\n", GetLastError());
# else
        void *p = mmap(nullptr, arenaSize, PROT_READ | PROT_WRITE,
            MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED)
            p = mmap(nullptr, arenaSize, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        arena = (p == MAP_FAILED) ? nullptr : (uint8_t *)p;
# endif
        /* The flat address mapping is unconditional, so a failed
         * reservation cannot fall back to a slower decoder. */
        if (!arena)
        {
            fprintf(stderr, "nfs2se: cannot reserve the 4 GiB guest arena\n");
            abort();
        }

        /* Wrappers write through exported _data/_bss pointers directly, the
         * image must be copied into committed pages and the guest may read
         * low addresses that are only backed by zero pages on POSIX, so back
         * the whole low region first. */
        commitArena(arena, StackBase);
        /* Materialize the initial data image inside the arena at its guest
         * offset; bss and the unused gaps are already zero pages. */
        memcpy(arena + DataBase, &_dataInit, sizeof(_dataInit));
    }

    /* Back arena pages on Windows; VirtualAlloc() rounds to page boundaries
     * itself.  POSIX mmap() pages are already writable, so this is a no-op. */
    void commitArena(uint8_t *ptr, size_t size)
    {
#ifdef _WIN32
        if (!arena || !ptr)
            return;
        const uintptr_t pageSize = (uintptr_t)4096;
        uintptr_t start = (uintptr_t)ptr & ~(pageSize - 1);
        uintptr_t end = ((uintptr_t)ptr + size + pageSize - 1) & ~(pageSize - 1);
        const uintptr_t arenaStart = (uintptr_t)arena;
        const uintptr_t arenaEnd = arenaStart + (1ull << 32);
        if (start < arenaStart)
            start = arenaStart;
        if (end > arenaEnd)
            end = arenaEnd;
        /* Commit whole chunks: the bitmap marks a chunk as ready, so a
         * partially committed chunk would let the fast path skip a faulting
         * page. */
        const uintptr_t chunkSize = (uintptr_t)1 << CommitChunkShift;
        start &= ~(chunkSize - 1);
        end = (end + chunkSize - 1) & ~(chunkSize - 1);
        if (end > arenaEnd)
            end = arenaEnd;
        if (end <= start)
            return;
        if (!VirtualAlloc((void *)start, end - start, MEM_COMMIT, PAGE_READWRITE))
        {
            fprintf(stderr, "nfs2se: VirtualAlloc commit failed at %p size=%zu (err=%lu)\n",
                (void *)start, (size_t)(end - start), GetLastError());
            return;
        }
        const uint32_t first = (uint32_t)((start - arenaStart) >> CommitChunkShift);
        const uint32_t last = (uint32_t)((end - arenaStart - 1) >> CommitChunkShift);
        for (uint32_t chunk = first; chunk <= last; ++chunk)
            committedChunks[chunk >> 6].fetch_or(1ull << (chunk & 63), std::memory_order_release);
#else
        (void)ptr;
        (void)size;
#endif
    }

#ifdef _WIN32
    void commitArenaChunk(uint32_t addr)
    {
        const uint32_t chunk = addr >> CommitChunkShift;
        const uint64_t mask = 1ull << (chunk & 63);
        std::atomic<uint64_t> &word = committedChunks[chunk >> 6];
        if (word.load(std::memory_order_relaxed) & mask)
            return;
        SpinLockGuard lock(commitMutex);
        if (word.load(std::memory_order_relaxed) & mask)
            return;
        commitArena(arena + ((size_t)chunk << CommitChunkShift), (size_t)1 << CommitChunkShift);
    }
#endif
#endif

#if NFS_GUEST64
    /* Writer-side search; the caller must hold registryMutex. */
    static size_t findObjRangeIndex(uint32_t addr)
    {
        size_t lo = 0, hi = objRangeCount.load(std::memory_order_relaxed);
        while (lo < hi)
        {
            const size_t mid = lo + ((hi - lo) >> 1);
            if (objRanges[mid].end <= addr)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo;
    }

    /* Reader-side lookup; writers publish through objGen, so ptrOf() does not
     * need registryMutex.  The range copy prevents a writer from replacing
     * the entry between the search and the host-pointer load. */
    static bool findObjRange(uint32_t addr, ObjRange &range)
    {
        for (;;)
        {
            const uint32_t gen = objGen.load(std::memory_order_acquire);
            if (gen & 1)
                continue;
            const size_t idx = findObjRangeIndex(addr);
            const size_t count = objRangeCount.load(std::memory_order_acquire);
            const bool found = idx < count && addr >= objRanges[idx].base && addr < objRanges[idx].end;
            if (found)
                range = objRanges[idx];
            if (objGen.load(std::memory_order_acquire) == gen)
                return found;
        }
    }

    /* Carve a span out of a recycled range, or bump the high-water mark. */
    static uint32_t reserveObjRange(uint32_t span)
    {
        for (size_t i = 0; i < objFreeRunCount; ++i)
        {
            if (objFreeRuns[i].end - objFreeRuns[i].base >= span)
            {
                const uint32_t base = objFreeRuns[i].base;
                objFreeRuns[i].base += span;
                if (objFreeRuns[i].base == objFreeRuns[i].end)
                {
                    for (size_t j = i + 1; j < objFreeRunCount; ++j)
                        objFreeRuns[j - 1] = objFreeRuns[j];
                    --objFreeRunCount;
                }
                return base;
            }
        }
        const uint64_t end = (uint64_t)objNextBase + span;
        if (end > ObjLimit)
            return 0;
        const uint32_t base = objNextBase;
        objNextBase = (uint32_t)end;
        return base;
    }

    static void releaseObjRange(uint32_t base, uint32_t end)
    {
        size_t pos = 0;
        while (pos < objFreeRunCount && objFreeRuns[pos].base < base)
            ++pos;
        if (pos && objFreeRuns[pos - 1].end == base)
        {
            objFreeRuns[pos - 1].end = end;
            if (pos < objFreeRunCount && end == objFreeRuns[pos].base)
            {
                objFreeRuns[pos - 1].end = objFreeRuns[pos].end;
                for (size_t j = pos + 1; j < objFreeRunCount; ++j)
                    objFreeRuns[j - 1] = objFreeRuns[j];
                --objFreeRunCount;
            }
            return;
        }
        if (pos < objFreeRunCount && end == objFreeRuns[pos].base)
        {
            objFreeRuns[pos].base = base;
            return;
        }
        if (objFreeRunCount < MaxObjs)
        {
            for (size_t j = objFreeRunCount; j > pos; --j)
                objFreeRuns[j] = objFreeRuns[j - 1];
            objFreeRuns[pos].base = base;
            objFreeRuns[pos].end = end;
            ++objFreeRunCount;
        }
    }
#endif

    NOINLINE void *ptrOf(uint32_t addr)
    {
#if NFS_GUEST64
        /* Error sentinels returned by wrappers must survive the 32-bit trip. */
        if (addr == 0)
            return nullptr;
        if (addr == 0xFFFFFFFFu)
            return (void *)-1;
        if (!arena)
            return nullptr;
        /* Everything below ObjBase is backed by the flat arena at its guest
         * offset: data, bss, thread stacks, guest heap and the gaps.
         * resolveArena() commits the chunk on Windows; using arena + addr
         * directly made wrappers fault on the first not-yet-committed page. */
        if (addr < ObjBase)
            return resolveArena(addr);
        /* Synthetic host objects live in their own ranges and are decoded by
         * binary search.  Ranges are half-open and non-overlapping, so the
         * offset the guest added is just addr - range.base. */
        ObjRange range;
        if (findObjRange(addr, range))
            return (uint8_t *)range.host + (addr - range.base);
        /* Unregistered object handles must not fall through to the arena. */
        return nullptr;
#else
        return (void *)(uintptr_t)addr;
#endif
    }

#if NFS_GUEST64
    NOINLINE uint32_t addrOf(void *ptr)
    {
        return addrOfSized(ptr, 0);
    }

    NOINLINE uint32_t addrOfSized(void *ptr, size_t size)
    {
        /* NULL and INVALID_HANDLE_VALUE are sentinels, not object pointers.
         * Use uintptr_t arithmetic below: signed ptrdiff_t wraps for pointers
         * above the arenas and used to classify (void *)-1 as _data. */
        if (!ptr)
            return 0;
        if (ptr == (void *)-1)
            return 0xFFFFFFFFu;
        const uintptr_t u = (uintptr_t)ptr;
        /* Data, bss, stacks and the guest heap are all arena pointers, so a
         * single range check maps them back to their guest offsets. */
        const uintptr_t arenaAddr = (uintptr_t)arena;
        if (arena && u >= arenaAddr && u - arenaAddr < (1ull << 32))
            return (uint32_t)(u - arenaAddr);
        /* Only the object registry needs the lock; the checks above are
         * read-only and use atomics for the published stacks/counter. */
        SpinLockGuard lock(registryMutex);
        const size_t count = objRangeCount.load(std::memory_order_relaxed);
        for (size_t i = 0; i < count; ++i)
            if (objRanges[i].host == ptr)
                return objRanges[i].base;
        if (count >= MaxObjs || size > ObjLimit - ObjBase)
            return 0xFFFFFFFFu; //<INVALID_HANDLE_VALUE instead of an OOB write
        if (!size)
            size = ObjDefaultSize;
        const uint32_t base = reserveObjRange((uint32_t)size);
        if (!base)
            return 0xFFFFFFFFu;
        objGen.fetch_add(1, std::memory_order_acq_rel);
        size_t pos = 0;
        while (pos < count && objRanges[pos].base < base)
            ++pos;
        for (size_t j = count; j > pos; --j)
            objRanges[j] = objRanges[j - 1];
        objRanges[pos].base = base;
        objRanges[pos].end = base + (uint32_t)size;
        objRanges[pos].host = ptr;
        objRangeCount.store(count + 1, std::memory_order_release);
        objGen.fetch_add(1, std::memory_order_release);
        return base;
    }
#endif

#if NFS_GUEST64
    uint32_t funcHandle(void *fn)
    {
        SpinLockGuard lock(registryMutex);
        for (size_t i = 0; i < funcCount; ++i)
            if (funcs[i] == fn)
                return FuncBase + (uint32_t)i;
        const size_t idx = funcCount.load();
        assert(idx < MaxFuncs);
        funcs[idx] = fn;
        funcCount.store(idx + 1);
        return FuncBase + (uint32_t)idx;
    }
#endif

    void *funcPtr(uint32_t addr)
    {
#if NFS_GUEST64
        if (addr >= FuncBase && addr - FuncBase < funcCount)
            return funcs[addr - FuncBase];
        return nullptr;
#else
        return (void *)(uintptr_t)addr;
#endif
    }

#if NFS_GUEST64
    /* Guest-visible malloc/calloc memory lives inside the reserved arena so
     * guest pointer arithmetic stays within guest memory.  Allocations are
     * rounded up to 4 KiB pages so free/reuse stays simple: metadata is kept
     * host-side (the guest can overwrite its own blocks, but not our
     * bookkeeping). */
    constexpr uint32_t GuestHeapStart = 0x30000000; //<above stack region, below FuncBase
    constexpr uint32_t GuestHeapEnd = 0x70000000;
    constexpr uint32_t GuestPageSize = 4096;
    constexpr size_t MaxGuestAllocs = 8192;
    constexpr size_t MaxGuestFreeRuns = 8192;

    struct GuestAllocRec { uint32_t addr, pages; };
    struct GuestFreeRun { uint32_t addr, pages; };
    static GuestAllocRec guestAllocs[MaxGuestAllocs];
    static size_t guestAllocCount = 0;
    static GuestFreeRun guestFreeRuns[MaxGuestFreeRuns];
    static size_t guestFreeRunCount = 0;
    static uint32_t guestHeapNext = GuestHeapStart;
#endif

    void *guestAlloc(size_t size)
    {
#if NFS_GUEST64
        if (!arena || !size)
        {
# ifdef _WIN32
            fprintf(stderr, "nfs2se: guestAlloc fail: arena=%p size=%zu\n", (void *)arena, size);
# endif
            return nullptr;
        }
        const uint32_t pages = (uint32_t)((size + GuestPageSize - 1) / GuestPageSize);
        SpinLockGuard lock(registryMutex);
        if (guestAllocCount >= MaxGuestAllocs)
        {
            fprintf(stderr, "nfs2se: too many live guest allocations (%zu)\n", MaxGuestAllocs);
            return nullptr;
        }
        uint32_t addr = 0;
        for (size_t i = 0; i < guestFreeRunCount; ++i)
        {
            if (guestFreeRuns[i].pages >= pages)
            {
                addr = guestFreeRuns[i].addr;
                guestFreeRuns[i].addr += pages * GuestPageSize;
                guestFreeRuns[i].pages -= pages;
                if (!guestFreeRuns[i].pages)
                {
                    for (size_t j = i + 1; j < guestFreeRunCount; ++j)
                        guestFreeRuns[j - 1] = guestFreeRuns[j];
                    --guestFreeRunCount;
                }
                break;
            }
        }
        if (!addr)
        {
            const uint64_t end = (uint64_t)guestHeapNext + (uint64_t)pages * GuestPageSize;
            if (end > GuestHeapEnd)
            {
# ifdef _WIN32
                fprintf(stderr, "nfs2se: guestAlloc out of arena: addr=%llu size=%zu\n", (unsigned long long)guestHeapNext, size);
# endif
                return nullptr;
            }
            addr = guestHeapNext;
            guestHeapNext = (uint32_t)end;
        }
        guestAllocs[guestAllocCount].addr = addr;
        guestAllocs[guestAllocCount].pages = pages;
        ++guestAllocCount;
        uint8_t *p = arena + addr;
        /* Back the allocation plus a 64 KiB guard: the original game reads
         * and writes slightly past some buffers, which the POSIX arena
         * tolerates as zero pages. */
        commitArena(p, (size_t)pages * GuestPageSize + 64 * 1024);
        return p;
#else
        return malloc(size);
#endif
    }

#if NFS_GUEST64
    void guestFree(uint32_t addr)
    {
        if (addr < GuestHeapStart || addr >= GuestHeapEnd)
            return;
        SpinLockGuard lock(registryMutex);
        size_t idx = 0;
        while (idx < guestAllocCount && guestAllocs[idx].addr != addr)
            ++idx;
        if (idx == guestAllocCount)
            return; //<unknown, interior or already freed pointer: ignore
        const uint32_t pages = guestAllocs[idx].pages;
        guestAllocs[idx] = guestAllocs[--guestAllocCount];

        size_t pos = 0;
        while (pos < guestFreeRunCount && guestFreeRuns[pos].addr < addr)
            ++pos;
        if (pos && guestFreeRuns[pos - 1].addr + guestFreeRuns[pos - 1].pages * GuestPageSize == addr)
        {
            guestFreeRuns[pos - 1].pages += pages;
            if (pos < guestFreeRunCount &&
                addr + pages * GuestPageSize == guestFreeRuns[pos].addr)
            {
                guestFreeRuns[pos - 1].pages += guestFreeRuns[pos].pages;
                for (size_t j = pos + 1; j < guestFreeRunCount; ++j)
                    guestFreeRuns[j - 1] = guestFreeRuns[j];
                --guestFreeRunCount;
            }
            return;
        }
        if (pos < guestFreeRunCount && addr + pages * GuestPageSize == guestFreeRuns[pos].addr)
        {
            guestFreeRuns[pos].addr = addr;
            guestFreeRuns[pos].pages += pages;
            return;
        }
        if (guestFreeRunCount < MaxGuestFreeRuns)
        {
            for (size_t j = guestFreeRunCount; j > pos; --j)
                guestFreeRuns[j] = guestFreeRuns[j - 1];
            guestFreeRuns[pos].addr = addr;
            guestFreeRuns[pos].pages = pages;
            ++guestFreeRunCount;
        }
    }
#endif

#if NFS_GUEST64
    void freeHandle(uint32_t handle)
    {
        /* The game's free() receives a 32-bit handle.  Guest heap handles are
         * arena offsets: recycle their pages instead of leaving a permanent
         * bump-allocator leak.  Never free() the pointer itself - the arena
         * is one big reservation, not individual malloc blocks. */
        if (handle >= GuestHeapStart && handle < GuestHeapEnd)
        {
            guestFree(handle);
            return;
        }
        if (handle < ObjBase)
            return;
        SpinLockGuard lock(registryMutex);
        const size_t idx = findObjRangeIndex(handle);
        const size_t count = objRangeCount.load(std::memory_order_relaxed);
        if (idx >= count || handle != objRanges[idx].base)
            return; //<unknown, interior or already freed handle
        const uint32_t base = objRanges[idx].base, end = objRanges[idx].end;
        /* Never free the host pointer: ranges also hold stack slots, interior
         * pointers and SDL/WIN32 handles.  The owning wrapper releases them
         * through its own API.  Only unregister the range and recycle its
         * guest addresses here. */
        objGen.fetch_add(1, std::memory_order_acq_rel);
        for (size_t j = idx + 1; j < count; ++j)
            objRanges[j - 1] = objRanges[j];
        objRangeCount.store(count - 1, std::memory_order_release);
        objGen.fetch_add(1, std::memory_order_release);
        releaseObjRange(base, end);
    }
#endif

#if NFS_GUEST64
    void registerFunc(uint32_t handle, void *fn)
    {
        SpinLockGuard lock(registryMutex);
        assert(handle >= FuncBase && handle - FuncBase < MaxFuncs);
        const size_t idx = handle - FuncBase;
        funcs[idx] = fn;
        if (funcCount <= idx)
            funcCount = idx + 1;
    }
#endif
}

void *audio_game_thread;

#if NFS_GUEST64
/* Exported to the C wrappers so they can store host pointers in guest structs.
 * In 32-bit builds guest addresses are plain host pointers. */
extern "C" uint32_t nfsGuestAddr(void *ptr)
{
    return Guest::addrOf(ptr);
}

extern "C" void *nfsGuestPtr(uint32_t addr)
{
    return Guest::ptrOf(addr);
}

extern "C" void *nfsGuestFunc(uint32_t handle)
{
    return Guest::funcPtr(handle);
}

extern "C" void *nfsGuestAlloc(size_t size)
{
    return Guest::guestAlloc(size);
}

extern "C" void nfsGuestFree(uint32_t addr)
{
    Guest::freeHandle(addr);
}
#endif

#if NFS_GUEST64
static void initGuestVariables();
#endif

extern "C" void nfs2seEntrypoint()
{
#if NFS_GUEST64
    Guest::initArena();
    initGuestVariables();
    initGuestFuncs();
#endif
    Game game, audio;
    audio_game_thread = &audio;
    game._start();
}

#ifdef SWAP_WINDOW_AND_GL_THREAD
extern "C" int32_t WrapperStartInThread(void *startAddress)
{
    WrapperInit();
    const std::size_t contextSize = sizeof(Game) > Guest::ObjDefaultSize ? sizeof(Game) : Guest::ObjDefaultSize;
    Game *newGameContext = static_cast<Game *>(Guest::guestAlloc(contextSize));
    if (!newGameContext)
    {
        std::fprintf(stderr, "nfs2se: out of guest arena for a Game context\n");
        std::abort();
    }
    std::memset(static_cast<void *>(newGameContext), 0, contextSize);
    new (newGameContext) Game();
    auto start = reinterpret_cast<void (*)(void *)>(startAddress);
    try
    {
        std::thread([newGameContext, start]() { start(newGameContext); }).detach();
    }
    catch (...)
    {
        std::fprintf(stderr, "nfs2se: cannot start game thread\n");
        std::abort();
    }
    return 0;
}
#endif

/* External functions */

#undef sub_41B250
extern "C" void sub_41B250(Game &game, int32_t arg1, void *arg2)
{
    game.eax = arg1;
    /* arg2 is the arena path buffer from fetchTrackRecords(); gaddr() turns
     * it into a handle that the flat mapping resolves directly. */
    game.edx = gaddr(arg2);
    game._sub_41B250();
}

extern "C" void wrap_regparm2(Game &game, void (*func)(Game &), void *arg0, int32_t arg1)
{
    game.eax = gaddr(arg0);
    game.edx = arg1;
    func(game);
}

extern "C" int32_t wrap_stdcall2_ret(Game &game, void (*func)(Game &), void *arg0, void *arg1)
{
    game.push32(gaddr(arg1));
    game.push32(gaddr(arg0));
    game.esp -= 4;
    func(game);
    game.esp += 4;
    return game.eax;
}
extern "C" void wrap_stdcall4(Game &game, void (*func)(Game &), void *arg0, int32_t arg1, int32_t arg2, int32_t arg3)
{
    game.push32(arg3);
    game.push32(arg2);
    game.push32(arg1);
    game.push32(gaddr(arg0));
    game.esp -= 4;
    func(game);
    game.esp += 4;
}

/* External variables (as pointers) */

#undef dword_4DDA70
#undef dword_5637CC
#undef dword_5637D8
#undef dword_4DB1B0
#undef dword_5637A0
#undef dword_557540
#undef mousePositionX
#undef mousePositionY
#undef inControlAssignMode
#undef inPauseMenu

#if NFS_GUEST64
/* _data/_bss live in the arena, which only exists after initArena(), so these
 * exported pointers cannot be link-time constants.  Entrypoint fills them in
 * before any game code (or wrapper) can use them. */
void *dword_4DDA70, *dword_5637CC, *dword_5637D8;
void *dword_4DB1B0, *dword_5637A0;
void *dword_557540;
void *mousePositionX, *mousePositionY;
void *inControlAssignMode;
void *inPauseMenu;

static void initGuestVariables()
{
    dword_4DDA70 = (void *)&_data.dword_4DDA70;
    dword_5637CC = (void *)&_bss.dword_5637CC;
    dword_5637D8 = (void *)&_bss.dword_5637D8;
    dword_4DB1B0 = (void *)&_data.dword_4DB1B0;
    dword_5637A0 = (void *)&_bss.dword_5637A0;
    dword_557540 = (void *)&_bss.dword_557540;
    mousePositionX = (void *)&_bss.mousePositionX;
    mousePositionY = (void *)&_bss.mousePositionY;
    inControlAssignMode = (void *)&_data.inControlAssignMode;
    inPauseMenu = (void *)&_bss.inPauseMenu;
}
#else
void *dword_4DDA70 = (void *)&_data.dword_4DDA70, *dword_5637CC = (void *)&_bss.dword_5637CC, *dword_5637D8 = (void *)&_bss.dword_5637D8;
void *dword_4DB1B0 = (void *)&_data.dword_4DB1B0, *dword_5637A0 = (void *)&_bss.dword_5637A0;

void *dword_557540 = (void *)&_bss.dword_557540;

void *mousePositionX = (void *)&_bss.mousePositionX;
void *mousePositionY = (void *)&_bss.mousePositionY;

void *inControlAssignMode = (void *)&_data.inControlAssignMode;

void *inPauseMenu = (void *)&_bss.inPauseMenu;
#endif

/* Sound engine critical section (dword_59C600).  It is initialized by the
 * game before audio starts and protects the sound state that the guest mixer
 * also touches.  Returning a host pointer works in both 32-bit and 64-bit
 * builds. */
extern "C" void *nfsSoundSection()
{
    uint32_t section = 0;
    memcpy(&section, resolve((uint32_t)dword_59C600), sizeof(section));
#if NFS_GUEST64
    return section != 0 ? Guest::ptrOf(section) : nullptr;
#else
    return (void *)(uintptr_t)section;
#endif
}
