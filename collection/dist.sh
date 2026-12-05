#!/bin/bash
# Builds and packs dist/HP-Collection-windows-<version>.zip (collection.exe, README, licences) and its .sha256
cd "$(dirname "$0")"
bash build.sh || exit 1
v=$(grep -o 'kVersion = "[^"]*"' src/shell.cpp | cut -d'"' -f2)
out=dist/HP-Collection
rm -rf "$out"
mkdir -p "$out/licenses"
cp build/collection.exe dist/README.txt "$out/"
cp LICENSE "$out/licenses/HP-Collection.txt"
cp third_party/barthes-launcher/LICENSE "$out/licenses/Barthes-Launcher.txt"
zip="HP-Collection-windows-$v.zip"
(cd dist && rm -f "$zip" && /c/Windows/System32/tar.exe -a -cf "$zip" HP-Collection && sha256sum "$zip" > "$zip.sha256")
ls -la "dist/$zip" "dist/$zip.sha256"
