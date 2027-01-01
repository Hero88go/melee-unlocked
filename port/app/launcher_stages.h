// The Stages page's data: people's custom stages on YouGame (a Server Lite world of their own listing), what this
// player has downloaded, and an upload with its picture taken in the game. No window code: each launcher draws view().
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace launcher::stages {
// The page is offered once its YouGame listing is public: start() asks YouGame in the background and keeps the answer for
// the next start. Until then no launcher shows it, "Enable Custom Stages" stays off unless the player turns it on, and
// nothing else is asked of a listing that is not there. The page's own test runs (MELEE_LAUNCHER_TEST with
// MELEE_LAUNCHER_TEST_STAGES) always have it.
bool offered();
enum class Tab { Popular, New, Top, Mine, Reported };
struct Card { std::string id, host; std::wstring name, by; double stars = 0; int votes = 0, gets = 0, reports = 0; bool pic = false; };
struct Detail { Card card; std::wstring about; bool mine = false, can_remove = false, got = false; int my_rating = 0; };
struct Local { std::filesystem::path file; std::wstring name, problem; std::string host, json; bool unnamed = false; };   // a stage of the player's own: exported, or the builder's own save (unnamed: no name given yet)
struct Upload {
  enum class Step { None, Picture, Ready, Sending, Done, Failed } step = Step::None;
  int percent = 0;
  bool checked = false;        // the game loaded it and played it
  bool blocked = false;        // it did not: not to be uploaded
  std::string jpeg;            // its picture, "" none
  std::wstring note;           // why there is no picture, or why the upload was refused
};
struct View {
  Tab tab = Tab::Popular; std::wstring query;
  bool loading = false, moderator = false, signed_in = false;
  // A sign-in by code is for the Melee Unlocked listing only (YouGame, 12-22): Stages is a listing of its own, so the
  // first upload or rating opens YouGame once for a press on Approve. Looking and downloading never need it.
  bool needs_approval = false, approving = false;
  int total = 0; std::vector<Card> cards; std::wstring problem;
  bool open = false, open_loading = false; Detail detail; std::wstring open_problem;
  Upload upload;
};
struct Hooks {
  std::function<std::filesystem::path()> game_dir;   // the game's working folder (Mods is in it)
  std::function<void()> changed;                      // from any thread: draw again
  std::function<void(const std::wstring&)> say;       // from any thread: a short line for the player (English)
  std::function<void(const std::string&)> log;       // from any thread: a line for launcher.log
  // Runs the game hidden with these arguments and variables and waits: its exit code, -1 when it could not run.
  std::function<int(const std::vector<std::string>&, const std::map<std::string, std::string>&, int seconds)> run_game;
  std::function<std::string(const std::filesystem::path& ppm, size_t max_bytes)> to_jpeg;   // 16:9, small; "" on failure
  std::function<void(const std::string& url)> open_url;
  std::function<std::string()> load_secret; std::function<void(const std::string&)> save_secret;   // the approval, kept for this user only
  std::function<void()> opened;                       // from any thread: the page is offered from now on (not called in start())
};
void start(Hooks hooks);
View view();
void show(Tab tab, const std::wstring& query);        // loads the first page
void more();                                          // the next page, when there is one
void open(const std::string& id);
void close();
void get(const std::string& id);                      // downloads it into the game's library
void uninstall(const std::string& id);
void rate(const std::string& id, int stars);
void report(const std::string& id);
void take_down(const std::string& id);                // the maker's or a moderator's: gone for everyone
std::string picture(const std::string& id);           // its JPEG; "" until loaded (asked for once)
bool installed(const std::string& id);
int progress(const std::string& id);                  // 0..100 while downloading, else -1
std::vector<Local> exported();                        // newest first
void prepare(const Local& stage);                     // takes the picture and checks that the game plays it
void send(const Local& stage, const std::wstring& name, const std::wstring& about);
void upload_close();
void approve();                                       // opens YouGame for the one Approve; does nothing while one is waited for
// Dream Land, Yoshi's Story and Fountain of Dreams stages need a small file each that the game does not carry:
// fetched once, in the background. want_all: all three, for a player whose opponents may send them any stage.
void fetch_bases(bool want_all);
const wchar_t* host_name(const std::string& host);

// Exposed for the unit test.
std::string sbstage(const std::string& stage_json, const std::string& name, const std::string& host);
bool read_sbstage(const std::string& bytes, std::string* stage_json);
std::string slug(const std::wstring& name);
}  // namespace launcher::stages
