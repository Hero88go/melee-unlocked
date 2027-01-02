# Stage Builder: how it works in the game

How the Stage Builder behaves in Melee Unlocked and where its code is. The module's own format and editor reference is
`sourceport/game/mexstages/stagebuilder/README.md`. The browser editor, the baker and the stages' sources are in
[GHCANX/melee-stagebuilder](https://github.com/GHCANX/melee-stagebuilder).

## Build

`bash tools/build_linux_release.sh` includes it. The base stage kit needs git and the .NET 10 SDK once
(`curl -sSL https://dot.net/v1/dotnet-install.sh | bash -s -- --channel 10.0`, or `apt install dotnet-sdk-10.0`).
The archive's `StageBuilder/` folder (the base stage overlays, data only) stays beside the game.

## Where the code is

| Part | Files |
|---|---|
| The Stage Builder module, registered as a `MuGrStage` by the `MU_MEX_STAGES` glob | `sourceport/game/mexstages/stagebuilder/` (GPL-3.0, copied from melee-stagebuilder's `native/stagebuilder/`) |
| Decomp hooks (`#ifdef MU_NATIVE`): Battlefield's and Final Destination's init call `sb_attach_runtime`; VS Mode gets a **Stage Builder** row (the seven rows are squeezed to fit, `sb_menu_vs_layout`); a Stage Builder session is a time match with no clock (one player can start it, nobody runs out), pause allowed; `mu_stage_data` lets a stage slot hold a Stage Builder stage, and the ground param lookups (item rates, music) use its host's rows (`sb_slot_param_stkind`) | `sourceport/patches/stagebuilder-native.patch`, applied by `tools/prepare_native_sources.py` after `meleevs-native.patch` |
| The importer reads a `.sbstage` into a heap buffer for the call instead of a 2 MB static one, so the game library stays inside its 24 MB window (`game-linux-layout.ld`) with upstream 1.0.77 | `sourceport/game/mexstages/stagebuilder/sb_editor.c` (`sb_editor_import_sbstage`) |
| The VS Mode row's label, description and session; stage slot detection | `sourceport/game/mexstages/stagebuilder_fork/` (`sb_menu.c`, `sb_menu_label_art.h` from `tools/bake_stagebuilder_label.py`, `sb_slots.c`) |
| A Stage Builder session skips stage select (`mu_test_vs_stage` returns the session's stage) | `sourceport/game/shim/mu_lab.c`, `sourceport/game/include/mu_native.h` |
| `--match` starts the match from the main menu by itself, with 99 stocks, no time limit, pause allowed and each fighter in its own port (release builds refuse `--boot-match`) | `sourceport/game/shim/mu_boot_match.c`, `mu_vi.c` |
| The editor's base stage: the release's overlay joined onto the player's own retail stage file by the game itself (no helper program), served from memory during sessions only | `sourceport/game/mexstages/stagebuilder_fork/sb_base.c`, `sb_base_merge.c`, `sourceport/game/shim/mu_dvd.c` (`sb_dvd_override`), `mu_lab.c` |
| The launcher's **Opponents' stages** switch: On or Off (`launcher.ini` `sbdownloads=1` or `0`; no line is its default, On once the Stages page is open). It is passed to the game as `MELEE_SB_DOWNLOADS` (online matches) and `MELEE_SB_REPLAYS` (the stage a replay carries), or `--sb-downloads` and `--sb-replays`; not set means not loaded, and the plain stage. Windows: beside the Beta lobby's on the Classic look, right under it on the sidebar look (`MeleeUnlockedLauncher.exe`). Linux: the Qt launcher's sidebar button right under **Try the Beta lobby** (a list under the Beta's in the ImGui fallback), also set for `--play`; shipped as `MeleeUnlocked` with its Qt libraries and plugins (`lib/`, `qt.conf`, `tools/stagebuilder_qt_runtime.py`) for installs whose launcher had no Qt | `port/app/launcher_custom_stages.h`, `launcher.cpp`, `launcher_replays.inl`, `launcher_skin.cpp`, `launcher_skin.h`, `main.cpp`, `port/runtime/host/send_logs.cpp`, `port/linux/launcher/core/launcher_core.cpp`, `launcher_core.h`, `port/linux/launcher/qt/Sidebar.cpp`, `SkinPaint.h`, `MainWindow.cpp`, `port/linux/launcher/imgui/launcher_imgui.cpp`, `port/tests/linux_launcher_core_test.cpp`, `tools/stagebuilder_qt_runtime.py` |
| Matchmade Doubles: the home owner's custom stage pick on the Doubles panel (D-Pad Left/Right while the home is idle), and the agreement before the splash that can replace the stage the room drew | `sourceport/game/include/mu_friends4_css.inc` (`mu_f4_panel`), `sourceport/game/shim/mu_slippi_menu.c` (`mu_slippi_splash_init`) |
| The full build ships the Stage Builder: decomp prepared and the kit built before the game (`build_linux_release.sh`), the kit built from the module's `UPSTREAM` commit (`build_stagebuilder_kit.py`, also used by CI's kit job), and the packages carry `StageBuilder/` and `Mods/StageBuilder/` (Linux: refuses a build without the editor, the stage transfer, the launcher switch or the kit; Windows: warns) | `tools/build_linux_release.sh`, `tools/build_stagebuilder_kit.py`, `tools/package_linux_release.py`, `tools/package_release.py` |
| CI that builds the game library for Linux and Windows (AVX2 and SSE2 each) and checks the editor is in it; the host programs are rebuilt only when their own sources change, the game library goes through ccache, and the stage-transfer fuzzing runs as its own job (upstream's `source-checks.yml` still runs its own checks) | `.github/workflows/stagebuilder.yml` |

## Playing and building

- **VS Mode > Stage Builder**: pick fighters, and the match starts straight away on the Stage Builder stage with
  the in-game editor open (no stage select, a time match with no clock; one player is enough). The stage is the host the editor saved
  (Battlefield, Final Destination, Dream Land, Yoshi's Story or Fountain of Dreams: change it with the stage menu's Host row,
  then restart the session), or a stage
  installed in another slot when `Mods/StageBuilder/session_stage.txt` names one (`mu_export.py --install --slot`).
  Battlefield if neither. The baked stage's shapes can be edited there.
  Leaving to the menus ends the session.
- **Custom stage** (VS stage select, a stage icon of its own left of the random icon, inside the stage grid so 4:3 shows it too): A opens a list of your exported and imported `.sbstage` files;
  D-Pad Up/Down picks, A plays it on its host with your VS rules (time, stocks, items), B closes. The editor is shut
  during the match and your own editor stage is left alone. The camera limits and blast zone are the stage's own.
  (`mexstages/stagebuilder_fork/sb_play.c`, hooks in `mnstagesel.c` via `stagebuilder-native.patch`).
- **Start points**: a custom stage's own `spawns` (4 to 6 points, in left and right pairs) place the fighters, up to
  six of them, before the game's own tables or the neutral start code (`sb_spawn_player`, called from `gmvs.c`). Two
  teams of up to three start on a side each. Its respawn and item points, blast lines and camera come from the file
  too. A stage file is played at the size it was drawn; before, it took on the host stage's scale, so what was drawn
  and what was active (barrels, portals) did not line up.
- **Custom stage online** (Slippi Direct, 1v1): the same tile on the online stage select. The match is played on the
  custom stage only if both players have the very same `.sbstage` (exports, imports or `Mods/StageBuilder/downloads`)
  and the same Stage Builder release; otherwise both play the plain host stage, and the tile's hint on the next stage
  select says why (`they lack it`, `you lack theirs`, `no answer`). When the match scene starts on a Stage Builder host (Battlefield, Final
  Destination, Dream Land, Yoshi's Story or Fountain of Dreams), the games compare a 64-bit SHA-256 of the file over quick chat, as Melee Maker exchanges builds (quick
  chat must be on); a match there with nobody's custom stage starts up to 1.5 s later
  (`mexstages/stagebuilder_fork/sb_online.c`, called from `maker/platform/hooks.c`).
- **Custom stage in YouGame Friends rooms of 3 to 6** (Team Battle included): the room's host has the same tile on
  its stage select (a Friends room is Slippi Direct for the game; guests only watch the host's stage select). Quick
  chat cannot tell several senders apart, so the games agree over their hosts' Stage Builder channel instead
  (`sb_on_group`; `sb_stage_wire.h` kinds `kPropose`..`kPlain`, game operations `kOpPeers`..`kOpReset`, state
  `Agreement`): the host's game proposes the stage's key to every other game, each one looks for the stage (and
  downloads it, unless Opponents' stages is Off), answers HAVE or MISSING, and the proposer decides PLAY only when every
  other game has it. Each game plays the custom stage only on that PLAY, so a single player without the stage, or
  a game whose host lacks the channel (a stock host, or a Stage Builder release older than v0.7.14), means the plain
  host stage for everyone. The tile's hint then says `someone lacks it`. A match with nobody's custom stage on
  a Stage Builder host starts up to 1.5 s later. A two-player room uses the quick chat check above.
- **Custom stage in matchmade YouGame Doubles**: the queue has no stage select (Rooms draws the stage), so the home's
  owner picks a stage on the Doubles panel's grey row with D-Pad Left/Right while the home is idle (`D-Pad: custom
  stage`, then `Stage: <name>`). When the match is set up, `mu_slippi_splash_init` calls `sb_online_splash` before
  the splash preloads the stage: the host's `kOpPeers` reply says it is a Doubles match (4th byte 2), and the same
  agreement as above runs among all four games. The owner whose game has the lowest port proposes, if both homes
  picked one; each answerer checks it can join the stage onto its own disc stage before saying HAVE. On PLAY every
  game swaps the drawn stage for the custom stage's host; otherwise the drawn stage
  stays and the panel row shows why (`someone lacks it`, `no answer`). A Doubles match with nobody's pick reaches
  its splash up to 1.5 s later; the replay and the match report still name the drawn stage.
- **Replays of custom stage matches**: a match played on a custom stage (the Custom stage tile offline, or an agreed
  online match) records which stage it was in its replay: its 64-bit key (as online play agrees on it), its host and
  its name, in the Game Info block's callback slots, which this game always records as zero and Slippi Dolphin zeroes
  on playback. The launcher's replay card shows `<name> (Battlefield)`, and Watch and Export video play the replay on
  that stage: from a copy with the same key in `Mods/StageBuilder` (exports, imports or downloads), else from the
  recording itself (next point). A replay recorded before stages used their own points (stamp version 1) is played the
  old way; the reworked behaviours can still make it drift. With neither, the replay plays on the plain host stage and `melee_port.log` names the
  missing stage. Stage Builder sessions
  (the editor) are not stamped, and replays recorded before this change name no stage.
- **The stage travels in the recording** (`port/runtime/hle/sb_replay_stage.h`): right after Game Start and the code
  list, the stage's `stage.json` goes out in 1 KB events, command `0x70`, declared in the recording's command table.
  Slippi's readers step over events they do not know, so the file still opens in them. The live copies carry the same
  events: the spectator server (Slippi Launcher broadcasts, then **Watch live**) and the Friends and Arena feeds. A
  viewer therefore needs a build with this and **Opponents' stages** on, but not the stage file. With
  another choice the stage in the recording is left alone, and only the viewer's own copy is used. The game writes the
  stage to `Mods/StageBuilder/replays/` (at most 24, in no stage list) and plays it only if it parses. A viewer
  on another Stage Builder version plays it too, and `melee_port.log` says the match may not play back exactly.
  Recordings without a custom stage are unchanged, byte for byte.
- **Stage download online**: when both games' hosts carry the Stage Builder transfer (`NP_MSG_MU_SB_STAGE` 0xEF, caps5
  bit 0x80, game command 0xCD; `port/runtime/hle/sb_stage_wire.h`), a player who lacks the opponent's stage gets its
  `stage.json` (at most 32000 bytes, nothing else) from the opponent's host during the check. The game keeps it only if
  it hashes to the key both agreed on and parses as a stage, then writes `Mods/StageBuilder/downloads/<key>.sbstage`
  (a name it makes itself; the oldest of 24 goes to make room). Downloads show in the Custom stage list. A stock
  Melee Unlocked host answers "unknown command" to 0xCD and the game plays as above (both need the file already).
  Downloads happen unless **Opponents' stages** is off in the launcher (the tile then says "downloads
  off"). A host sends its stage to each peer once per offer, drops a peer's stage messages past 4 a second, and stops
  offering once the pre-match check ends, so an opponent cannot make it upload the stage over and over.
- **Any stage slot**: a Stage Builder stage baked into another stage's file (`mu_export.py --slot GrXx`, or
  *Stage slot* in the browser editor) is played in that stage's slot. The baker pads the file to the slot's count of
  map parts, which Melee Unlocked requires of a replacement stage file. Offline only: online play keeps the retail
  stages.
- **No commands, no baking.** When the stage select opens, the game makes the editor's base stages (Battlefield and
  Final Destination from your own disc with the editor's live pool) in memory, by joining the release's
  `StageBuilder/base_<host>.overlay.dat` onto them (a few milliseconds; no program runs). They are served from
  memory during Stage Builder sessions and agreed online custom stage matches only: normal and online matches keep the retail stage, and nothing goes into `Mods/Files`. If it cannot be made,
  `Mods/StageBuilder/base/status.txt` says why.
- **Stage menu**: press **Y** in the editor with nothing selected (it was Z + D-Pad Up, which Melee Unlocked's lobby chat
  also uses).
- **Export** in the stage menu writes `Mods/StageBuilder/exports/<name>.sbstage`, the shareable format. Set the name on
  the stage page's **Name** row: a named stage exports as `<name>.sbstage` (exporting again overwrites it); an unnamed
  one gets a dated file name.
- **Load stage** (the stage menu's third page) lists the `.sbstage` files in `Mods/StageBuilder/imports/` and your
  exports, and loads the one you pick into the editor. Offline only.

## Updating the module

1. Copy melee-stagebuilder's `native/stagebuilder/` to `sourceport/game/mexstages/stagebuilder/` and write that commit
   to `UPSTREAM` there. The kit is rebuilt from it.
2. A stage added to `stages/` also needs its entry in `stages-catalog.json`: `python3 tools/check_stages_catalog.py`
   checks sizes and SHA-256s.

If `stagebuilder-native.patch` no longer applies after a decomp update, regenerate it: in `sourceport/extern/melee`,
apply upstream's patches and commit that as a base, apply the old Stage Builder patch with `git apply -3` (or redo its
edits by hand), then save `git -C sourceport/extern/melee diff` against the base as the new patch.

On every upstream version, check that upstream has not taken host command 0xCD, the stage transfer's
(`port/runtime/hle/sb_stage_wire.h`).
