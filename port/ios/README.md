# MU for iPhone

**Experimental iPhone beta.** MU 1.0.98 is based on the Mac game at acb2222b. Dash Dance was a reference for adapter limitations. Players supply their own disc in Files. Build 6 adds two-player private matches between iPhones. Production matchmaking and physical phones still need verification.

## Display controls in the local development build

Open **MOBILE** while playing. **Auto** places controls below the picture in portrait on a conventional iPhone and overlays them in landscape. On iPhone Duo, turn the hinge horizontal for the game above the fold and the controller below it. A partially open vertical hinge places the picture and controller side by side. **Stacked** forces the upper and lower layout. **Full screen** fits the largest complete 4:3 picture into the available area. **Hide touch controls** removes the virtual controller. The MOBILE button stays available to restore it. These settings persist across games.

These changes postdate the build 6 upload. Distribution is on hold pending successful live verification. Loopback results do not establish production account authorization or matchmaking.

## Player workflow after a signed release

1. Install the publisher’s release on the iPhone. Players will not need a Mac or developer membership.
2. Tap **Choose ISO** and select a full, unmodified North American NTSC 1.02 image. The app needs space for its private 1,459,978,240-byte copy. Keep the original until the import completes.
3. Open **Controllers** to assign ports and remap inputs. Use **Test controls** to verify both sticks and partial triggers. Touch starts on P1. Move the first hardware controller to P1 if preferred.
4. Tap **Play local**. Use Start to leave the intro or advance from the title. The **MOBILE** pause button resumes the game or returns to the launcher. Backgrounding pauses play.
5. Open **Slippi replays** to watch, share or delete a local versus recording. Leaving a live match early can create a partial recording. Playback currently accepts the local MU offline profile only.

6. Open **Slippi account** and use the Slippi website to obtain your own user.json, if available. Import it through Files. MU saves it in this phone’s Keychain. The service check tests connectivity only. The profile lookup uses the public user ID.
7. Open **YouGame lobby**, tap **Sign in to YouGame** and approve the device in your browser. Return to the app to complete the flow.
8. Open **Private match**, choose Slippi or YouGame and enter the other player’s code. Both phones need the same build and service. Both players tap **Find opponent**. In MU’s character select, use touch or port 1, choose a fighter with A and press Start. Player 1 selects the stage. Matches use four stocks and eight minutes. Both players see MOBILE. The menu leaves the game running. Backgrounding closes the match.
9. Private games use direct UDP. Networks that block incoming peer traffic or require a relay may fail. Searches exchange network addresses. Use a trusted opponent. Public matchmaking and desktop opponents are unsupported.

## Publisher setup

This development snapshot includes changes after TestFlight build 7. It is not a reproducible build of the private IPA. No game disc image or player data is included.

