# UI source attribution and removal map

This file records which third-party projects contribute to the in-game UI and
where their code or assets live. Keep imported files inside the named source
boundary so a later removal does not require searching shared settings code.

## Launcher chat emoji

The eight chat emoji icons in `port/app/emoji_*.png` and `port/app/emoji_*.ico`
come from [Twemoji](https://github.com/twitter/twemoji), licensed under
[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). The source PNGs
are the 72-pixel assets for waving hand, thumbs up, tears of joy, fire, heart,
video game, handshake, and party popper. The ICO files are resized derivatives
embedded by `port/app/launcher.rc` for the Windows lobby picker.

## GD's Melee UI

The settings UI's third appearance option ports the current settings toolkit
from [GD's Melee](https://github.com/GurekamDhillon/gd-melee-workspace).
The previous adaptation reference was commit
`9b6753cd296955b065df7b3f7bbfbe08178eeb01`. Source reviews were made on
2026-09-23 at `GurekamDhillon/gd-melee-workspace`
(`477aff14eb2608ccf7780f936e65136cb1c1cbe2`) and its runtime repository,
`GurekamDhillon/melee` branch `pc-port`
(`efc484806c4137cca67bbc9129a29e1d863a54d7`). Relevant files include
`menu/pipeline/hub_layout.py`, `menu/pipeline/hub_motion.py`,
`menu/out_hub/{hub_layout,hub_motion}.json`, and `src/melee/gm/gmfrontend*`.

The upstream project is licensed under GNU GPL version 2 or later. Its native
frontend runs inside a separate compiled-decompilation engine and is not a
drop-in module for this checkout's static-recompilation runtime. This project
is porting its layout and motion contracts into its own renderer. The slide
curves are integrated in `port/runtime/gx/ui_sources/gd_melee/motion.h`, and
the extracted source art is in that directory's `assets/`. The settings
controls still live in `port/runtime/gx/pc_settings.cpp`, so this is
not yet an exact port of the full frontend. Keep further ported files and
assets under `port/runtime/gx/ui_sources/gd_melee/` with their source revision
and notices, and call them through a small adapter. See
`port/runtime/gx/ui_sources/README.md` for the removal boundary.

The current toolkit import is in `assets/kit/`: the Options palette, chrome,
list/widget geometry, source button glyphs, and eight Source Sans 3 font atlases
with their exact glyph metrics. `text.inl` draws the atlas glyphs with the
original kerning and shear. Source Sans 3 has its own SIL OFL notice in
`assets/kit/SourceSans3-OFL.md`. `tools/import_gd_kit.py` makes this import
reproducible from the reviewed revisions. Old blue frame textures are retained
for attribution/history but no longer define the GD settings layout.

## YAMPP

The [YAMPP source](https://github.com/sonsegajp/YAMPP) was reviewed at commit
`b560eb9e64bcf07dbe5d4251483d609317fc60a3`. Its native-menu work was inspected
as a reference, but no YAMPP UI code, assets, screenshots, fonts, or game
resources have been copied into the shipping source or test package as of this
revision. The local `build-integration/yampp-source-review` checkout is
temporary research material and must not be packaged.

If YAMPP-derived UI content is integrated, put every such file under
`port/runtime/gx/ui_sources/yampp/`, include the source revision and a per-file
origin/license manifest there, and include that directory's notices in the
test package. Do not mix those files into `pc_settings.cpp` or the GD Melee
directory. Deleting `port/runtime/gx/ui_sources/yampp/` and its single adapter
will remove those additions without affecting the other appearance options.

YAMPP's source credits list licenses for components it uses, but the review
checkout did not provide a top-level YAMPP license grant. Do not copy a YAMPP
file into this project until its applicable file-level license is confirmed.

## Redesigned UI (optional)

The optional Redesigned UI refresh (`port/runtime/gx/ui_sources/redesigned/`,
invoked through `port/runtime/gx/redesigned_ui.h` and `redesigned_ui.cpp`) is a
clean-room GPL-2.0-or-later implementation inspired visually by Dave Abarra's
"Melee Redesigned" concept videos (`XbPBV71g1_s` and `ZC3DofH1h7Q`). No assets,
wallpapers, fonts, or code from Dave Abarra or Nintendo are stored in this
repository (the bundled fonts below are separately licensed): fighter portraits, stock icons, and stage previews are decoded at
runtime from the player's own Melee NTSC 1.02 ISO when present, with procedural
vector fallbacks otherwise. See `port/runtime/gx/ui_sources/redesigned/ORIGIN.md`
for the full boundary and removal checklist.

### Bundled fonts (SIL Open Font License 1.1)

The Redesigned UI ("Main Stage", `docs/redesigned-ui/DIRECTION.md`) ships three type families in
`port/runtime/gx/ui_sources/redesigned/assets/fonts/`, unmodified static TTFs from their upstream
releases, each under the SIL Open Font License 1.1:

| Family | Files | Copyright | Licence text |
|---|---|---|---|
| Barlow Condensed | `BarlowCondensed-SemiBold/Bold/ExtraBold/Black.ttf` | 2017 The Barlow Project Authors (https://github.com/jpt/barlow) | `docs/licenses/barlow-condensed-OFL.txt` |
| Barlow | `Barlow-Medium/SemiBold/Bold.ttf` | 2017 The Barlow Project Authors (https://github.com/jpt/barlow) | `docs/licenses/barlow-OFL.txt` |
| JetBrains Mono | `JetBrainsMono-Medium/Bold.ttf` | 2020 The JetBrains Mono Project Authors (https://github.com/JetBrains/JetBrainsMono) | `docs/licenses/jetbrains-mono-OFL.txt` |

The Barlow files come from the Google Fonts repository (`ofl/barlowcondensed`, `ofl/barlow`) and
the JetBrains Mono files from `JetBrains/JetBrainsMono` (`fonts/ttf`). The same licence texts sit
beside the fonts (`OFL-*.txt`), and the release packages copy them into `Licenses/`. The fonts are
not sold on their own and keep their Reserved Font Names; obliques are drawn by shearing the
upright glyphs at render time, so no modified font file exists.
