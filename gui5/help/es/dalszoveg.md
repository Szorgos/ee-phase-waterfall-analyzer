---
id: dalszoveg
title: "Letra con tu música"
lang: es
group: zene
order: 6
platforms: [linux, pi, windows, macos]
keywords: [letra, letras, LRC, karaoke, pantalla completa]
phrases: [cómo veo la letra, mostrar letra de la canción, archivo lrc, letra junto a la música, cantar, no aparece la letra]
related: [most-szol-jelut, zenelejatszas]
checked: f57a8158
source: 573708865922
---

**En resumen:** si la letra está junto a tu música o dentro del archivo de audio, el programa la muestra, y si tiene tiempos,
la desplaza al ritmo de la música.

## ¿Para qué sirve?
En la página [En reproducción](ui:nav.cover) puedes leer la letra de la pista actual junto a la carátula. La línea que está
sonando se resalta.

## Cuándo usarlo
Cuando tienes la letra de tu propia música o tus archivos la llevan en sus etiquetas. Muchos programas de descarga y edición
de etiquetas escriben la letra dentro del archivo.

## Pasos
1. Inicia una pista desde la página [Biblioteca](ui:view.library) y abre la página [En reproducción](ui:nav.cover).
2. Si la pista tiene letra, aparece un botón [Letra](ui:lyrics.title) debajo del título. Púlsalo.
3. Haz clic en una línea para escuchar la música desde ahí.
4. Desplázate para leer hacia delante o atrás. El botón [Volver a la línea actual](ui:lyrics.back) vuelve a alinear la letra
   con la música.
5. El botón [Pantalla completa](ui:analog.fullscreen.enter) llena toda la pantalla con la letra. La tecla Esc te devuelve.

## Añadir letra a una pista
Pon el archivo de letra en la misma carpeta que el archivo de audio y dale el mismo nombre con la extensión .lrc. Por
ejemplo, junto a «Tren del alba.flac» va «Tren del alba.lrc». El programa detecta el nuevo archivo la próxima vez que
empiece la pista.

LRC es un archivo de texto sencillo. Cada línea empieza con el instante en el que comienza, entre corchetes (minutos,
segundos, centésimas, por ejemplo **00:12.50**), seguido de la letra.

El programa también muestra letras sin tiempos desde un archivo .txt si su nombre coincide con el del audio. En ese caso no
se resalta ninguna línea.

## Problemas frecuentes
- **El botón no aparece.** El programa no encontró letra para esta pista. Comprueba que el nombre del archivo de letra
  coincida exactamente con el del audio, incluidas mayúsculas, minúsculas y tildes.
- **Las tildes y letras especiales salen mal.** Guarda el archivo de letra con codificación UTF-8.
- **La letra va adelantada o retrasada.** Añade una nueva línea arriba del archivo con esto entre corchetes: **offset:500**.
  La letra aparecerá esos milisegundos antes, o después con un número negativo.

## Límites
- El programa no descarga letras de internet.
- No hay letras para la música de otros programas ni para la radio por internet, porque el equipo no sabe qué archivo está
  sonando.
- Las pistas de una imagen SACD ISO no tienen letra. En archivos WAV y AIFF solo funciona un archivo de letra al lado, no la
  etiqueta interna.
- Los dispositivos Bluetooth pueden retrasar el sonido, así que la letra puede ir un poco adelantada.
