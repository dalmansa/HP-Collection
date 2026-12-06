#!/bin/bash
# release.sh <version>: the collection's release, one version for everything. Builds the five games as their own
# release scripts do (port/tools/package_release.sh: hardened, no game artwork, base shaders) and the collection,
# and packs release/HP-Collection-windows-<edition>-<version>.zip (and its .sha256) for a GitHub release:
#
#   HP-Collection/collection.exe, README.txt, licenses/
#   HP-Collection/games/<id>/<exe>, shadercache/, licenses/, README.txt, CHANGES.txt   (hp1 hp2 hp3 gof qwc)
#
# Run in MSYS2 UCRT64. Each game needs its disc in <id>/game/ (default.xbe and the rest; a junction to a folder
# elsewhere is fine): the recompiled code is generated from it, so releases are built on a PC with the discs.
# Nothing from the discs goes into the zip.
set -euo pipefail
v="${1:?usage: release.sh <version>}"
root="$(cd "$(dirname "$0")" && pwd)"
edition=PAL  # the discs the code is generated from; each port's regen.sh picks its region from default.xbe
declare -A exe=([hp1]=hpps [hp2]=hpcos [hp3]=hppoa [gof]=hppoa [qwc]=hppoa)
games=(hp1 hp2 hp3 gof qwc)

for g in "${games[@]}"; do
    [ -f "$root/$g/game/default.xbe" ] || { echo "$g/game/default.xbe is missing: put the disc's files there" >&2; exit 1; }
done

out="$root/release/HP-Collection"
rm -rf "$out"
mkdir -p "$out/games" "$out/licenses"

for g in "${games[@]}"; do
    echo "== $g"
    cd "$root/$g"
    [ -f port/src/recomp/gen/recomp_dispatch.c ] || bash port/regen.sh > "$root/release/regen-$g.log" 2>&1 ||
        { tail -20 "$root/release/regen-$g.log"; exit 1; }
    mkdir -p port/logs
    (cd port && VERSION="$v" bash tools/package_release.sh > "$root/release/package-$g.log" 2>&1) ||
        { tail -20 "$root/release/package-$g.log"; exit 1; }
    dist="$(ls -d port/dist/${exe[$g]}-* | sort | tail -1)"
    mkdir -p "$out/games/$g"
    cp -r "$dist"/. "$out/games/$g/"
done

echo "== collection"
VERSION="$v" bash "$root/collection/build.sh"
cp "$root/collection/build/collection.exe" "$root/collection/dist/README.txt" "$out/"
cp "$root/LICENSE" "$out/licenses/HP-Collection.txt"
cp "$root/collection/third_party/barthes-launcher/LICENSE" "$out/licenses/Barthes-Launcher.txt"

zip="HP-Collection-windows-$edition-$v.zip"
cd "$root/release"
rm -f "$zip" "$zip.sha256"
/c/Windows/System32/tar.exe -a -cf "$zip" HP-Collection
sha256sum "$zip" > "$zip.sha256"
ls -la "$zip" "$zip.sha256"
