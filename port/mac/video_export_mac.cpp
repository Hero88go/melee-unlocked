// Run the Mac's native FFmpeg executable for replay export. The Rosetta
// host cannot link Apple Silicon Homebrew libraries directly.
// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_export.h"
#include <unistd.h>
#include <cstdio>
#include <filesystem>
#include <vector>

namespace video_export {
int run_cli(const char* dir, const char* out) {
  namespace fs = std::filesystem;
  const auto input = fs::absolute(dir);
  std::vector<std::string> args{"ffmpeg", "-nostdin", "-n", "-loglevel", "error",
                                "-i", (input / "framedump0.avi").string()};
  const auto audio = input / "dspdump.wav";
  if (fs::is_regular_file(audio)) args.insert(args.end(), {"-i",audio.string(),"-c:a","aac"});
  args.insert(args.end(), {"-c:v","libx264","-pix_fmt","yuv420p","-movflags","+faststart",
                           "-f","mp4",fs::absolute(out).string()});
  std::vector<char*> argv;
  for (auto& arg : args) argv.push_back(arg.data());
  argv.push_back(nullptr);
  for (const auto* tool : {"/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"})
    ::execv(tool,argv.data());
  std::fprintf(stderr,"Video export requires FFmpeg in /opt/homebrew/bin or /usr/local/bin.\n");
  return 3;
}
}
