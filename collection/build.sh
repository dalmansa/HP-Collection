#!/bin/bash
# Builds build/collection.exe with MSYS2 UCRT64 (gcc, g++)
cd "$(dirname "$0")"
mkdir -p build/obj
L=third_party/barthes-launcher
set -o pipefail
gcc -O2 -c $L/xiso.c -o build/obj/xiso.o &&
gcc -O2 -c $L/gamecheck.c -o build/obj/gamecheck.o &&
g++ -std=c++20 -O2 -c $L/net.cpp -o build/obj/net.o &&
g++ -std=c++20 -O2 -c $L/games.cpp -o build/obj/games.o &&
g++ -std=c++20 -O2 -municode ${VERSION:+-DCOLLECTION_VERSION=\"$VERSION\"} -c src/shell.cpp -o build/obj/shell.o &&
g++ -municode -mwindows -o build/collection.exe build/obj/*.o \
    -ld2d1 -ldwrite -lwindowscodecs -lole32 -lxinput -lwinmm -luuid -lshell32 -lwinhttp -lbcrypt -lversion \
    -static -static-libgcc -static-libstdc++ 2>&1 | head -60
echo build=$?
