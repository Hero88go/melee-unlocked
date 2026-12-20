#!/bin/bash
# Verify the exported iPhone package locally, without opening the app or sending it anywhere.
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
ipa="${1:?Pass a locally exported MU IPA}"
: "${DEVELOPMENT_TEAM:?Specify the publisher team to verify}"
bundle="${MU_BUNDLE_ID:-org.meleeunlocked.mobile}"
unzip -tq "$ipa"
scratch="$(mktemp -d "${TMPDIR:-/tmp}/mu-verify.XXXXXXXX")"
trap 'rm -rf "$scratch"' EXIT
ditto -x -k "$ipa" "$scratch"
app="$scratch/Payload/MeleeUnlocked.app"
test -s "$app/embedded.mobileprovision"
codesign --verify --deep --strict --verbose=2 "$app"
codesign -dvv "$app" 2>"$scratch/signature.txt"
grep -q '^Authority=Apple Distribution:' "$scratch/signature.txt"
grep -Fxq "TeamIdentifier=$DEVELOPMENT_TEAM" "$scratch/signature.txt"
grep -Fxq "Identifier=$bundle" "$scratch/signature.txt"
xcrun lipo -verify_arch arm64 "$app/MeleeUnlocked"
plutil -lint "$app/Info.plist" "$app/PrivacyInfo.xcprivacy"
security cms -D -i "$app/embedded.mobileprovision" >"$scratch/profile.plist"
codesign -d --entitlements - --xml "$app" >"$scratch/entitlements.plist" 2>/dev/null
python3 - "$scratch" "$DEVELOPMENT_TEAM" "$bundle" <<'PY'
import datetime, pathlib, plistlib, sys
directory, team, bundle = sys.argv[1:]
root = pathlib.Path(directory)
def read(name):
    return plistlib.loads((root / name).read_bytes())
profile = read("profile.plist")
app = read("Payload/MeleeUnlocked.app/Info.plist")
if app["CFBundleIdentifier"] != bundle or team not in profile["TeamIdentifier"]:
    sys.exit("Wrong application or publisher.")
if "iOS" not in profile["Platform"] or profile["ExpirationDate"] <= datetime.datetime.utcnow():
    sys.exit("Invalid or expired iOS profile.")
if profile.get("ProvisionsAllDevices") or "ProvisionedDevices" in profile:
    sys.exit("Expected an App Store provisioning profile.")
for entries in (profile["Entitlements"], read("entitlements.plist")):
    if (entries["com.apple.developer.team-identifier"] != team or
        entries["application-identifier"] not in (prefix+"."+bundle for prefix in profile["ApplicationIdentifierPrefix"]) or
        entries.get("get-task-allow") is not False or entries.get("beta-reports-active") is not True):
        sys.exit("Invalid App Store entitlements.")
for item in root.rglob("*"):
    if item.suffix.lower() in (".iso", ".gci", ".slp", ".so") or item.name.lower()=="user.json":
        sys.exit("Unexpected player content or desktop runtime in the IPA.")
print("Verified", bundle, app["CFBundleShortVersionString"], "build", app["CFBundleVersion"],
      "for", profile["TeamName"], "with profile expiry", profile["ExpirationDate"], "UTC")
PY
