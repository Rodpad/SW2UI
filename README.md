# SW2UI

Rodpad's SW2 emulator family front ends: the menu, graphics and box art code shared by
[SW2NES](https://github.com/Rodpad/SW2NES), [SW2SNES](https://github.com/Rodpad/SW2SNES) and
[SW2PS2](https://github.com/Rodpad/SW2PS2). SW2Transfer has its own interface and does not use it.

Each app includes this repository as a git submodule at `sw2ui/` (clone with `git clone --recursive`, or run
`git submodule update --init` after cloning). One change here reaches all three apps at their next build.

## What is here

`source/`:

- `uigfx.cpp/.h`: OpenGL ES drawing (rectangles, text with FreeType, images, the 3D box, the game picture).
  `SW2_NES_PICTURE` selects the NES picture (colour numbers) in place of an RGB one.
- `boxart.cpp/.h`: box art and descriptions from ScreenScraper, downloaded on the console.
- `updater.cpp/.h`: the app updates itself from its GitHub releases (Stable or Preview), replacing its own
  `.nro` and restarting through the homebrew loader.
- `audio.cpp/.h`, `json.h`, `crt.h`, `stb_image.cpp`.
- `*.inc`: the shared parts of the front end, included into each app's `main.cpp` where they belong:
  the game list (`browser.inc`, `romlist.inc`), the box art cache, covers and their optimised pack (`art.inc`),
  the details panel (`artpanel.inc`), widgets, tabs and footer (`widgets.inc`), Settings drawing
  (`settingsdraw.inc`), Licences & credits (`credits.inc`), the save-state question when a game is opened
  (`savestates.inc`), touch (`touch.inc`), toasts and messages (`toasts.inc`, `overlays.inc`).
  The app defines what each one names at its top (for example `APP_NAME`, `ROM_HINT`, `GRID_ASPECT`,
  `artSystem()`, `stateBaseFor()`).

`third_party/stb/`: stb_image and stb_image_write (public domain).

## Licence

MIT (see `LICENSE`). The apps that include it keep their own licences.
