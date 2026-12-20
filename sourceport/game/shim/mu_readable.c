/* Whether the game may read a byte at an address (1.0.85 crash: menu text ran its cursor to 0x0BFFFF4A, an address
 * nothing maps). The answer for a region is kept, so text that stays in one block asks the system once.
 * The game builds against its own C headers, so the two system calls are declared here, not included. */
/* mu_uptr comes from mu_native.h, included into every game file by the build. */

#if defined(MU_IOS)
// Darwin mincore can succeed for an unbacked page. Menu streams are
// resident in the statically linked game data or console storage.
extern int mu_ios_text_address(const void*);
int mu_readable_ptr(const void* p) { return mu_ios_text_address(p); }
#elif defined(_WIN32)
typedef struct {
    void* BaseAddress;
    void* AllocationBase;
    unsigned long AllocationProtect;
    unsigned short PartitionId;
    mu_uptr RegionSize;
    unsigned long State;
    unsigned long Protect;
    unsigned long Type;
} MuMemoryInfo;   /* MEMORY_BASIC_INFORMATION on x64 */
__declspec(dllimport) mu_uptr __stdcall VirtualQuery(const void* address, MuMemoryInfo* info, mu_uptr size);

int mu_readable_ptr(const void* p)
{
    static mu_uptr lo, hi;
    const mu_uptr a = (mu_uptr) p;
    if (a >= lo && a < hi) {
        return 1;
    }
    MuMemoryInfo m;
    if (VirtualQuery(p, &m, sizeof m) != sizeof m || m.State != 0x1000 /* MEM_COMMIT */ || m.Protect == 0 ||
        (m.Protect & (0x01 /* PAGE_NOACCESS */ | 0x100 /* PAGE_GUARD */)) != 0) {
        return 0;
    }
    lo = (mu_uptr) m.BaseAddress;
    hi = lo + m.RegionSize;
    return 1;
}
#else
extern int mincore(void* address, unsigned long length, unsigned char* vec);
extern int getpagesize(void);

int mu_readable_ptr(const void* p)
{
    static mu_uptr lo, hi;
    const mu_uptr a = (mu_uptr) p;
    if (a >= lo && a < hi) {
        return 1;
    }
    const mu_uptr page = (mu_uptr) getpagesize();
    const mu_uptr base = a & ~(page - 1);
    unsigned char in_core;
    /* mincore fails on an unmapped page (it does not say whether the page can be read, but text never points at
     * a mapped page it cannot read) */
    if (mincore((void*) base, (unsigned long) page, &in_core) != 0) {
        return 0;
    }
    lo = base;
    hi = base + page;
    return 1;
}
#endif
