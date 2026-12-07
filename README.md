# Forza3DS

A native 3D driving game for the **Nintendo 3DS family**, written in C for ARM11 with **devkitARM, libctru and Citro3D**. It is a standalone homebrew application, not an emulator or a port of the original Forza engine.

The current build is a playable free-driving prototype built around a procedurally generated island of adjustable size, a 16-car fictional catalogue, a custom vehicle simulation and a streamed 3D renderer. The user reported a stable **60 FPS with every graphics setting at maximum** on their New 3DS for an earlier build; cel shading, anti-aliasing, the free detail distances and the forests have not been measured on hardware yet.

**Old 3DS / 2DS** consoles are accepted too, with the same features and settings. The game does not detect or change any setting for them: lower what is needed in the settings menu. The 804 MHz clock, the extra cores and the extra memory of the New 3DS are only used when present. Performance on the older consoles has not been measured on hardware.

## Current features

### World and exploration

- Seeded island, **2 to 12 km wide** (8 km by default), chosen on the island screen. The same seed, size and generator version reproduce the same terrain, roads, settlements and buildings. Small islands have fewer villages and no industrial area below 4 km; large ones take longer to generate. If memory runs short, a smaller island is made and the game says so.
- Independent generation seeds keep terrain, biomes, roads, settlements, buildings and small scenery from changing one another.
- Mountain ranges, a volcano, coastlines, beaches, plains, farmland, forests, bamboo, highlands, rocky and snowy areas.
- Rivers, lakes and waterfalls.
- A generated road network with main roads, secondary roads, streets and dirt tracks. The generator builds routes around the terrain and supports bridges and earthworks. Roads never overlap or run glued together: they only meet at flat, levelled junctions.
- City, industrial area, villages, harbour and other named points of interest.
- Buildings and per-sector scenery: houses, shops, apartment blocks, factories, warehouses, shrines, torii gates, trees, bamboo, rocks, bushes, lamps, rails, parked cars and roadside obstacles.
- Closed forests with ragged edges, clearings, undergrowth and stands of one species (pines, cedars, oaks, maples, bamboo), snow pines up high, groves on plains and highlands, hedges between fields. Distant woods are drawn as clumps, then as canopy on the far landscape.
- Up to 24 seeded jump ramps.
- Island seed and size selection, map, destination selection and fast travel.
- Nearby scenery geometry is streamed by sector, with separate near/far geometry levels.

### Cars and workshop

- **16 fictional vehicles**, with different body proportions and mechanical characteristics: kei car, hatchback, coupé, roadster, supercar, SUV, 4x4, pick-up, saloon, estate, V12 grand tourer, buggy, van, classic car and drift coupé.
- Mode Libre gives access to the full catalogue without purchases or progression unlocks.
- 3D vehicle inspection and workshop pages for engine, turbo, rev limit, gearbox, differentials, suspension, tyres, brakes, paint and wheel colour.
- Mechanical changes feed into the driving simulation; engine configuration also changes the generated engine sound.
- The free garage can be saved manually and restored.

### Vehicle simulation

- Six-degree-of-freedom rigid-body vehicle dynamics.
- Four independently simulated wheels, each with its own rotation, suspension and tyre forces.
- Spring/damper suspension, anti-roll bars, suspension travel and load transfer.
- Combined longitudinal and lateral tyre slip, with grip depending on tyre, wheel load and surface.
- Distinct asphalt, gravel, grass, dirt, sand and water interactions. Loose surfaces include bumps, winding ruts and wheel digging under wheelspin.
- Engine inertia, clutch, gearbox, differentials and automatic/manual transmission.
- Steering response varies with speed. With driving aids disabled, the simulation does not automatically correct the steering, heading or vehicle path: understeer and oversteer come from tyre forces and available grip.
- Independently configurable driving aids:
  - **ABS** modulates braking to limit wheel lock.
  - **TCS** intervenes on drive torque when driven wheels spin.
  - **ESC** intervenes through engine-torque reduction only; it does not selectively brake wheels or steer the car.
- Jumps with free wheel movement while airborne, suspension-based landings and damage to suspension alignment/damping after hard landings.
- Vehicle/obstacle collisions, body contact, rollover recovery and water drag.

### Graphics and cameras

- Native Citro3D renderer for the PICA200 GPU.
- Cel shading by default, like a comic book: light in three flat bands, black outlines around cars, trees and buildings (can be switched off), strong colours and smooth textures. The realistic style remains in the settings.
- Anti-aliasing: off (default), x2 or x4.
- Procedurally generated textures for ground, rocks, roads, buildings, foliage, water and environment elements; no external texture pack is required.
- Sun and vehicle shadows.
- Reflective materials for vehicle paint, glass and water.
- Dust, thrown stones and grass, water spray, tyre smoke, and skid marks or tyre tracks that depend on the surface and on how much each wheel slides.
- Dynamic daylight with a day/night cycle, sunrise/sunset colour changes and moonlit night lighting.
- Sector-based world rendering with level of detail: near detail, mid detail, view distance and vegetation density are set by the player.
- Chase camera with C-stick orbit and adjustable distance/height; cockpit camera with steering wheel and dashboard.
- The lower screen provides the driving HUD and island map.

