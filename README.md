# Harry Potter: La Colección

Los Harry Potter de la primera Xbox, recompilados para PC, como si fueran un solo juego: un menú al estilo de la
época, cada juego se abre dentro de la misma ventana y al salir de él vuelves al menú.

| | Juego | Port |
|---|---|---|
| I | La Piedra Filosofal | `hp1/`, de [Barthes-Recompiled/HP1-Recompiled](https://github.com/Barthes-Recompiled/HP1-Recompiled) |
| II | La Cámara Secreta | `hp2/`, de [Barthes-Recompiled/HP2-Recompiled](https://github.com/Barthes-Recompiled/HP2-Recompiled) |
| III | El Prisionero de Azkaban | `hp3/`, de [Barthes-Recompiled/HP3-Recompiled](https://github.com/Barthes-Recompiled/HP3-Recompiled) |
| IV | El Cáliz de Fuego | `gof/`, nuevo, sobre la base de HP3 |
| Q | Quidditch Copa del Mundo | `qwc/`, nuevo, sobre la base de GoF |

Necesitas tus propios discos. En este repositorio y en sus releases no hay nada de los juegos.

## Jugar

1. Descarga `HP-Collection-windows-PAL-<versión>.zip` de la [última release](../../releases/latest) y descomprímelo en
   una carpeta propia.
2. Abre `collection.exe` y elige la carpeta donde guardas las imágenes `.iso` de tus discos. La colección reconoce cada
   juego y extrae su disco en `games\<juego>\game`.
3. Elige un juego y pulsa A.

Hay una sola versión para todo: la colección avisa cuando sale una nueva y se actualiza entera (todos los juegos
incluidos) sin tocar tus discos, partidas ni ajustes. De momento las releases son para discos PAL (Europa).

Mandos: A jugar o añadir disco, X elegir disco, Back buscar discos en una carpeta, B salir. Durante la partida, Back +
Start mantenidos 1,5 s vuelven a la colección. Más detalles en [collection/dist/README.txt](collection/dist/README.txt).

## Estructura

```
collection/   el menú (collection.exe): src/shell.cpp, y la instalación de discos y las actualizaciones
              (third_party/barthes-launcher, del Barthes Launcher, MIT)
hp1/ hp2/ hp3/ gof/ qwc/   cada port completo, con su historial (git subtree); cada uno se compila como explica su
              port/DEVELOPING.md
release.sh    compila los cinco juegos y la colección y empaqueta la release
```

Cada port se abre dentro de la ventana de la colección gracias a `RECOMP_EMBED_HWND` (`src/video/fb_present.c`).

## Hacer una release

En MSYS2 UCRT64, con el disco de cada juego en `<juego>/game/` (o una unión a donde lo tengas):

```
bash release.sh 0.1.0
```

Deja `release/HP-Collection-windows-PAL-0.1.0.zip` y su `.sha256`, que se suben a una release `v0.1.0`. Las releases se
compilan en un PC con los discos porque el código recompilado se genera a partir de ellos.

## Créditos y licencias

Los ports son de Barthes Recompiled y MiddleDucky (sobre xboxrecomp y SCDA-XBERecomp); sus licencias y avisos están en
cada carpeta (`LICENSE`, `NOTICE`, `LICENSES/`). La instalación de discos y las actualizaciones vienen del
[Barthes Launcher](https://github.com/Barthes-Recompiled/Barthes-Launcher) (MIT). El resto, MIT ([LICENSE](LICENSE)).
