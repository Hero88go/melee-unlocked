// "Save new replays in monthly folders" (launcher.ini replaymonths=1): <replay folder>/2026-12, the name Slippi's own
// monthly folders have. The month is the game's start, as in the file's name, so a session that runs past
// midnight on the last day goes on in the new folder.
#pragma once
#include <ctime>
#include <string>

namespace host {
inline std::string replay_month_dir(const std::string& dir, bool months, const std::tm& start) {
  char month[16];
  if (!months || dir.empty() || !std::strftime(month, sizeof month, "%Y-%m", &start)) return dir;
  const char last = dir.back();
  return dir + (last == '/' || last == '\\' ? "" : "/") + month;
}
}  // namespace host
