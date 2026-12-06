# Local Map Enhanced

SKSE plugin for Skyrim (SE 1.5.97, AE 1.6.1170, AE 1.7.104) that upgrades the in-game local map.

## What it does

- Expands the local map to fill the screen over a dark background and hides the default border and title text.
- Lets you zoom in much closer, with smooth mouse-wheel zoom, WASD / arrow key movement, and slower mouse edge scrolling.
- Renders the local map at your full screen HD resolution instead of half size.
- Adds a color shader with Color, Natural, and Parchment presets, plus sliders for saturation, warmth, paper tone, outlines, and brightness.
- Adds 3D lighting and shadows to hills, cliffs, and roofs.
- Settings are in SKSE Menu Framework (`Local Map Enhanced -> Settings`) and `Data/SKSE/Plugins/LocalMapEnhanced.ini`.

## Compatibility

If you prefer another mod for resolution or colors, this plugin steps aside only for that part. It will still keep full screen, better zoom, WASD / arrow key movement, and slower edge scrolling.

- **HD Local Map**: disables our HD resolution scaling so HD Local Map handles it.
- **Local Map Upgrade** or **Local Map Color**: disables our color shader and filters so the other mod's map look is used instead.

## Building

Requires Visual Studio 2022 (C++23), CMake 3.21+, Ninja, and [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set. If `SKYRIM_MODS_FOLDER` or `SKYRIM_FOLDER` is set, the build copies `LocalMapEnhanced.dll` there automatically.

```powershell
git submodule update --init --recursive
cmake --preset release
cmake --build build/release
```

## License

GPL-3.0-or-later, see `COPYING`. Third-party notes are in `licenses/README.md`.
