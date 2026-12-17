// The updater's Linux half: the release .tar.gz's checks and in-process unpack (permission bits kept), and
// update.sh run on install folders made here (waits with an end, user files kept, the game started again).
// SPDX-License-Identifier: GPL-2.0-or-later
#include "updater.h"
#include <signal.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace host {
void log(const char*, ...) {}
void request_exit(int) {}
}

namespace {
namespace fs = std::filesystem;
int failures = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) ++failures;
}
std::string quote(const std::string& s) {
  std::string out = "'";
  for (char c : s) { if (c == '\'') out += "'\\''"; else out += c; }
  return out + "'";
}
int sh(const std::string& command) { return std::system(command.c_str()); }
void write(const fs::path& p, const std::string& text, bool program = false) {
  fs::create_directories(p.parent_path());
  { std::ofstream(p, std::ios::binary) << text; }
  fs::permissions(p, program ? fs::perms(0755) : fs::perms(0644), fs::perm_options::replace);
}
std::string read(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), {});
}
std::string sha256sum(const fs::path& p) {
  const std::string command = "sha256sum " + quote(p.string()) + " 2>/dev/null";
  FILE* pipe = popen(command.c_str(), "r");
  if (!pipe) return {};
  char digest[65] = {};
  const int read_count = std::fscanf(pipe, "%64s", digest);
  const int result = pclose(pipe);
  return read_count == 1 && result == 0 ? digest : std::string();
}
bool user_tree(const std::string& relative) {
  const std::string first = relative.substr(0, relative.find('/'));
  return first == "User" || first == "Replays" || first == "Mods" || first == "MusicPacks" || first == "Borders" ||
         first == "VideoBackgrounds" || first == "Versions";
}
// The same shape as tools/release_manifest.py. User trees are filtered out of the scan because release
// archives create them empty; `extra` can intentionally add one to check the updater's own protection.
bool write_manifest(const fs::path& root, const std::vector<std::string>& extra = {}) {
  std::vector<std::string> files;
  std::error_code ec;
  for (const auto& entry : fs::recursive_directory_iterator(root, ec)) {
    if (!entry.is_regular_file(ec) || entry.path().filename() == "release-manifest.json") continue;
    const std::string relative = fs::relative(entry.path(), root, ec).generic_string();
    if (!ec && !user_tree(relative)) files.push_back(relative);
  }
  files.insert(files.end(), extra.begin(), extra.end());
  std::sort(files.begin(), files.end());
  files.erase(std::unique(files.begin(), files.end()), files.end());
  std::string json = "{\"format\":1,\"files\":[";
  for (size_t i = 0; i < files.size(); ++i) {
    const std::string sha = sha256sum(root / files[i]);
    if (sha.size() != 64) return false;
    std::error_code size_error;
    const auto size = fs::file_size(root / files[i], size_error);
    if (size_error) return false;
    if (i) json += ',';
    json += "{\"path\":\"" + files[i] + "\",\"size\":" + std::to_string(size) + ",\"sha256\":\"" + sha + "\"}";
  }
  json += "]}\n";
  write(root / "release-manifest.json", json);
  return true;
}
bool runnable(const fs::path& p) { struct stat st{}; return stat(p.c_str(), &st) == 0 && (st.st_mode & S_IXUSR); }
pid_t spawn(const std::vector<std::string>& args) {
  std::vector<char*> argv;
  for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
  argv.push_back(nullptr);
  pid_t pid = 0;
  return posix_spawn(&pid, argv[0], nullptr, nullptr, argv.data(), environ) == 0 ? pid : -1;
}
bool alive(pid_t pid) { return kill(pid, 0) == 0; }
// The user's own files in an install: none of them is in a release, so an update leaves every one as it was.
const char* kUserFiles[] = {"User/GC/CardA/MemoryCardA.USA.raw", "User/Slippi/user.json", "port-settings.ini", "launcher.ini",
                            "Replays/Game_20261128T120000.slp", "Mods/Discs/Akaneia.iso", "Versions/1.0.0-legacy/melee_source"};
}  // namespace

