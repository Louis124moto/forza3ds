# Architecture

## Target

Native Nintendo 3DS application (New and Old models) written in C (gnu11) with devkitARM, libctru and Citro3D.

## Layers

Everything except the files marked **3DS** is portable and runs in the host tests.

| Module | Files | Role |
|---|---|---|
| core | `core/core.c`, `core/app.c`, `core/platform.c` (3DS) | Fixed-step clock, screens and game flow; memory split and New 3DS features |
| input | `input/input.c`, `input/input_hw.c` (3DS) | Bindings, dead zone, sensitivity |
| vehicle | `vehicle/vehicle.c`, `vehicle/catalog.c`, `vehicle/parts.c` | Mechanical definition and runtime state; catalogue and visual dimensions; swappable engine parts |
| physics | `physics/physics.c`, `physics/collision.c` | 6-DOF rigid body, four suspensions and tires, drivetrain, aerodynamic downforce and side shove, camber thrust and self-aligning torque, jumps, rollover, water, collisions (oriented-box footprint, swept path, per-material restitution and friction with crush, two-body shared impulse with full yaw couple, scrape damage, impact particles) |
| generation | `generation/generate.c` and `gen_*.c`, `noise.c` | Deterministic island from a seed: relief, water, sites, roads, ramps, buildings, biomes |
| world | `world/world.c`, `world/props.c` | Compact logical island, height/surface queries, per-sector scenery and obstacles |
| render | `render/camera.c`, `daylight.c`, `textures.c`, `meshes.c`, `sectormesh.c`, `stream.c`, `effects.c`, `scene.c`, `renderer.c` (3DS), `vshader.v.pica` | Procedural textures, sector meshes and streaming, particles and tire tracks, per-frame draw list, Citro3D submission |
| ui | `ui/workshop.c`, `canvas.c`, `screens.c`, `mapimage.c` | Workshop items, software-drawn lower screen, island maps |
| audio | `audio/synth.c`, `audio/enginebank.c`, `audio/engine_audio.c` (3DS) | Procedural sound and sampled engine banks; NDSP streaming |
| save | `save/save_io.c`, `settings.c`, `garage.c` | Checksummed, versioned, atomic files with backup |

`source/main.c` (3DS) only connects the hardware to the application.
The `assets/` module of the roadmap does not exist yet.

## Frame

1. Read input, then `app_update`: menus, and while driving a fixed simulation step
   (60 Hz, or 120 Hz in the precise profile) with a bounded catch-up.
   Physics subdivides each step to at most 1/240 s. Effects are updated once per frame
   from the resulting vehicle state.
2. `app_view` produces an interpolated description of what to show.
3. `renderer.c` waits for the previous frame, swaps in the sector meshes finished by the
   worker thread and asks it for the next one.
4. `scene_build` culls sectors, writes the effect vertices and produces the draw list;
   `renderer.c` submits it.
5. The lower screen is redrawn when the UI changes, and about 30 times a second while driving.

## Island and streaming

The island is 2 to 12 km wide (1 km = 1024 m), split into sectors of 256 m: its
dimensions are fields of `F3DSWorld`, and arrays indexed by sector are sized for the
largest island. Sectors near the
camera use the detailed level (32 terrain cells per side), farther ones a coarse level
(16), and a single 64 m mesh covers the horizon. The player sets both radii and the view
distance (`F3DSView.lodNear`, `lodMid`, `viewDistance`); `stream_plan` fills the slots
nearest first. The sector buffers are a pool sized once at start from the free linear
memory (`stream_fit`: 4 + 9 slots at least, 9 + 36 usual, 20 + 90 at most), with one spare
per level, so no allocation happens while driving; a distance asking for more sectors than
there are slots keeps the nearest ones.

Roads are routed on a 32 m lattice with eight directions. Two edges never cross, the
arms of a node are at least 90 degrees apart, and `relax_conflicts` pulls back the
corner smoothing until no two stretches come closer than their widths. Stretches end
at flat junctions: the ribbons stop a short way from the node, the segments inside are
flagged `F3DS_SAMPLE_JUNCTION`, and `sectormesh.c` draws one patch per junction from the
very corner vertices of the ribbons. `tests/test_island.c` checks every size for
overlaps, flatness and connectivity.

Generating a 12 km island peaks at about 26 MB of heap (measured on the host), within
the 36 MB normal heap asked for on every model.

