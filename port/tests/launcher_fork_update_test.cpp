// launcher_fork_update.h: which fork release a copy installed by the one-file exe is offered.
#include "launcher_fork_update.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace launcher::fork_update;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static std::string release(const std::string& tag, bool exe = true, bool digest = true, const char* extra = "") {
  const std::string name = "MeleeUnlocked-" + tag + "-win64.exe";
  std::string assets = R"({"name":"MeleeUnlocked-)" + tag + R"(-win64.zip","browser_download_url":"x","size":1})";
  if (exe)
    assets += R"(,{"name":")" + name + R"(","size":160000000,"browser_download_url":"https://github.com/Hero88go/melee-unlocked/releases/download/)" +
              tag + "/" + name + R"(")" + (digest ? R"(,"digest":"sha256:ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789")" : "") + "}";
  return R"({"tag_name":")" + tag + R"(","draft":false,"prerelease":false)" + extra + R"(,"assets":[)" + assets + "]}";
}

int main() {
  CHECK(plain_version("1.0.78") && plain_version("1.0.100") && plain_version("2.0.0.1"));
  CHECK(!plain_version("1.0") && !plain_version("1.0.75-linuxfork") && !plain_version("") && !plain_version("1..2") && !plain_version("v1.0.78"));
  CHECK(newer("1.0.79", "1.0.78") && newer("1.0.100", "1.0.99") && newer("1.1.0", "1.0.99") && !newer("1.0.78", "1.0.78") && !newer("1.0.77", "1.0.78"));

  const std::string list = "[" + release("1.0.80", false) + "," + release("1.0.79") + "," + release("1.0.78") + "," +
                           release("1.0.75-linuxfork.2") + "]";
  Offer o = pick(list, "1.0.78");
  CHECK(o.found() && o.release == "1.0.79" && o.name == "MeleeUnlocked-1.0.79-win64.exe" && o.size == 160000000);
  CHECK(o.sha256 == "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
  CHECK(!pick(list, "1.0.79").found());                      // 1.0.80 has no exe
  CHECK(pick(list, "1.0.79", true).release == "1.0.79");     // repair: the same release
  CHECK(pick("[" + release("1.0.78") + "," + release("1.0.81") + "]", "1.0.78").release == "1.0.81");   // any order
  CHECK(!pick("[" + release("1.0.79", true, false) + "]", "1.0.78").found());                         // no SHA-256
  CHECK(!pick("[" + release("1.0.79", true, true, R"(,"draft":true)") + "]", "1.0.78").found());
  CHECK(!pick("[" + release("1.0.79", true, true, R"(,"prerelease":true)") + "]", "1.0.78").found());
  CHECK(!pick("not json", "1.0.78").found() && !pick("{}", "1.0.78").found());
  // A download from anywhere but this repository's release is refused.
  std::string elsewhere = release("1.0.79");
  elsewhere.replace(elsewhere.find("Hero88go/melee-unlocked/releases/download/1.0.79"), 8, "Other123");
  CHECK(!pick("[" + elsewhere + "]", "1.0.78").found());

  const auto dir = std::filesystem::temp_directory_path() / "fork_update_test";
  std::filesystem::create_directories(dir);
  CHECK(installed_release(dir.string()).empty());
  { std::ofstream(dir / kStamp) << "1.0.78\r\n"; }
  CHECK(installed_release(dir.string()) == "1.0.78");
  { std::ofstream(dir / kStamp) << "garbage\r\n"; }
  CHECK(installed_release(dir.string()).empty());
  std::filesystem::remove_all(dir);

  if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
  std::printf("launcher_fork_update: all checks passed\n");
  return 0;
}
