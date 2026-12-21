# Legionario romano en el zoom de terreno

El paquete opcional corresponde a RHastatus. La fuente aportada es una reconstrucción FSRCNN a escala 4×. El lienzo de origen de cada fotograma mide 150 × 150 y el PNG mide 600 × 600. El juego conserva la geometría, los tiempos, los sonidos, la selección y la visibilidad de la unidad.

## Cobertura comprobada

| Animación | Fotogramas por dirección | Cuerpo | Sombra |
|---|---:|---:|---:|
| DEATH | 20 | 160 | 160 |
| FIGHT | 14 | 112 | 112 |
| IDLE | 8 | 64 | 64 |
| TAUNT | 10 | 80 | 80 |
| TRANSITION | 6 | 48 | 48 |
| WALK | 15 | 120 | 120 |
| Total en ocho direcciones | 73 | 584 | 584 |

Cada celda usa la fila del fotograma y la columna de la dirección en la hoja nativa. El empaquetador lee los rectángulos y desplazamientos de las doce hojas de RHastatus en Units.pak. Recupera los píxeles desde rle.mmp y comprueba la máscara del PNG. Conserva los índices de equipo de 0 a 63 y busca los materiales en el resto de la paleta. La sombra usa su propio canal de opacidad.

## Preparación

Extrae el ZIP en una carpeta de trabajo. Desde la raíz del proyecto, con Node.js que incluya zlib.crc32, ejecuta el siguiente comando. El último argumento debe señalar un archivo nuevo.

~~~text
node tools/pack-legionary.js "<carpeta de gbr.exe>" "<carpeta con manifest.json y RHastatus>" "<destino>/RHastatus-x4.irhd"
~~~

Con el juego cerrado, coloca el archivo generado dentro de la carpeta imperivm-resurrected junto al juego y usa una DLL compilada con soporte IRHD0001. Para desactivarlo basta con cambiar la extensión y reiniciar.

El lector coteja la huella de los datos RLE, su longitud, dimensiones y formato. Comprueba el CRC de cada fotograma al cargarlo. La imagen nativa comparte espacio con su versión densa y ambas se descartan juntas al reciclar la página. Si falta el paquete, falla una comprobación o la versión densa no cabe en el atlas, se conserva la imagen nativa. El mapa estratégico y el terreno a 1× o menos utilizan siempre la versión nativa.

En primer plano el programa gráfico resuelve la paleta antes de interpolar el color y el alfa. Con la cámara a 2× y la pantalla a escala 1, cada píxel interior de salida combina cuatro muestras de la fuente 4×. El tope de acercamiento de la cámara sigue en 2×.

## Verificación de la prueba AFF1E371

Se comprobaron los 1.168 registros con los datos nativos y 2.005.931 posiciones de máscara. La prueba Direct3D 11 WARP a 2× usó los datos HD y una paleta de control. Hubo 8.023.724 pares de píxeles comprobados sin discrepancias fuera de tolerancia, incluidos 89 casos forzados de retorno al dibujo normal. La integración está instalada y validada fuera de partida. Quedan por observar el aspecto y el rendimiento en una partida real de Steam.

| Archivo | SHA-256 |
|---|---|
| Imperivm-Legionario-Romano-HD-x4.zip | 8e9934cbac752093c3b5a83cfd049ec4db96bacb9b6fa1786e570a98c17b01dc |
| Units.pak | 0b684f0666a639d74cc7d55b6c2e48fce37288dde0e58d35e57581a86806377e |
| rle.mmp | 99fc5d2b2dfe4cbadb6f7ca8456c64d444aa12c8f95f74a7767da4cac38fdc99 |
| RHastatus-x4.irhd | 86ffabc8e9fc15de6165365364bf7b4b9ddf2c4baeb0edfc8ff61a372e813d1c |
| winmm.dll | aff1e371cdb8073242b484aa9a86dc3685b99be9cc39d92c36c655e21120a7f9 |
