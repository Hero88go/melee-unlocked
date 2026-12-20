#!/bin/bash
# Sign and export an MU archive for App Store Connect. No upload or submission.
# SPDX-License-Identifier: GPL-2.0-or-later
set -euo pipefail
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
archive="${1:?Pass the path to the MU xcarchive}"
if (( $# > 2 )) || [[ $# == 2 && "$2" != --provision ]]; then
    echo 'Usage: port/ios/export.sh MU.xcarchive [--provision]' >&2
    exit 2
fi
archive="$(cd "$archive" && pwd)"
app="$archive/Products/Applications/MeleeUnlocked.app"
team="$(plutil -extract ApplicationProperties.Team raw "$archive/Info.plist" || true)"
bundle="$(plutil -extract CFBundleIdentifier raw "$app/Info.plist")"
if [[ -s "$app/embedded.mobileprovision" ]]; then
    codesign --verify --deep --strict "$app"
    [[ -n "$team" && "$(codesign -dv "$app" 2>&1 | sed -n 's/^TeamIdentifier=//p')" == "$team" ]]
elif [[ "${2:-}" == --provision && -z "$(plutil -extract ApplicationProperties.SigningIdentity raw "$archive/Info.plist")" ]]; then
    # Xcode can sign at Store export using a cloud-managed certificate without
    # having to create a device development profile for the archive first.
    : "${DEVELOPMENT_TEAM:?Specify the publisher team to sign at Store export}"
    team="${team:-$DEVELOPMENT_TEAM}"
else
    echo 'Provide a signed archive or set DEVELOPMENT_TEAM and pass --provision for Store signing.' >&2
    exit 1
fi
if [[ -z "$team" || "$team" != "${DEVELOPMENT_TEAM:-$team}" || "$bundle" != "${MU_BUNDLE_ID:-org.meleeunlocked.mobile}" ]]; then
    echo 'The archive does not match the publisher team or app identifier.' >&2
    exit 1
fi
test -x "$app/MeleeUnlocked"
xcrun lipo -verify_arch arm64 "$app/MeleeUnlocked"
if find "$app" -type f \( -iname '*.iso' -o -iname '*.gci' -o -iname '*.slp' -o -iname 'user.json' -o -iname '*.so' \) | grep -q .; then
    echo 'Unexpected player content or desktop runtime in the archive.' >&2
    exit 1
fi
folder="$(mktemp -d "${archive%.xcarchive}-Export.XXXXXXXX")"
options="$folder/ExportOptions.plist"
plutil -create xml1 "$options"
plutil -insert method -string app-store-connect "$options"
plutil -insert destination -string export "$options"
plutil -insert teamID -string "$team" "$options"
plutil -insert signingStyle -string automatic "$options"
plutil -insert manageAppVersionAndBuildNumber -bool NO "$options"
exportArgs=(-exportArchive -archivePath "$archive" -exportPath "$folder/Store" -exportOptionsPlist "$options")
if [[ "${2:-}" == --provision ]]; then exportArgs+=(-allowProvisioningUpdates); fi
xcodebuild "${exportArgs[@]}"
shopt -s nullglob
ipas=("$folder/Store/"*.ipa)
if [[ ${#ipas[@]} != 1 || ! -s "${ipas[0]}" ]]; then
    echo 'Expected one locally exported iOS package.' >&2
    exit 1
fi
DEVELOPMENT_TEAM="$team" MU_BUNDLE_ID="$bundle" "$(dirname "$0")/verify-store.sh" "${ipas[0]}"
echo "Exported locally for publisher review: ${ipas[0]}"
