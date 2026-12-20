// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef MU_IOS_MOBILE_HOST_H
#define MU_IOS_MOBILE_HOST_H
#include "../../runtime/abi/mu_host.h"
#ifdef __cplusplus
extern "C" {
#endif

enum { MUDiscOK, MUDiscIO, MUDiscRegion, MUDiscRevision, MUDiscNKit, MUDiscSize, MUDiscTable };
typedef struct { int error; uint32_t files, tracks; } MUDiscInfo;
MUDiscInfo mu_ios_disc(const char *path, int mount);
void mu_ios_unmount(void);
int mu_ios_banner(uint8_t *rgba, uint32_t capacity);
int mu_ios_recent(int64_t timestamp, int64_t now);

// Inputs are indexed by host::BindAction, before conversion to console button bits.
MuPadStatus mu_ios_pad(uint32_t actions, float x, float y, float cx, float cy,
                       float left, float right, float deadzone);
void mu_ios_publish(const MuPadStatus pads[4]);
MuPadStatus mu_ios_read_port(int32_t port);
void mu_ios_attach_io(MuHostApi *api);

// One session owns the native game, GPU and audio queue until run returns.
int mu_ios_slippi_reachable(void);
int mu_ios_slippi_grant_matches(const char *uid, const char *code);
// 1 compatible, 0 unknown, -1 requires a newer client.
int32_t mu_ios_slippi_version(const char *latest);
int mu_ios_begin(void);
int mu_ios_connected(void);
void mu_ios_pause(int paused);
void mu_ios_end(void);
const char *mu_ios_routes(uint16_t port);
const char *mu_ios_run(const char *iso, const char *card, const char *playback, void *layer, const char *direct, int32_t *result);
#ifdef __cplusplus
}
#endif
#endif
