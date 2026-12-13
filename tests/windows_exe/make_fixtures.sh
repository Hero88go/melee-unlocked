#!/usr/bin/env bash
# Stand-in one-file exes for tests/windows_exe/check.ps1, built with tools/package_windows_exe.sh from a tiny release
# folder whose launcher only logs that it ran:
#   <out>/MeleeUnlocked-1.0.78-win64.exe, <out>/MeleeUnlocked-1.0.79-win64.exe   (game 1.0.76)
#   <out>/launcher-1.0.77.exe                                                    (a launcher the updater put in)
set -euo pipefail
out=$(realpath -m "$1"); here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$out" "$work/MeleeUnlocked-1.0.76/Replays" "$work/MeleeUnlocked-1.0.76/lang"
makensis -V1 "-DOUT=$work/MeleeUnlocked-1.0.76/MeleeUnlockedLauncher.exe" -DV=1.0.76 "$here/fake_launcher.nsi"
makensis -V1 "-DOUT=$out/launcher-1.0.77.exe" -DV=1.0.77 "$here/fake_launcher.nsi"
echo shipped > "$work/MeleeUnlocked-1.0.76/program-file.txt"
echo shipped > "$work/MeleeUnlocked-1.0.76/lang/de.txt"
(cd "$work" && zip -q -r fake.zip MeleeUnlocked-1.0.76)
for r in 1.0.78 1.0.79; do "$root/tools/package_windows_exe.sh" "$work/fake.zip" "$r" "$out"; done
