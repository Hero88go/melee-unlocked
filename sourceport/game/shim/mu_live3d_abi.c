/* The host side of the live 3D fighter (mu_live3d.c), kept apart from the game headers as
 * mu_online_abi.c is.
 *
 * The disc is read straight into the module's own heap 0 block: the host's read is synchronous and
 * its completion is taken here, not queued as the drive interrupt (mu_dvd.c) is, so no event, DVD
 * queue entry or preload of the game's own changes because the door shows a fighter.
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "mu_host.h"
#include "mu_shim.h"

int mu_live3d_abi_file(const char* path, unsigned int* start, unsigned int* length)
{
    uint32_t s = 0, n = 0;
    int32_t entry;
    if (mu_host == NULL || path == NULL || mu_host->disc_entrynum == NULL || mu_host->disc_file == NULL) {
        return 0;
    }
    entry = mu_host->disc_entrynum(path);
    if (entry < 0 || !mu_host->disc_file(entry, &s, &n)) {
        return 0;
    }
    *start = s;
    *length = n;
    return 1;
}

typedef struct MuLive3dRead {
    int done;
    int32_t result;
} MuLive3dRead;

static void mu_live3d_read_done(int32_t result, void* user)
{
    MuLive3dRead* r = (MuLive3dRead*) user;
    r->result = result;
    r->done = 1;
}

int mu_live3d_abi_read(unsigned int start, unsigned int length, void* dst)
{
    MuLive3dRead r = { 0, -1 };
    if (mu_host == NULL || mu_host->disc_read == NULL || dst == NULL || length == 0) {
        return 0;
    }
    mu_host->disc_read(start, dst, length, mu_live3d_read_done, &r);
    /* The host completes reads on the calling thread (source_host.cpp h_disc_read). A host that did
     * not would still be writing into the block: refuse rather than wait on the game's queue. */
    return r.done && r.result == (int32_t) length;
}

/* Tests only (MELEE_TEST_LIVE3D_HEAPHASH): ARAM bytes [offset, offset + length) as the host backs them. */
void* mu_live3d_abi_aram(unsigned int offset, unsigned int length)
{
    unsigned char* base;
    if (mu_host == NULL || mu_host->aram_base == NULL || mu_host->aram_size == NULL) return NULL;
    base = (unsigned char*) mu_host->aram_base();
    if (base == NULL || offset > mu_host->aram_size() || length > mu_host->aram_size() - offset) return NULL;
    return base + offset;
}

/* Microseconds from the machine's performance counter, for the budget line only. */
#ifdef _WIN32
int __stdcall QueryPerformanceCounter(long long* count);
int __stdcall QueryPerformanceFrequency(long long* freq);

unsigned long long mu_live3d_abi_ticks_us(void)
{
    static long long freq;
    long long now = 0;
    if (freq == 0 && !QueryPerformanceFrequency(&freq)) return 0;
    if (freq <= 0 || !QueryPerformanceCounter(&now)) return 0;
    return (unsigned long long) (now / freq) * 1000000ull +
           (unsigned long long) (now % freq) * 1000000ull / (unsigned long long) freq;
}
#else
unsigned long long mu_live3d_abi_ticks_us(void)
{
    return 0;
}
#endif