int main() {
  using namespace host::updater;
  const fs::path root = fs::temp_directory_path() / ("mu-updater-linux-test-" + std::to_string(getpid()));
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root);

  // The checks a download passes: the release's SHA-256.
  const std::string abc = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
  check(download_matches("abc", abc), "a download that matches the listed digest passes");
  check(!download_matches("abd", abc), "a damaged download of the same size is refused");

  // A release folder as the Linux package has it: programs with their exec bit, Sys, lib, a long file name.
  const std::string release = "MeleeUnlocked-9.9.9";
  const fs::path src = root / "src", folder = src / release;
  const std::string long_name = std::string(140, 'n') + ".png";
  write(folder / "MeleeUnlocked", "#!/bin/sh\necho new launcher\n", true);
  write(folder / "melee_source", "#!/bin/sh\necho 9.9.9\n", true);
  write(folder / "tools" / "7zr", "#!/bin/sh\nexit 0\n", true);
  write(folder / "Sys" / "codehandler.bin", "new codehandler");
  write(folder / "Shaders" / std::string(110, 'd') / long_name, "picture");
  write(folder / "kept-old.txt", "kept");
  write(folder / "licenses" / "notice.txt", "the new notice");
  {
    fs::create_directories(folder / "lib");
    std::ofstream big(folder / "lib" / "libbig.so", std::ios::binary);
    for (int i = 0; i < 300000; ++i) big << (char)(i * 7 % 251);
  }
  check(write_manifest(folder), "the new release fixture has its file manifest");
  write(src / "Other" / "stray.txt", "x");
  write(src / "evil.txt", "x");
  const fs::path good = root / "good.tar.gz", pax = root / "pax.tar.gz", gnu = root / "gnu.tar.gz", stray = root / "stray.tar.gz",
                 evil = root / "evil.tar.gz", damaged = root / "damaged.tar.gz";
  const std::string in_src = "cd " + quote(src.string()) + " && tar ";
  check(sh(in_src + "-czf " + quote(good.string()) + " " + release) == 0 &&
        sh(in_src + "--format=pax -czf " + quote(pax.string()) + " " + release) == 0 &&
        sh(in_src + "--format=gnu -czf " + quote(gnu.string()) + " " + release) == 0 &&
        sh(in_src + "-czf " + quote(stray.string()) + " " + release + " Other") == 0 &&
        sh("cd " + quote((folder / "Sys").string()) + " && tar -P -czf " + quote(evil.string()) + " ../../evil.txt") == 0,
        "test archives made with tar");
  {
    std::string bytes = read(good);
    bytes[bytes.size() / 2] ^= 0x5a;
    std::ofstream(damaged, std::ios::binary) << bytes;
  }
  for (const fs::path& archive : {good, pax, gnu})
    check(archive_inside(archive.string(), release), "an archive holding only its release folder passes: " + archive.filename().string());
  check(!archive_inside(good.string(), "MeleeUnlocked-9.9.8"), "the wrong release folder is refused");
  check(!archive_inside(stray.string(), release), "an entry outside the release folder is refused");
  check(!archive_inside(evil.string(), "Sys") && !archive_inside(evil.string(), ".."), "an entry leaving its folder is refused");
  check(!archive_inside(damaged.string(), release), "a damaged archive is refused");
  check(!archive_inside((root / "missing.tar.gz").string(), release), "a missing archive is refused");

  // Unpacked in process: every byte, the programs still runnable, long names, nothing outside the folder.
  for (const fs::path& archive : {good, pax, gnu}) {
    const fs::path out = root / ("out-" + archive.stem().stem().string());
    const bool unpacked = unpack_download(archive.string(), out.string());
    const std::string big = read(out / release / "lib" / "libbig.so");
    bool same = big.size() == 300000;
    for (int i = 0; same && i < 300000; ++i) same = big[(size_t)i] == (char)(i * 7 % 251);
    check(unpacked && same && read(out / release / "Shaders" / std::string(110, 'd') / long_name) == "picture",
          "the release unpacks byte for byte without tar: " + archive.filename().string());
    check(runnable(out / release / "melee_source") && runnable(out / release / "MeleeUnlocked") && runnable(out / release / "tools" / "7zr") &&
          !runnable(out / release / "Sys" / "codehandler.bin"), "the programs keep their exec bit, data files stay data: " + archive.filename().string());
  }
  check(!unpack_download(evil.string(), (root / "out-evil" / "in").string()) && !fs::exists(root / "out-evil" / "evil.txt"),
        "an entry leaving the folder is not unpacked");
  check(!unpack_download(damaged.string(), (root / "out-damaged").string()), "a damaged archive does not unpack");
  check(obsolete_release_files((root / "no-such-install").string(), folder.string()).empty(),
        "an install without a previous release manifest is never pruned");
  {
    const fs::path old_seed = root / "old-seed", linked = root / "linked install", outside = root / "outside-lib";
    write(old_seed / "lib" / "libold.so", "an old library the new release does not have");
    check(write_manifest(old_seed), "the symlink fixture has its file manifest");
    fs::create_directories(linked);
    fs::copy_file(old_seed / "release-manifest.json", linked / "release-manifest.json", fs::copy_options::overwrite_existing);
    write(outside / "libold.so", "an old library the new release does not have");
    fs::create_symlink(outside, linked / "lib", ec);
    check(!ec && obsolete_release_files(linked.string(), folder.string()).empty(),
          "a symlinked folder never makes the updater prune outside the install");
  }

  // update.sh on an installed folder (a space and a quote in its path), as download_and_install leaves it: the
  // archive beside the game, unpacked into update_tmp with unpacked.txt. One install has only the archive (tar
  // fallback). A launcher that closes after 2 s is waited for; a game from the folder that hangs is ended after its
  // limit; a program from elsewhere is never ended.
  for (int pass = 0; pass < 2; ++pass) {
    const fs::path install = root / (pass ? "fallback install" : "it's my game");
    write(install / "MeleeUnlocked", "#!/bin/sh\necho old launcher\n", true);
    write(install / "melee_source", "#!/bin/sh\necho 1.0.42\n", true);
    write(install / "Sys" / "codehandler.bin", "old codehandler");
    write(install / "only-old.txt", "a file the new release does not have");
    write(install / "licenses" / "NOTICE.txt", "the old notice");
    write(install / "lib" / "libold.so", "an old library the new release does not have");
    write(install / "obsolete" / "inner" / "old.txt", "an old file in folders of its own");
    write(install / "changed-old.txt", "the file the old release shipped");
    write(install / "kept-old.txt", "kept");
    write(install / "User/Slippi/user.json", "player data: User/Slippi/user.json");
    check(write_manifest(install, {"User/Slippi/user.json"}), "the installed release fixture has its file manifest");
    for (const char* user : kUserFiles) write(install / user, std::string("player data: ") + user);
    write(install / "changed-old.txt", "edited by the player");
    fs::copy_file(good, install / "update.tar.gz", fs::copy_options::overwrite_existing);
    if (!pass) {
      check(unpack_download((install / "update.tar.gz").string(), (install / "update_tmp").string()), "launcher unpack into update_tmp");
      std::ofstream(install / "update_tmp" / "unpacked.txt") << "unpacked by the launcher\n";
    }
    const pid_t launcher = spawn({"/bin/sleep", "2"});
    fs::copy_file("/bin/sleep", install / "melee_hold", fs::copy_options::overwrite_existing);
    const pid_t hung = spawn({(install / "melee_hold").string(), "120"});
    const pid_t foreign = spawn({"/bin/sleep", "120"});
    const fs::path new_files = pass ? folder : install / "update_tmp" / release;
    const std::vector<std::string> prune = obsolete_release_files(install.string(), new_files.string());
    // licenses/NOTICE.txt is pruned on Linux because the tree is case-sensitive: the new release
    // ships notice.txt, a different file here. On Windows the two spellings are one file, the
    // membership check folds case, and the file stays — this test cannot exercise that side.
    check(prune.size() == 4 && std::find(prune.begin(), prune.end(), "only-old.txt") != prune.end() &&
          std::find(prune.begin(), prune.end(), "lib/libold.so") != prune.end() &&
          std::find(prune.begin(), prune.end(), "obsolete/inner/old.txt") != prune.end() &&
          std::find(prune.begin(), prune.end(), "licenses/NOTICE.txt") != prune.end(),
          "the update removes exactly the unchanged files the new release no longer ships");
    const std::string relaunch = "echo \"started $*\" > relaunched.txt";
    const std::string script = install_script_sh(install.string(), (unsigned long)launcher, {(unsigned long)hung, (unsigned long)foreign, 999999ul},
                                                 relaunch, false, prune);
    write(install / "update.sh", script);
    const auto started = std::chrono::steady_clock::now();
    // The launcher's own wait would be 30 s and a game's 60; the test shortens the game's.
    const pid_t runner = spawn({"/usr/bin/env", "MU_UPDATE_GAME_WAIT=3", "/bin/sh", (install / "update.sh").string()});
    int status = -1;
    // The launcher is left uncollected once it exits (a zombie, as when its parent still waits on its output):
    // it has closed all the same. The hung game is collected, as its parent would.
    for (int i = 0; i < 600; ++i) {
      waitpid(hung, nullptr, WNOHANG);
      if (waitpid(runner, &status, WNOHANG) == runner) break;
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    for (int i = 0; i < 50 && !fs::exists(install / "relaunched.txt"); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const std::string where = pass ? " (tar fallback)" : " (unpacked by the launcher)";
    const std::string log = read(install / "update.log");
    std::printf("  update.sh finished in %.1f s, exit %d\n", seconds, WIFEXITED(status) ? WEXITSTATUS(status) : -1);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "update.sh succeeds" + where);
    check(seconds >= 2.0, "update.sh waits for the launcher to close" + where);
    check(seconds < 25.0 && log.find("the launcher") == std::string::npos, "a launcher that exited but was not yet collected counts as closed" + where);
    waitpid(launcher, nullptr, 0);
    check(!alive(hung) && log.find("had not closed after 3 s, ending it") != std::string::npos, "a hung game from this folder is ended after its limit" + where);
    check(alive(foreign) && log.find("is not from this folder; going on") != std::string::npos, "a program from elsewhere is left running" + where);
    check(read(install / "melee_source") == "#!/bin/sh\necho 9.9.9\n" && read(install / "Sys" / "codehandler.bin") == "new codehandler" &&
          read(install / "Shaders" / std::string(110, 'd') / long_name) == "picture" &&
          read(install / "lib" / "libbig.so") == read(folder / "lib" / "libbig.so"), "the release's files are in place" + where);
    check(runnable(install / "melee_source") && runnable(install / "MeleeUnlocked") && runnable(install / "tools" / "7zr"),
          "the updated programs are runnable" + where);
    check(!fs::exists(install / "only-old.txt") && !fs::exists(install / "lib" / "libold.so") &&
          !fs::exists(install / "obsolete"),
          "unchanged files the new release no longer ships are removed, with their empty folders" + where);
    check(!fs::exists(install / "licenses" / "NOTICE.txt") && read(install / "licenses" / "notice.txt") == "the new notice",
          "a case-only rename leaves exactly the new spelling in place" + where);
    check(read(install / "changed-old.txt") == "edited by the player" && read(install / "kept-old.txt") == "kept",
          "a player-edited shipped file and a file shipped again are kept" + where);
    check(fs::exists(install / "release-manifest.json"), "the new release manifest is in place" + where);
    bool kept = true;
    for (const char* user : kUserFiles) kept = kept && read(install / user) == std::string("player data: ") + user;
    check(kept, "settings, saves, replays, mods and other versions are kept" + where);
    check(fs::exists(install / "relaunched.txt"), "update.sh starts the game again" + where);
    check(!fs::exists(install / "update.tar.gz") && !fs::exists(install / "update_tmp") && !fs::exists(install / "update.sh"),
          "no archive, unpack folder or script is left behind" + where);
    check(log.find("copying from") != std::string::npos && log.find("done") != std::string::npos, "update.log tells what happened" + where);
    kill(foreign, SIGKILL); waitpid(foreign, nullptr, 0);
    if (alive(hung)) { kill(hung, SIGKILL); waitpid(hung, nullptr, 0); }
  }
  // An archive that will not unpack: update.sh stops with the reason and changes nothing.
  {
    const fs::path install = root / "broken";
    write(install / "melee_source", "old");
    std::ofstream(install / "update.tar.gz") << "not an archive";
    write(install / "update.sh", install_script_sh(install.string(), 999998ul, {}, "echo started > relaunched.txt", false));
    const int code = sh("/bin/sh " + quote((install / "update.sh").string()) + " 2>/dev/null");
    check(code != 0 && read(install / "melee_source") == "old" && !fs::exists(install / "relaunched.txt") &&
          read(install / "update.log").find("Could not unpack the update.") != std::string::npos,
          "an archive that will not unpack changes nothing and does not restart");
  }
  fs::remove_all(root, ec);
  std::printf("%s\n", failures ? "Linux updater checks FAILED" : "Linux updater checks passed");
  return failures ? 1 : 0;
}
