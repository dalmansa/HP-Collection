Harry Potter: La Colección
==========================

Un solo programa para los Harry Potter de Xbox recompilados para PC (Barthes Recompiled): La Piedra
Filosofal, La Cámara Secreta, El Prisionero de Azkaban, El Cáliz de Fuego y Quidditch Copa del Mundo. Cada juego se abre dentro de la misma
ventana, y al salir de él vuelves al menú.

Necesitas tus propios discos. Aquí no hay nada de los juegos.

Primera vez
-----------
1. Descomprime el zip en una carpeta propia, por ejemplo C:\Juegos\HP Colección.
2. Abre collection.exe.
3. Te pedirá la carpeta donde guardas las imágenes de tus discos (.iso). La colección reconoce cada juego y
   extrae su disco en games\<juego>\game. Esta versión es para discos PAL (Europa).
4. Elige un juego y pulsa A.

Mandos
------
A (o Start)     Jugar, o añadir su disco si le falta
X               Elegir el disco de ese juego (.iso, .xiso o el default.xbe de un disco ya extraído)
View            (dos cuadraditos; Back en mandos antiguos) Buscar discos en una carpeta
B               Cancelar lo que está en marcha / Salir
View + Menu     Mantener 1,5 segundos durante la partida: volver a la colección

Con teclado: flechas, Intro, Esc, X y Tab.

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
Hay una sola versión para todo. Al abrirse, la colección mira en GitHub si hay una nueva; si la hay, te lo pregunta
y se actualiza entera, todos los juegos incluidos. Nunca se tocan tus discos, partidas ni ajustes.

Un juego de otra carpeta (folder=) solo se abre dentro de la ventana de la colección si su versión incluye la
"ventana hija" (RECOMP_EMBED_HWND); si no, se abre en su propia ventana y al cerrarla vuelves igualmente al menú.

Requisitos: Windows 10 (1809) o posterior, 64 bits, y una tarjeta gráfica con DirectX 12 para los juegos.

Licencias en licenses\. La instalación, extracción de discos y actualización vienen del Barthes Launcher (MIT).
