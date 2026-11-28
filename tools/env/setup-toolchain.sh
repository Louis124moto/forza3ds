#!/usr/bin/env bash
# Builds a 3DS toolchain on a plain Ubuntu machine when the devkitPro package
# servers cannot be reached: Ubuntu's arm-none-eabi-gcc plus newlib, libctru,
# citro3d, picasso, 3dsxtool and bin2s built from the devkitPro GitHub sources.
#   tools/env/setup-toolchain.sh <dir>
# then: export DEVKITPRO=<dir> DEVKITARM=<dir>/devkitARM PATH=<dir>/devkitARM/bin:$PATH
set -euo pipefail
ROOT=$(realpath -m "${1:?target directory}")
mkdir -p "$ROOT" && cd "$ROOT"
command -v arm-none-eabi-gcc >/dev/null ||
	apt-get install -y gcc-arm-none-eabi libnewlib-arm-none-eabi binutils-arm-none-eabi bison flex
for r in libctru citro3d picasso 3dstools devkitarm-crtls general-tools devkitarm-rules; do
	[ -d $r ] || git clone -q --depth 1 https://github.com/devkitPro/$r.git
done
[ -d newlib-dkp ] || git clone -q --depth 1 --branch devkitPro https://github.com/devkitPro/newlib.git newlib-dkp
DKA=$ROOT/devkitARM BIN=$ROOT/devkitARM/bin LIB=$ROOT/devkitARM/arm-none-eabi/lib
ARCH="-march=armv6k+fp -mtune=mpcore -mfloat-abi=hard -mtp=soft"
mkdir -p "$BIN" build/newlib
(cd build/newlib && CFLAGS_FOR_TARGET="-O2 -ffunction-sections -fdata-sections $ARCH \
	-Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types" \
	../../newlib-dkp/configure --target=arm-none-eabi --prefix="$DKA" \
	--disable-newlib-supplied-syscalls --enable-newlib-mb --disable-newlib-wide-orient \
	--enable-newlib-register-fini --disable-multilib MAKEINFO=true >configure.log 2>&1 &&
	make -j"$(nproc)" MAKEINFO=true >make.log 2>&1 && make install MAKEINFO=true >install.log 2>&1)
g++ -O2 -w -o "$BIN/picasso" -DPACKAGE_STRING='"picasso"' picasso/source/picasso_assembler.cpp picasso/source/picasso_frontend.cpp
g++ -O2 -w -o "$BIN/3dsxtool" 3dstools/src/3dsxtool.cpp 3dstools/src/romfs.cpp
g++ -O2 -w -o "$BIN/smdhtool" -I3dstools/src 3dstools/src/smdhtool.cpp 3dstools/src/lodepng/lodepng.cpp -DPACKAGE_STRING='"smdhtool"'
gcc -O2 -w -o "$BIN/bin2s" -DPACKAGE_STRING='"bin2s"' general-tools/bin2s.c
cp devkitarm-rules/base_rules devkitarm-rules/base_tools devkitarm-rules/3ds_rules "$DKA/"
cp devkitarm-crtls/3dsx.ld devkitarm-crtls/3dsx.specs "$LIB/"
printf '%%rename link sync_dmb_link_orig\n\n*link:\n%%(sync_dmb_link_orig)\n' >"$LIB/sync-dmb.specs"
printf '*lib:\n--start-group -lsysbase -lc --end-group\n' >"$LIB/devkitpro.specs"
arm-none-eabi-gcc -x assembler-with-cpp $ARCH -c devkitarm-crtls/3dsx_crt0.s -o "$LIB/3dsx_crt0.o"
for t in ar as ld nm objcopy objdump ranlib strip size addr2line readelf gcc-ar gcc-nm gcc-ranlib; do
	ln -sf "/usr/bin/arm-none-eabi-$t" "$BIN/arm-none-eabi-$t"
done
G=$(dirname "$(/usr/bin/arm-none-eabi-gcc -print-libgcc-file-name)")
for c in gcc g++; do
	cat >"$BIN/arm-none-eabi-$c" <<WRAP
#!/bin/sh
# Ubuntu's compiler driven against the devkitPro newlib built from source.
for a in "\$@"; do
	[ "\$a" = "-march=armv6k" ] && a="-march=armv6k+fp"
	set -- "\$@" "\$a"; shift
done
exec /usr/bin/arm-none-eabi-$c -specs=$LIB/devkitpro.specs -nostdinc -isystem $DKA/arm-none-eabi/include -isystem $G/include -isystem $G/include-fixed -B$LIB/ -L$LIB "\$@"
WRAP
	chmod +x "$BIN/arm-none-eabi-$c"
done
export DEVKITPRO=$ROOT DEVKITARM=$DKA PATH=$BIN:$PATH
make -C libctru/libctru -j"$(nproc)" lib/libctru.a >ctru.log 2>&1
mkdir -p libctru/lib && cp -r libctru/libctru/include libctru/libctru/default_icon.png libctru/ &&
	cp libctru/libctru/lib/libctru.a libctru/lib/
make -C citro3d -j"$(nproc)" >c3d.log 2>&1 && make -C citro3d install >c3d-install.log 2>&1
echo "Toolchain ready in $ROOT"
