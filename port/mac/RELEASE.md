# Releasing Melee Unlocked from Windows

For 1.1.0, plan a **GitHub draft first**. This lets you review all three downloads together before the public announcement. Routine releases can use a hosted Mac while your own Mac is off. The hosted job still needs the one-time setup below. [Launch status](STATUS.md) lists what has actually run.

## Bring the review branch to Windows

1. Transfer only `mac-native.bundle` to your Windows checkout. Keep the private build inputs, disc images, user profiles and signing files out of the checkout and out of the transfer.
2. Open PowerShell in a clean clone of this repository with current `main` history. Run these commands from the repository root. Adjust the bundle path if you put it elsewhere.

   ```powershell
   git bundle verify .\mac-native.bundle
   git fetch .\mac-native.bundle refs/heads/port/mac-launch:refs/heads/review/mac-1.1
   git switch review/mac-1.1
   git diff --stat origin/main...HEAD
   git -c core.whitespace=cr-at-eol diff --check origin/main...HEAD -- .github/ port/ release/ README.md VERSION
   ```

3. Review the changes, including the Mac workflow, release notes and launcher update behavior. No command above pushes or publishes. When ready, use your normal review and merge process. The hosted workflow runs reviewed commits on `main`.

## One-time setup before a public release

1. Confirm that the team can use **Developer ID Application** for direct Mac distribution and has authorized notarization. An Apple Distribution identity for the store cannot sign this download. If this access is unavailable, keep the Mac release private. See [Apple's Developer ID requirements](https://developer.apple.com/help/account/certificates/create-developer-id-certificates/).
2. The repository needs Actions enabled and a protected `mac-release` environment. Limit access to reviewed main and game release tags, and require release approval as appropriate. The job uses a hosted Apple silicon runner. It needs permission to attach the ZIP to the selected release.
3. A maintainer with appropriate access must separately provision the private build inputs. The kit is named `mac-build-inputs.tar.gz` and belongs on a dedicated private release. The runner reads `MAC_INPUT_REPO` (owner/repository), `MAC_INPUT_TAG`, `MAC_INPUT_SHA256` (64 lowercase hex digits), and a read-only `MAC_INPUT_TOKEN` secret. Verify the digest against the local kit first. Do not attach this kit to the public game release.
4. The signing job requires a separately authorized signing and notarization setup. Its protected environment inputs are named in [the workflow](../../.github/workflows/mac-release.yml). Keep all private keys out of chat, Git, bundles, shared drives and release assets. An unsigned local archive cannot pass the install checks.
5. Rebuild the private inputs when the pinned source revision, toolchains, generated headers or bundled dependencies change. Game source and launcher changes are built from the release commit. Test new hardware or graphics features on a Mac before shipping them.

## Prepare and verify 1.1.0

1. Check out the merged `main` and confirm it matches GitHub. Use your usual Windows and Linux builds for the same revision. The version in `VERSION`, the heading in [the notes](../../release/RELEASE_NOTES_1.1.0.md), the asset filenames and `v1.1.0` must agree. Keep any optional Windows component downloads on the separate `parts-1.1.0` release.
2. In PowerShell, validate the local packages. This step needs Python 3 and reads local files only.

   ```powershell
   $packages = @(
     '--windows', 'release/MeleeUnlocked-1.1.0-win64.zip',
     '--linux', 'release/MeleeUnlocked-1.1.0-linux-x86_64.tar.gz'
   )
   py -3 port/mac/stage_release.py @packages
   ```

3. Only once you intend to upload the Windows and Linux assets, use the GitHub CLI from the clean main checkout to create a draft pinned to that commit and request its Mac build.

   ```powershell
   py -3 port/mac/stage_release.py @packages --stage
   ```

4. In Actions, open **Mac release** for `v1.1.0`. Watch the two game builds, the launcher and host builds, archive checks, Developer ID verification, notarization, stapling and Gatekeeper assessment. A failure leaves the release unpublished. After a setup correction, repeat step 3 against the same draft. The job refuses to overwrite assets.
5. Verify the draft from Windows. This step only reads GitHub and the two local packages.

   ```powershell
   py -3 port/mac/stage_release.py @packages --review
   ```

6. Compare the printed Mac SHA-256 with the successful job summary. Check that the draft has the reviewed notes and `MeleeUnlocked-1.1.0-macos-universal.zip`. Test that exact download on a clean Mac, including first open, upgrade, private play and quit. Check [remaining launch tests](LAUNCH_TESTS.md). Publish manually only after those checks pass. Publishing can trigger the announcement workflow.

## Future releases

Update the version, notes and file paths together. Repeat the draft steps to have every download present at launch. A stable game release published through GitHub also triggers the Mac workflow when the Mac ZIP is missing. That route can leave a gap after the announcement, and an immutable release requires the draft route. Publishing with another workflow's default token may suppress the release event. In that case use the draft workflow or dispatch **Mac release** from main with the exact game tag.

The launcher checks stable releases at startup or when the player chooses **Check for updates**. **Update automatically** is off initially. With it off, the player can defer the update. With it on, the launcher waits for games to close, verifies the download, quits, replaces the app and reopens it. It installs nothing while the launcher is closed. Replacing the app leaves saves, settings and replays in the user's data folder.
