# Mac 1.1.0 release decision

[PR #176](https://github.com/Hero88go/melee-unlocked/pull/176) carries the Windows handoff and one native Swift launcher. The Mac bundle excludes the former Qt launcher and alternate layouts. See the PR for the latest build results and [release instructions](RELEASE.md) for the hosted job. The evidence below the historical heading covers an older version.

**Hold public distribution.** No usable Developer ID Application identity was available for this review. Direct download still requires Developer ID signing, notarization, stapling and fresh-machine verification. Configure the protected build inputs and signing environment before dispatching from Windows. A local review archive cannot be used in place of the release download.

- Offline launch needs only a valid NTSC 1.02 disc image. Browser approval needs a YouGame account. Local fixtures exercise missing-app, approval and session restoration paths. Real users, live approval, installed-app integration, private online play and a physical Intel Mac remain unverified.
- The first unlocked 4× run with work sharing matched 7,200 frames. Two in-match display intervals exceeded 33 ms, down from 19 in the preceding isolated run. The maximum fell from 63.835 ms to 37.341 ms. These are individual hidden-window measurements, and smooth presentation remains open.
- The earlier 1.0.98 and 1.1 local candidates passed a manual ZIP replacement rehearsal on both CPU targets. Signed automatic updates still need an end-to-end test.

# Historical results for 1.0.98

**Hold public release.** Two real YouGame accounts have not been created or tested. This Mac has zero valid Developer ID Application identities. The local ZIP is ad hoc signed. Signing, notarization and an accepted update still require the owner’s Apple setup. No release, push, relay deployment or public matchmaking took place.

## Results on this Mac

- **Build and regression tests.** Both game slices and all three executables built. Both full unit reruns passed 286 of 286 with zero skips. The 15 failing tests and two rank panel build errors were fixed in the fixtures, including the current seat and squad rules and a real-disc input for the isolated test.
- **Packaged app.** The extracted ZIP passed deep signature and integrity checks. Apple silicon and Intel under Rosetta each matched the 7,200-frame reference with no differences across 76 fields per frame. Address repair disabled passed on arm64. Both architectures created save data.
- **Launcher.** Fixed dropped sign-out on immediate quit, disconnection after one second of inactivity, acceptance of a truncated disc and permission changes after a failed settings write. Delayed join, idle chat and exit now pass with either slice hosting. A local bridge and compatibility tests passed on both. The Swift settings model passed 102 rows covering 94 keys.
- **Private network.** MapleMac and CedarMac are synthetic profiles on a local server. They exercised 4,096 distinct room configurations over HTTP and WebSockets in 128 rooms with 8,192 native setup checks. The separate in-process generator passed 1,048,576 distinct sequences, including a subset of 8,192 with sanitizers. These tests sent no load to public services.
- **Game networking.** Three private games from the ZIP agreed on inputs and player states across 19,572 shared frames, with 15,549 distinct paired controller inputs after deduplication. The earlier shield stress run reported 2,400 and 2,480 matching checksums with no mismatches. The tests used local sockets on one machine. No production account or public match was involved.
- **Replay and export.** The exact earlier 4x seed replay finished at match frame 7,201 and exited normally after 7,442 retraces. The original system quit remains unexplained. The export produced 477 decoded video frames and 254,880 stereo audio samples. The absent-encoder path returned the expected exit 3 without creating an MP4.
- **Updates and crash reporting.** Automatic installation is opt-in. The launcher asks when it is off. Both slices retained the choice after reloading settings. An ad hoc update was rejected. Crash bundles include filtered error output and local relay checks passed with one skip. Changes to the relay still need owner deployment.

## Frame pacing

Mac rendering defaults to unlocked output. Simulation stays at 60 Hz. The renderer submits queued work earlier, combines compatible uploads and allows more shader preparation before gameplay. Recorded paced air dodges began at match frames 426, 626, 826 and 1,026. Each window includes the next 60 frames.

| Paced test | Presentations in dodge windows | Longest gap in windows | Gaps over 33 ms in match |
|---|---:|---:|---:|
| 3x before, unlocked | 487 | 17.510 ms | 0 |
| 3x rebuilt | 1,088 | 10.302 ms | 0 |
| 4x rebuilt | 1,013 | 8.662 ms | 0 |

The original air dodge hitch did not reproduce in the paced baseline. The observed improvement does not establish a permanent fix. Fast scripted runs show the following simulation times over 8,999 samples per run.

| Fast run | Samples over 33 ms | Slowest sample |
|---|---:|---:|
| 1.0.70, 2x | 1 | 41.540 ms |
| 1.0.98, 2x | 0 | 26.538 ms |
| 1.0.98, 3x | 4 | 66.556 ms |
| 1.0.98, 4x | 18 | 93.143 ms |

The 3x and 4x runs previously recorded 31 and 38 slow samples. All four new 3x stalls and 17 of the 18 at 4x were before the match, mostly waiting on the render queue. The 4x in-match spike was 39.584 ms at frame 120 with 38.853 ms in graphics decoding. Host load varied and the tests used hidden windows.

## Release blockers and open checks

1. Live account creation requires owner-controlled sign-in and verification. Live friends, party handoff to gameplay, return, reconnect, rematches and Mac against Windows are still untested.
2. Apple certificate access, the local signing identity, notarization and clean-user installation remain open. A signed update, restart, rollback and uninstall need release testing. Older side-by-side version installation remains unavailable.
3. Qt rendered six pages at three scales per slice offscreen. Both native styles produced seven captures per slice. Hidden native controls can draw incompletely. The offscreen Qt backend excludes native embedded chat. Interactive controls, translated layouts, hardware, sleep and wake, extended play, physical Intel and the Windows replay drift comparison remain open.

## Local artifacts

Work is on `port/mac-launch`. Merge commits `09f30ef9` and `29fe2930` include the launcher work and main at `e1adc391`. Application source ends at `a0ebccdc` and the test additions at `c24b9bd5`. The incremental bundle requires the shared history through `c2c3ab14` and `e1adc391`.

Local archive SHA-256 is `fb988c6b0d26d1621290d39cabf9f62055e3fd17fc0cdaf58eb3eb25092b250d`. See [the test register](LAUNCH_TESTS.md) for the evidence paths. With `MELEE_MAC_DEPS` and `MELEE_CHECK_DISC` set to the local inputs, use `bash port/mac/tests/rooms/run.sh`, `python3 -B port/mac/launch_peers.py` and `python3 -B port/mac/launch_airdodge.py --scale 4`. Select the CPU slice with `MELEE_MAC_ARCH` for the air dodge and `launch_offscreen.py` checks. Peer runs use both slices.
