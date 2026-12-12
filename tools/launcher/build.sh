#!/bin/sh
# Builds "Redux Launcher.exe" (Windows x64, SDL2 linked statically, all resources inside the exe).
#
# On Windows: run it from the w64devkit shell.        sh tools/launcher/build.sh
# On Linux:   use a MinGW-w64 cross compiler.          CC=x86_64-w64-mingw32-gcc WINDRES=x86_64-w64-mingw32-windres sh tools/launcher/build.sh
#
# Needs SDL2 2.30.3 for MinGW unpacked in ext/ at the root of the repository (same place the game uses),
# or point SDL at its x86_64-w64-mingw32 folder.
set -e
cd "$(dirname "$0")"
CC=${CC:-gcc}
WINDRES=${WINDRES:-windres}
STRIP=${STRIP:-strip}
SDL=${SDL:-../../ext/SDL2-2.30.3/x86_64-w64-mingw32}
L=third/lzma
OUT="Redux Launcher.exe"

if [ ! -f "$SDL/lib/libSDL2.a" ]; then
    echo "SDL2 not found at $SDL (download SDL2-devel-2.30.3-mingw.zip and unpack it into ext/)" >&2
    exit 1
fi
mkdir -p obj
CFLAGS="-O2 -Wall -Wno-unused-function -Wno-missing-braces -I$SDL/include/SDL2 -Isrc -D_7ZIP_PPMD_SUPPPORT"

echo "compiling the launcher"
for f in launcher ui jobs cfg archive plat_win video_mf audio rel json; do
    $CC $CFLAGS -c src/$f.c -o obj/$f.o
done
$CC -O2 -w -Isrc -include src/rx_utf8.h -c src/redux_extract.c -o obj/redux_extract.o
echo "compiling the LZMA SDK"
for f in 7zAlloc 7zArcIn 7zBuf 7zCrc 7zCrcOpt 7zDec 7zStream Bcj2 Bra Bra86 BraIA64 CpuArch Delta Lzma2Dec LzmaDec Ppmd7 Ppmd7Dec; do
    $CC -O2 -w -D_7ZIP_PPMD_SUPPPORT -c $L/$f.c -o obj/lz_$f.o
done
echo "embedding the resources"
$CC -c src/res.S -o obj/res.o
$WINDRES -O coff -i src/launcher.rc -o obj/rc.o
echo "linking"
$CC -o "$OUT" obj/*.o -mwindows -static "$SDL/lib/libSDL2.a" \
    -lsetupapi -lwinmm -limm32 -lversion -loleaut32 -lole32 -luuid -lgdi32 -luser32 -lshell32 -lcomdlg32 \
    -lmfplat -lmfreadwrite -lmfuuid -lshlwapi -lwinhttp -ladvapi32 -lcfgmgr32
$STRIP "$OUT" 2>/dev/null || true
echo "done: tools/launcher/$OUT"