Plants and rocks grow on a fixed 6.4 m grid, at most one per cell (`props_plant`):
position, choice and checks (biome with a wandering outline, clearing and grove noise,
water, slope, roads, buildings, ramps, altitude) only depend on the seeds, so the meshes
and the collisions, which read the cells around the car, always agree. The vegetation
setting (`F3DSWorld.vegetation`) thins the plants without moving them. In the detailed
level, trees deep in a wood are one quad without a blob shadow (the ground is darkened by
`props_canopy`); the coarse level merges the trees of a 16 m square into one clump; the
far mesh colours and raises woodland. If a sector holds more foliage than its buffer, an
even share of the deep trees is left out (seen only in the densest sectors).

Roads are drawn 9 to 15 cm above the ground the wheels roll on (`road_deck_lift`) so that
they do not flicker against the terrain; the car, its shadow, the camera and the tire
tracks are shown on the drawn surface (`world_deck_lift`, `world_visual_height`).

The road atlas is 1024 x 32 with three mip levels: 128 texels across a road, 4 a metre
along it. A road is seen at a grazing angle and the PICA200 has no anisotropic filtering,
so the level it picks follows the texel density along the way; with that shape, and a LOD
bias of -1 on this texture, the markings stay sharp far ahead. Anything painted along a
road cannot be finer than 25 cm.

## Looks and anti-aliasing

Cel shading is the default. In it the vertex shader outputs lit materials unlit and more
saturated, with the direct light in the second fog coordinate; texture unit 2 holds a
128 x 32 RGBA8 table whose alpha is the fog curve by distance and whose colour is one of
three bands of light by that value (`texture_paint_light`, rewritten when the daylight
changes), and one combiner stage multiplies the colour by it. Textures are repainted flat
and smooth (`texture_paint` with `F3DS_LOOK_CEL`). Outlines (`F3DS_LOOK_INK`) are black:
hulls around the buildings built with the sector meshes (`SPART_OUTLINE`) and the car
bodies and tyres grown about their centre, all drawn with front faces culled, and a line
painted around the leaves in the foliage atlas. Switching the look repaints the textures
between two frames; meshes are shared by both styles.

Anti-aliasing replaces the top screen target by one twice as wide (x2) or twice as wide
and long (x4), averaged by the display transfer.

## Effects

`effects.c` holds a fixed pool of particles (dust, smoke, stones, spray) and a ring of
tire track pieces. It only reads the vehicle state: slip, wheel speed, surface, contact
and time in the air. Its geometry is rebuilt each frame into one linear buffer, and it is
cleared whenever the car changes place.

## Vehicle separation

- Visual data (`F3DSCarVisual`): dimensions used to build meshes and place cameras.
- Physical definition (`F3DSVehicleDef`): everything the simulation reads; edited by the workshop.
- Runtime state (`F3DSVehicleState`): pose, velocities, engine, suspension.

## Data on the SD card

`sdmc:/3ds/forza3ds/settings.bin` is saved automatically.
`sdmc:/3ds/forza3ds/saves/free_garage.bin` (Mode Libre) is saved only on request.
Each file has a magic number, version, size and CRC-32; it is written to a temporary file
then renamed, and the previous good version is kept as `.bak`.
Progression has its own career data and manual save file, separate from the Free garage. See `career.h` and the current status in [TODO.md](../TODO.md).

## Tests and tools

- `tests/run.sh`: host tests with address and undefined-behaviour sanitizers.
- `tools/check3dsx.py`: checks that the 3DSX relocations are accepted by the loader.
- `make PROFILE=1`: logs one line of timings per second to `sdmc:/3ds/forza3ds/perf.csv`.

## Implemented systems and validation

The application layer also connects the road graph, traffic, point-to-point races, race records and ghosts, career progression, garages, fuel, wreck discovery, weather and ambient audio. Their public interfaces live under `include/forza3ds/`; implementation status and known gaps are tracked in [TODO.md](../TODO.md).

The OBJ/MTL car-body importer is implemented; see [ASSET_PIPELINE.md](ASSET_PIPELINE.md). It accepts a constrained subset, validates input and keeps imported visual geometry separate from vehicle physics.

Host tests and successful builds do not prove correct behaviour on physical hardware. Every feature that can be tested independently must also be exercised on a real New 3DS. Record the tested commit, hardware, settings, scenario, result and known defects. A successful test is not a guarantee that the feature is bug-free.
