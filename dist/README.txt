Harry Potter: La Colección
==========================

Un solo programa para los cuatro Harry Potter de Xbox recompilados para PC (Barthes Recompiled): La Piedra
Filosofal, La Cámara Secreta, El Prisionero de Azkaban y El Cáliz de Fuego. Cada juego se abre dentro de la misma
ventana, y al salir de él vuelves al menú.

Necesitas tus propios discos. Aquí no hay nada de los juegos.

Primera vez
-----------
1. Descomprime el zip en una carpeta propia, por ejemplo C:\Juegos\HP Colección.
2. Abre collection.exe.
3. Te pedirá la carpeta donde guardas las imágenes de tus discos (.iso). La colección reconoce cada juego,
   extrae el disco en games\<juego>\game y descarga su versión desde GitHub.
4. Elige un juego y pulsa A.

Mandos
------
A (o Start)     Jugar / Instalar / Añadir disco, según lo que le falte al juego
X               Elegir el disco de ese juego (.iso, .xiso o el default.xbe de un disco ya extraído)
Y               Instalar la versión nueva cuando hay una
Back            Buscar discos en una carpeta
B               Cancelar lo que está en marcha / Salir
Back + Start    Mantener 1,5 segundos durante la partida: volver a la colección

Con teclado: flechas, Intro, Esc, X, Y y Tab.

Carpetas
--------
collection.exe
collection.ini        lo que eliges (carpetas de cada juego, avisos)
games\hp1\            La Piedra Filosofal: hpps.exe, saves\, game\ (tu disco)
games\hp2\            La Cámara Secreta: hpcos.exe, ...
games\hp3\            El Prisionero de Azkaban: hppoa.exe, ...
games\gof\            El Cáliz de Fuego: hppoa.exe, ...

Las partidas y ajustes de cada juego quedan en su carpeta. Si ya tienes un juego instalado en otro sitio (por
ejemplo con el Barthes Launcher), pon su carpeta en collection.ini:

    [hp1]
    folder=C:\Juegos\BarthesLauncher\games\hp1

Actualizaciones
---------------
Cada juego se actualiza desde las releases de su repositorio en GitHub (release_project= en su sección cambia de
dónde). La colección se actualiza a sí misma desde [collection] release_project=, cuando lo hay. Nunca se tocan
tus discos, partidas ni ajustes.

Un juego solo se abre dentro de la ventana de la colección si su versión incluye la "ventana hija"
(RECOMP_EMBED_HWND). Las que no la tienen se abren en su propia ventana, y al cerrarlas vuelves igualmente al menú.

Requisitos: Windows 10 (1809) o posterior, 64 bits, y una tarjeta gráfica con DirectX 12 para los juegos.

Licencias en licenses\. La instalación, extracción de discos y actualización vienen del Barthes Launcher (MIT).
