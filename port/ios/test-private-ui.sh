#!/bin/bash
# Requires a mounted disc in the simulator and test-duel.sh's normal peer.
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
device=${1:?iPhone simulator ID}
disc=${2:?Path to the test disc}
out=$(mktemp -d "$PWD/build-ios/ui-peer.XXXXXXXX")
mkdir -p "$out/Card A"
echo "$out"
test -x "$PWD/build-ios/timed/duel"
script="$PWD/port/ios/Tests/menus.txt"
TEST_RUNNER_MU_MENU_SCRIPT="$script" TEST_RUNNER_MU_TEST_PRIVATE=loopback xcodebuild -project port/ios/MeleeUnlocked.xcodeproj -scheme MeleeUnlocked \
  -destination "platform=iOS Simulator,id=$device" -derivedDataPath "$PWD/build-ios/DerivedData" \
  -parallel-testing-enabled NO -only-testing:MUUITests/LocalGameTests/testDirectSetup \
  -only-testing:MUUITests/LocalGameTests/testPrivateGame test >"$out/ui.log" 2>&1 &
ui=$!
for n in {1..1800}; do
    if grep -q 'MU_PRIVATE_START' "$out/ui.log"; then
        SIMCTL_CHILD_MU_MENU_SCRIPT="$script" SIMCTL_CHILD_MU_NATIVE_MENU=1 xcrun simctl spawn "$device" "$PWD/build-ios/timed/duel" "$disc" "$out/Card A" 1 48232 48231 "$out/finish-" >"$out/peer.log" 2>&1 &
        peer=$!
        break
    fi
    if ! kill -0 "$ui" 2>/dev/null; then break; fi
    sleep 0.1
done
status=0
wait "$ui" || status=1
if [[ -n "${peer:-}" ]]; then
    touch "$out/finish-0"
    wait "$peer" || status=1
    grep '^RESULT ' "$out/peer.log" || status=1
else status=1; fi
grep -E 'error:|Test Case .* (passed|failed|skipped)|MU_PRIVATE_FINISH|TEST SUCCEEDED' "$out/ui.log" |tail -12 |cut -c1-180
exit "$status"
