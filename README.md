# Dock & Handheld Profiles

A native `switch-arm64` mod for [The Legend of Zelda: Twilight Princess — Alek's Ultimate NX Edition](https://github.com/Alexgg1014/The-Legend-of-Zelda-Twilight-Princess-Alek-s-Ultimate-NX-Edition) that automatically switches framerate mode, FPS cap, and internal resolution between Handheld and Docked modes.

Ideal for Nintendo Switch setups running 120Hz TV output (e.g. 4IFIR CFW) where you want a higher cap when docked and a lower cap or different resolution in handheld mode.

## Features

- **Separate Handheld & Docked profiles** configured from **Mods → Dock & Handheld Profiles**:
  - **Framerate Mode:** `Leave Unchanged`, `Off (30 FPS)`, `Capped`, or `Unlimited`
  - **FPS Cap:** `30`–`540` FPS (defaults: `60 FPS` handheld, `120 FPS` docked)
  - **Internal Resolution:**
    - Handheld: `Leave Unchanged`, `Auto`, `540p`, `720p`
    - Docked: `Leave Unchanged`, `Auto`, `540p`, `720p`, `900p`, `1080p`
  - **Toast on Dock/Undock:** optional brief notification when switching display modes
- **Non-destructive:** applies settings via Dusklight's override config layer (`dusk::config::load_arg_override`), leaving your saved `config.json` untouched.
- **Minimal ABI surface:** imports only `dusk::display::mode()` and `dusk::config::load_arg_override()` from the host NRO.

## Installation

1. Copy `dock_profiles.dusk` to:
   ```text
   sdmc:/switch/dusklight/mods/dock_profiles.dusk
   ```
2. Launch Dusklight, open **Mods**, enable **Dock & Handheld Profiles**, and configure your Handheld and Docked profiles.

## Building

Requires `devkitA64` (e.g. the `docker.io/devkitpro/devkita64` container) and a checkout of [Alek's Ultimate NX Edition](https://github.com/Alexgg1014/The-Legend-of-Zelda-Twilight-Princess-Alek-s-Ultimate-NX-Edition):

```bash
cmake -S . -B build-switch -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=/path/to/dusklight/platforms/switch/cmake/SwitchArm64Mod.toolchain.cmake \
  -DDUSK_DIR=/path/to/dusklight

cmake --build build-switch
```

The packaged mod is written to `build-switch/mods/dock_profiles.dusk`.
