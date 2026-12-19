// macOS halves of the launcher core (see mac_platform.h). SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>
#include "mac_platform.h"
#include <libproc.h>
#include <vector>

bool mac_trash(const std::filesystem::path& file, std::string* why) {
  @autoreleasepool {
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.c_str()]];
    NSError* error = nil;
    if ([NSFileManager.defaultManager trashItemAtURL:url resultingItemURL:nil error:&error]) return true;
    if (why) *why = error.localizedDescription.UTF8String ?: "it could not be moved to the Trash";
    return false;
  }
}

bool mac_game_running() {
  const std::string exe = mac_platform::game_exe();
  std::error_code ec;
  const auto want = std::filesystem::weakly_canonical(exe, ec);
  int n = proc_listallpids(nullptr, 0);
  if (n <= 0) return false;
  std::vector<pid_t> pids(size_t(n) + 32);
  n = proc_listallpids(pids.data(), int(pids.size() * sizeof(pid_t)));
  char path[PROC_PIDPATHINFO_MAXSIZE];
  for (int i = 0; i < n; ++i) {
    if (pids[i] <= 0 || proc_pidpath(pids[i], path, sizeof path) <= 0) continue;
    if (want == std::filesystem::path(path)) return true;
  }
  return false;
}