### Audio, controls and saving

- Procedural engine sound updated from engine speed/load and workshop configuration.
- Tyre sound per surface: squeal on asphalt, scrubbing and stones when sliding on loose ground.
- Separate engine and ambience volume settings; audio is paused with the game pause flow.
- Rebindable driving controls, Circle Pad sensitivity and dead-zone settings.
- Settings include camera, simulation profile, 30/60 FPS limit, HUD/FPS display, style, outlines, anti-aliasing, detail and view distances, vegetation density, shadows, time of day and audio volumes.
- Settings are saved automatically. The Mode Libre garage is saved on request.
- Versioned, checksummed save files with validation, temporary-file writes and backup handling.

## Controls (defaults)

| Control | Action |
|---|---|
| Circle Pad | Steering |
| A | Accelerator (hold B at rest to reverse in automatic) |
| B | Brake |
| Y | Handbrake |
| L / R | Downshift / upshift in manual mode |
| C-stick | Chase-camera orbit |
| X | Toggle chase / cockpit camera |
| SELECT | Island map |
| START | Pause |
| R in the garage | Rev the engine |

Driving buttons can be reassigned in Settings. In menus, use the D-pad or Circle Pad to navigate, left/right to adjust, A to confirm and B to go back. The island menu lets you choose the world seed and travel destinations.

## Build

Install devkitPro with the 3DS packages, including devkitARM, libctru, picasso and Citro3D.

From the repository root:

```sh
make
```

This produces `forza3ds.3dsx`. To enable the frame-timing CSV profiler:

```sh
make PROFILE=1
```

Copy the 3DSX to the SD card and launch it with the Homebrew Launcher. The DSP firmware dump is required for sound:

```
sdmc:/3ds/dspfirm.cdc
```

## Tests and CI

The hardware-independent modules have deterministic host tests, built with AddressSanitizer and UndefinedBehaviorSanitizer. They cover application flow, input/camera, vehicle physics, the generated island, rendering helpers, saves, workshop and audio synthesis.

```sh
git clone https://github.com/devkitPro/citro3d.git /tmp/citro3d
CITRO3D_DIR=/tmp/citro3d tests/run.sh
```

GitHub Actions is configured to:
1. Build the native 3DSX with devkitARM and Citro3D.
2. Upload the 3DSX as a workflow artifact.
3. Check that the 3DSX relocations are accepted by the Homebrew loader.
4. Run the deterministic host tests.

A successful host test or cross-compilation does **not** prove correct behaviour or target performance on a physical console.

## Known limitations / not implemented

- The catalogue holds 32 fictional cars. The generated island is kept on the SD card (saves/island_cache.bin, last island only, checksummed) and read back at the next start instead of being generated again; the cars' meshes are built from code at start (about 3.1 MB of vertices) and are not cached.
- Mode Progression: start with one car chosen among three, earn yen from races, buy cars, parts, paint and rims, pay for repairs (damage stays until repaired) and restore abandoned cars found by driving close to them; they are scattered over the island (about one sector in three) and the model depends on the biome (4x4 and buggies in forests, kei cars and classics in villages, GTs in cities...). Engines are parts (32 engines, any engine in any car, bought once in Progression, all free in Free mode). Progression has no fast travel: each town and village has a physical garage beside its road (drive slowly onto the forecourt to go in: cars, workshop, repair, dealership, save), abandoned cars show as a "?" on the map within 300 m without saying which car. Each wreck also holds an engine; fuel is burnt in Progression (one tank per car, petrol stations beside the garages, tow truck when dry); the garage menu has local standings against five reference drivers; the workshop has a dyno with torque and power curves. One manual save (made in a garage) holds the island (seed, size, generator version), garage, money, position and finds. Tested on a PC and in an emulator, not on a console. Race records and imported OBJ bodies are shared with Free mode; races other than point to point and discovery of wrecks as husks left in the world are not done.
- There are no AI opponents or road traffic.
- Custom car bodies can be imported from OBJ/MTL packages on the SD card (workshop, "Carrosserie 3D (OBJ)"); see docs/ASSET_PIPELINE.md. Textures (map_Kd) are not read, only MTL diffuse colours; scenery models are not importable; the wheels are always drawn by the game. Checked on a PC and in an emulator, not on a console.
- The island is generated from code; there is no external world editor or user-authored map importer.
- Positional audio, reverb and biome-specific ambient soundscapes are not implemented.
- Texture quality is not a user-adjustable setting.
- Stereoscopic 3D is not part of the current build.
- The user reported stable 60 FPS at maximum graphics settings on their New 3DS for an earlier build. The current graphics (cel shading, outlines, anti-aliasing, forests, free distances) have only been checked in an emulator and on a PC; no benchmark log is published.

## Documentation

- [TODO.md](TODO.md) — project scope, implementation checklist and remaining work
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — engine architecture
- [docs/COORDINATE_CONVENTIONS.md](docs/COORDINATE_CONVENTIONS.md) — world axes, units and rendering conventions
- [docs/ASSET_PIPELINE.md](docs/ASSET_PIPELINE.md) — planned external OBJ/MTL asset pipeline
