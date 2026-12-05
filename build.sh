cd /d/HPRecompDEV/HP-Collection
mkdir -p build
g++ -std=c++17 -O2 -municode -mwindows -o build/collection.exe src/shell.cpp -ld2d1 -ldwrite -lwindowscodecs -lole32 -lxinput -lwinmm -luuid -lshell32 -static -static-libgcc -static-libstdc++ 2>&1 | grep -v "^$" | head -40
echo build=${PIPESTATUS[0]}