Build from a Git clone on an Apple silicon Mac with full Xcode, Python 3, CMake, Ninja and AArch64 Linux GCC/G++ 14 or newer. The development toolchain uses GCC 15.2 and CMake 4.5. Use the [cross compiler tap](https://github.com/messense/homebrew-macos-cross-toolchains) or point MU_AARCH64_TOOLCHAIN at a toolchain directory containing bin/. The first build downloads the pinned public Melee submodule, applies the checked-in patches, and compiles the game and the iOS host. Keep the submodule dedicated to this build. No sibling MU checkout, precompiled game objects, Apple account or disc image is needed for unsigned compilation.

~~~sh
brew tap messense/macos-cross-toolchains
brew install cmake ninja aarch64-unknown-linux-gnu
git clone --single-branch --branch codex/ios-port https://github.com/Hero88go/melee-unlocked.git mu-ios
cd mu-ios
port/ios/build.sh
~~~

For other targets run the following from the repository root. To use Xcode directly, run port/ios/Engine/prepare.sh first, then open [MeleeUnlocked.xcodeproj](MeleeUnlocked.xcodeproj). Re-run preparation after changing game sources. Signing and device installation require your own signing setup.

~~~sh
PLATFORM="iOS Simulator" port/ios/build.sh
CONFIGURATION=Release port/ios/build.sh
port/ios/archive.sh --unsigned
~~~

The archive script checks the arm64 executable, asset catalog, property lists and absence of player data. It writes a timestamped archive under build-ios.


## How the port works

[compile_game.py](Engine/compile_game.py) preserves the Mac source selection and GCC big-endian disc layout. [apple_object.py](Engine/apple_object.py) emits normal relocatable arm64 Mach-O objects for Xcode at build time. The game is statically linked. The iPhone never compiles or loads game code from an ISO. [static_game.cpp](Engine/static_game.cpp) maps console addresses to the app’s sections, a 40 MiB game memory allocation and locked cache. Native writes stay in data memory.

The shared MU host handles disc reads, saved memory cards, timing, GX commands and the AX mixer. [GameRenderer.mm](App/GameRenderer.mm) consumes the same captured GX vertices, textures and shader constants as the Mac renderer. The iPhone uses an embedded Metal shader, without desktop shader helper processes. Some effects including indirect textures, depth copies, exact TEV rounding and partial clears still need visual parity checks. The simulator and native command-line tests never play sound. Device builds route stereo PCM to an iOS audio queue.

[Recording.cpp](Engine/Recording.cpp) connects MU’s native recording callbacks to NativeReplayStream and SlippiGame. Game starts, events and post-frame state come from the running game. File sharing requires a player action.

[Rollback.cpp](Engine/Rollback.cpp) connects the native Slippi capture and load commands to the Mac MU seven-slot savestate engine. The build translates the Mac sound and reporting exclusions into section-relative offsets. The game thread accepts snapshots of its own memory and writable sections only. Engine shutdown and match start discard earlier snapshots. Online input prediction, network transport and reporting are separate from this local restore test.

## Verification

~~~sh
MU_TEST_FULL_IMPORT=1 port/ios/test.sh
port/ios/test-ui.sh <simulator-UDID>
port/ios/test-match.sh "/path/to/GALE01.iso"
port/ios/test-controllers.sh "$SIMULATOR_UDID"
port/ios/test-peers.sh "$SIMULATOR_UDID"
port/ios/test-yougame-pair.sh "$SIMULATOR_UDID"
port/ios/test-duel.sh "/path/to/GALE01.iso" "$SIMULATOR_UDID" slippi
port/ios/test-duel.sh "/path/to/GALE01.iso" "$SIMULATOR_UDID" yougame
# Requires a mounted test disc and a normal duel binary.
port/ios/test-private-ui.sh "$SIMULATOR_UDID" "/path/to/GALE01.iso"
TEST_RUNNER_MU_LIVE_TESTS=1 port/ios/test-ui.sh "$SIMULATOR_UDID"
MU_METAL_TEST=1 MU_EXPECT_VS=1 port/ios/test-engine.sh "/path/to/GALE01.iso" 1800 port/ios/Tests/versus.txt
~~~

The unit tests use generated bytes and mock sign-in responses. With a mounted test ISO, UI tests also exercise entering, pausing and leaving local play twice. The match check starts the engine twice in one process and compares recorded and replayed RNG and fighter action states. Two more runs exercise the seven-frame snapshot window, eviction, invalid commands, and replay of held inputs after a restore. The check compares random state and all six player records at each Slippi frame bookend. The Metal test draws selected frames offscreen and counts lit pixels. Test fixtures stay in the ignored build-ios directory or the simulator sandbox. No player disc, credentials or replay is shipped.

## Controls and presence

- Choose ISO accepts a full NTSC 1.02 image. MU checks the disc ID, revision, GameCube magic, NKit marker, size, file table and audio entries. It streams the copy into Application Support, excludes it from backups and replaces a previous copy only after validation. This is a structural check. It does not authenticate every file on the disc.
- The mounted image supplies byte reads, file lookup, file extents and disc ID callbacks in MuHostApi. MU’s disc_fst_paths.cpp indexes music. MU’s gx_texture.cpp decodes the mounted disc's optional opening banner for display through MetalKit.
- Controllers assigns one touch player and iOS-recognized controllers to any of four ports. Four hardware controllers can occupy all ports. Moving an assigned input swaps ports. Settings include swap sticks, dead zone, trigger click and individual button mappings. Each detected device name has a profile. Identical controllers are numbered in connection order.
- Test controls shows the mapped analog values read back through MU’s pad callback. The light shield button applies 35% trigger travel. Independent touch targets handle the two sticks and buttons. Edit layout changes position, size and opacity. Backgrounding releases pad state.
- YouGame uses the existing MU device authorization flow on the same phone. It polls while the player approves in the browser, keeps refresh credentials in the device Keychain and asks the service for the player list. Opening the signed-in lobby shares a timestamped MOBILE marker in the player-mains world. Closing it requests removal. The timestamp expires after two minutes if a connection is interrupted. Live service acceptance is unverified.
- Updated desktop launchers read this marker. The shared MU build message reserves bit 0x40 of its optional fifth capability byte for the mobile platform. The classic and redesigned HUDs read an independent MOBILE bit from player_badge. The low byte preserves the existing DEV and Wii styles. The display code does not change player identity, game state, controller input or packet length. These changes need updated desktop builds and an actual iOS match to verify end to end.

## Compatibility checks

| Device or feature | Evidence | Still required |
| --- | --- | --- |
| iPhone 16 Pro Max, iOS 27.3 | Simulator launched the ISO and rendered a scripted two-player match | Physical device, sustained performance, audio and thermal tests |
| Input Integrity Lossless | Setup guidance and live input diagnostics | First hardware check. Try USB-C, PC/XInput mode and controller port 1. Verify individual axes, partial triggers, click, disconnect and reconnect. |
| Mayflash | Same GameController path | Try PC mode, verify number of controllers exposed to iOS and power needs |
| Nintendo WUP-028 | No direct USB driver | Check whether iOS exposes any usable controller profile |
| Switch Pro, Joy-Con, DualShock 4, generic | Extended and micro gamepad profiles compile | Physical pairing, button names, simultaneous inputs and reconnects on each device |
| Four players | Four synthetic pad states and assignment tests | Four real controllers and a four-player game |
| Older iPhones | Deployment target only | Small screens, Lightning hardware, memory pressure and sustained play |
| YouGame | Offline device-grant, roster, rejection and expiry tests | Real account consent, service approval, lobby and cross-client tags |
| Slippi | Local .slp playback and seven-frame local rollback using the Mac savestate engine | Authenticated match sign-in, stock compatibility, online matches and peer rollback parity |

## Two-player simulator tests

Run the commands above sequentially on a booted Apple silicon simulator. The controller tests use programmable extended and micro GameController snapshots. The product names exercise profile selection. They do not emulate USB enumeration, Bluetooth pairing or adapter firmware.

The duel tests run two separate muted game processes with independent memory cards. Slippi uses two synthetic grants, local matchmaking responses and the Mac ENet client. YouGame uses the desktop HTTP fixture, distinct approved device profiles, refreshed tokens, reciprocal Direct tickets and WebSocket route exchange. The local room ends after signaling. The game peers use the received loopback addresses. Neither test contacts a live opponent, posts a result to a service or uses real credentials.

Normal runs use controller callbacks and the private game launch path. The stress variant uses scripted diagnostics. The default tests use fixed fighters and an eight-second timer. Set SIMCTL_CHILD_MU_NATIVE_MENU=1 and SIMCTL_CHILD_MU_MENU_SCRIPT="$PWD/port/ios/Tests/menus.txt" for both players to go through native character and stage selection with a scripted controller. The verifier compares shared finalized checksums and requires matching timeout results, frame counts and winner indices. The native animation fallback can reload fighter data from the ISO. Keep the logs under build-ios/timed for diagnosis before the next run.

Set `MU_DUEL_STRESS=1` before either duel command for an additional diagnostic run. The game requests five-frame rewinds every 30 frames when the inputs are confirmed. This variant retains older checkpoints across corrections so a diagnostic rewind can revisit already confirmed frames. Each successful comparison checks the RNG and both fighter states. The normal run uses the same consume-on-load behavior as the distribution build.

## Outstanding online work

Nine UI checks passed in the main run and the separate two-client app run passed both Direct tests on the iPhone 16 Pro Max simulator with iOS 27.3, a mounted test disc and live checks enabled. The test covered two game starts, pause, resume, exit, touch controls, account menus, the file pickers and a live TLS WebSocket handshake with Slippi. The simulator obtained and canceled a live YouGame device prompt and verified a synthetic Keychain grant with the native Slippi User. Actual consent needs a player. Tests used synthetic data for authorization completion, ranked singles, roster and MOBILE expiry.

The app test uses the native character and stage menus and the same match bridge as the release. Both simulator clients finished at frame 613. The separate Slippi and YouGame fixture runs each matched all 612 finalized checksums.

The peer test links the Mac NetplayClient and ENet. Four simulator clients each recognized their three MOBILE peers, exchanged 90 frames and started a rematch. DirectGame.h handles the app’s game start, inputs, snapshot operations and final results. The network fixtures replace pairing only. The app limits searches to phone-to-phone private games. Production account pairing, real internet conditions, synchronization over long sessions, recovery and desktop compatibility still require testing.

Open modes include Slippi Arena, Unranked, Teams and Party, YouGame Ranked, Unranked, Friends, Doubles, Ranked Doubles, Squad Strike, Tournaments and combined Unranked.
