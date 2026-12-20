#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Produce a local archive. Only --signed --provision may update Apple signing assets.
set -euo pipefail
cd "$(dirname "$0")/../.."
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode.app/Contents/Developer}"
options=()
if (( $# > 1 )) && [[ ! ( $# == 2 && "$1" == --signed && "$2" == --provision ) ]]; then
    echo 'Use --unsigned or --signed [--provision].' >&2
    exit 2
fi
case "${1:-}" in
    --unsigned)
        options+=(CODE_SIGNING_ALLOWED=NO)
        product="MU-Unsigned"
        ;;
    --signed)
        : "${DEVELOPMENT_TEAM:?Specify the publisher team identifier from Xcode}"
        if [[ "${2:-}" == --provision ]]; then options+=(-allowProvisioningUpdates); fi
        options+=("DEVELOPMENT_TEAM=$DEVELOPMENT_TEAM" CODE_SIGN_STYLE=Automatic
                  CODE_SIGNING_ALLOWED=YES CODE_SIGNING_REQUIRED=YES)
        product="MU-Signed"
        ;;
    *)
        echo 'Usage: port/ios/archive.sh --unsigned | --signed [--provision]' >&2
        exit 2 ;;
esac
if [[ -n "${MU_BUNDLE_ID:-}" ]]; then options+=("PRODUCT_BUNDLE_IDENTIFIER=$MU_BUNDLE_ID"); fi
if [[ -n "${MU_BUILD_NUMBER:-}" ]]; then options+=("CURRENT_PROJECT_VERSION=$MU_BUILD_NUMBER"); fi
port/ios/Engine/prepare.sh
archive="$PWD/build-ios/$product-$(date +%Y%m%d-%H%M%S).xcarchive"
xcodebuild -project port/ios/MeleeUnlocked.xcodeproj -scheme MeleeUnlocked \
    -destination 'generic/platform=iOS' -configuration Release \
    -derivedDataPath "$PWD/build-ios/ArchiveDerivedData" -archivePath "$archive" \
    "${options[@]}" archive
app="$archive/Products/Applications/MeleeUnlocked.app"
test -x "$app/MeleeUnlocked"
test -s "$app/Assets.car"
plutil -lint "$app/Info.plist" "$app/PrivacyInfo.xcprivacy"
xcrun lipo -verify_arch arm64 "$app/MeleeUnlocked"
if find "$app" -type f \( -iname '*.iso' -o -iname '*.gci' -o -name '*.slp' -o -name user.json -o -name '*.so' \) | grep -q .; then
    echo "Unexpected player content or desktop runtime in the archive" >&2
    exit 1
fi
if [[ "$1" = --signed ]]; then
    codesign --verify --deep --strict "$app"
    test -s "$app/embedded.mobileprovision"
    team="$(codesign -dv "$app" 2>&1 | sed -n 's/^TeamIdentifier=//p')"
    profileTeam="$(security cms -D -i "$app/embedded.mobileprovision" | plutil -extract TeamIdentifier.0 raw -)"
    if [[ "$team" != "$DEVELOPMENT_TEAM" || "$profileTeam" != "$team" ]]; then
        echo 'The signing identity and provisioning profile must belong to the selected publisher team.' >&2
        exit 1
    fi
fi
echo "$archive"
