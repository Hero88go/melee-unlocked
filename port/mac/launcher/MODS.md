# Mac visual mods

Open **Mods** in the launcher while the game is closed. Use **Get** to download, verify, build and select one look. **Import** takes the original ZIP for each Animelee edition or the official Diet Melee Linux patcher tar.gz for any Diet variant. Leave the clean NTSC 1.02 ISO selected on Play. Start with local VS. The game’s own in-game installer remains Windows-only.

The five cards share the upstream scanner and the game’s existing settings. The two Animelee editions use separate files under Mods/Discs. Diet Classic, Diet 64 and Crystal use Looks. Select **Use** to change looks, **Turn off** to return to the stock look or **Remove** to delete a verified image. Diet selection replaces the current low-detail preset and turning it off uses the stock preset. The regular launcher and High FPS share installed files and use separate settings profiles. An installation needs space for temporary patch files in addition to the finished image.

## Test on Apple Silicon

Build with `bash port/mac/launcher/package-launcher.sh` and Homebrew xdelta and xz in addition to the regular build prerequisites. The packaged launcher includes the patcher. No patch archive or game data is bundled.

Run the integration test with absolute paths to three original downloads and a fresh temporary profile. It builds each variant against the source disc, switches, disables, then removes the test images. To exercise the live download path, replace each archive argument with the word `online`.

```sh
cmake --build build-mac-launcher --target test_mac_looks
build-mac-launcher/test_mac_looks "$(mktemp -d)/profile" "$ISO" "$CE_ZIP" "$DBZ_ZIP" "$DIET_TAR_GZ"
```

The High FPS wrapper takes an optimized game bundle, a new destination app path, the launcher ZIP and its SHA-256 as positional arguments to `port/mac/package-high-refresh.sh`. Its unpack directory includes the archive digest so that an older launcher cannot silently take over.
