#!/bin/sh
# check_toolchain.sh <w64devkit folder> <SDL2 x86_64-w64-mingw32 folder>
# Run from the repository root with the package's own sh (w64devkit/bin/sh.exe) or any POSIX shell on Windows.
set -e
TC="$1"
SDL="$2"
export PATH="$TC/bin:$PATH"
FLAGS="-iquote include -D USA -D GAME=GAME_SA2 -D TITLE_BAR=sa2.sdl_win32 -D PLATFORM_GBA=0 -D PLATFORM_SDL=1 -D PLATFORM_WIN32=0 -I $SDL/include/SDL2 -D_THREAD_SAFE -D CPU_ARCH_X86=1 -D CPU_ARCH_ARM=0 -D DEBUG=0 -D PORTABLE=1 -D TAS_TESTING=0 -D ENABLE_DECOMP_CREDITS=1"
fails=0
n=0
# the files the Windows build compiles, as the Makefile lists them
SRCS=$(make PLATFORM=sdl_win32 CPU_ARCH=i386 PREFIX= REDUX_PREBUILT_TOOLS=1 NODEP=1 -pn 2>/dev/null | sed -n 's/^C_SRCS := //p' | head -n 1)
CXX_SRCS=$(make PLATFORM=sdl_win32 CPU_ARCH=i386 PREFIX= REDUX_PREBUILT_TOOLS=1 NODEP=1 -pn 2>/dev/null | sed -n 's/^CXX_SRCS := //p' | head -n 1)
[ -n "$SRCS" ] || { echo "couldn't read the source list from the Makefile"; exit 1; }
for f in $SRCS libagbsyscall/libagbsyscall.c; do
    n=$((n + 1))
    gcc -E $FLAGS "$f" -o /dev/null || { echo "missing header for $f"; fails=$((fails + 1)); }
done
for f in $CXX_SRCS; do
    n=$((n + 1))
    g++ -E -x c++ -std=c++11 $FLAGS "$f" -o /dev/null || { echo "missing header for $f"; fails=$((fails + 1)); }
done
echo "$n files preprocessed, $fails failed"
tmp=$(mktemp -d)
printf '#include <windows.h>\n#include <winsock2.h>\nint main(void) { return 0; }\n' > "$tmp/t.c"
printf 'struct A { int x; };\nextern "C" int f(int v) { A a = { v }; return a.x; }\n' > "$tmp/t.cc"
g++ -c -O2 -fno-rtti -fno-exceptions -std=c++11 "$tmp/t.cc" -o "$tmp/t2.o"
gcc -O2 "$tmp/t.c" "$tmp/t2.o" -o "$tmp/t.exe" -mwin32 -mwindows -lkernel32 -lwinmm -lws2_32 -lmingw32 \
    -L"$SDL/lib" -lSDL2main -lSDL2 -lm -luser32 -lgdi32 -lwinmm -limm32 -lole32 -loleaut32 -lshell32 -lsetupapi \
    -lversion -luuid -ladvapi32 -lcfgmgr32 -static
echo "compiled and linked with every library the game uses"
rm -rf "$tmp"
[ "$fails" -eq 0 ]
