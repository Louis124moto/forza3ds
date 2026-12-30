#!/usr/bin/env bash
# Host tests of every hardware-independent module, with address and undefined
# behaviour sanitizers. CITRO3D_DIR must point to a citro3d source checkout
# (only its maths library is compiled).
set -euo pipefail
cd "$(dirname "$0")/.."
: "${CITRO3D_DIR:?set CITRO3D_DIR to a citro3d source checkout}"
OUT="${OUT:-$(mktemp -d)}"
CC="${CC:-cc}"
FLAGS="-std=gnu11 -O1 -g -D_GNU_SOURCE -Itests -Iinclude/forza3ds -I$CITRO3D_DIR/include"
SAN="${SAN:--fsanitize=address,undefined -fno-sanitize-recover=undefined}"

PORTABLE="source/core/core.c source/core/photo.c source/world/events.c source/world/season.c source/core/app.c source/input/input.c source/physics/physics.c
source/physics/collision.c source/vehicle/vehicle.c source/vehicle/fuel.c source/vehicle/engines.c source/vehicle/bodydent.c source/vehicle/damage.c source/physics/aero.c source/world/lightning.c source/vehicle/parts.c source/vehicle/kit.c source/vehicle/catalog.c
source/world/world.c source/world/roadnet.c source/world/traffic.c source/world/race.c source/world/gps.c source/world/pacenotes.c source/world/guideline.c source/audio/speech.c source/world/copilot.c source/ui/lowerscreen.c source/world/region.c source/world/groundref.c source/world/props.c source/generation/noise.c
source/generation/gen_relief.c source/generation/gen_water.c source/generation/gen_sites.c
source/generation/gen_roads.c source/generation/gen_ramps.c source/generation/gen_buildings.c
source/generation/generate.c source/save/save_io.c source/save/settings.c source/save/garage.c source/save/career.c source/save/worldcache.c
source/ui/workshop.c source/ui/canvas.c source/ui/screens.c source/ui/cluster.c source/ui/mapimage.c source/render/camera.c
source/assets/objmodel.c source/vehicle/custom.c source/render/meshbuild.c source/render/meshes.c source/render/textures.c source/render/daylight.c
source/render/trees.c source/render/flora.c source/render/hdstream.c source/render/effects.c source/render/sectormesh.c source/render/stream.c source/render/scene.c source/render/tunnelmesh.c source/world/weather.c source/audio/synth.c source/audio/enginebank.c source/audio/ambience.c source/audio/surroundings.c"

C3D_MATHS=""
for f in mtx_lookat mtx_multiply mtx_persptilt mtx_rotatex mtx_rotatey mtx_rotatez mtx_scale mtx_translate; do
	C3D_MATHS="$C3D_MATHS $CITRO3D_DIR/source/maths/$f.c"
done

# Third-party maths: built without our warning flags.
for f in $C3D_MATHS; do
	$CC $FLAGS $SAN -c "$f" -o "$OUT/c3d_$(basename "$f" .c).o"
done
$CC $FLAGS $SAN -Wall -Wextra -Werror $PORTABLE tests/test_*.c "$OUT"/c3d_*.o -lm -o "$OUT/forza3ds-tests"
"$OUT/forza3ds-tests"
