---
id: video-kesik
title: "El sonido va retrasado respecto al vídeo"
lang: es
group: kezdo
order: 7
platforms: [linux, pi, windows, macos]
keywords: [retardo, latencia, vídeo, sincronización, labios, navegador]
phrases: [vídeo desincronizado, el sonido llega tarde, no coinciden los labios, retardo en juegos, latencia de audio]
related: [torz-vagy-recseg, mashogy-szol]
checked: 15b7bf5
source: 901ee13c28d8
---

**En resumen:** un procesamiento de sonido más preciso lleva tiempo. Cambia a latencia baja para ver vídeos.

## ¿Por qué ocurre?
Algunos ajustes «miran hacia delante» en el sonido para trabajar con más precisión. Para ello tienen que esperar un poco. Con
música no importa porque no hay nada respecto a lo que retrasarse. Con vídeo, en cambio, el sonido puede quedar detrás de
los labios.

## Cuándo leer esto
Si el sonido llega más tarde que la imagen en películas, juegos o llamadas.

## Pasos
1. Abre la pestaña [Herramientas](ui:nav.tools) y pulsa [Abrir](ui:sq.openBtn) junto a [Calidad de sonido](ui:sq.title).
2. **En Windows y macOS:** en la fila [Límite de latencia en vivo](ui:sq.cap.title), el modo
   [Automático](ui:sq.cap.mode.auto) cambia solo a latencia baja para navegadores y reproductores de vídeo conocidos. Para
   otros programas elige [Siempre corto](ui:sq.cap.mode.short).
3. **En Linux y Raspberry Pi:** si el sonido llega tarde en un navegador, elige «Siempre corto».
4. Más abajo, en [Latencia](ui:sq.latencySection), comprueba el valor de [Ruta en vivo, total](ui:sq.path.total). Muestra
   cuánto se retrasa el sonido de otros programas; las partes aparecen debajo. **ms** son milésimas de segundo.
5. Reinicia el vídeo y fíjate en una cara que habla.

Para escuchar música puedes volver a cambiar aquí en cualquier momento.

## ¿Qué vas a oír?
El sonido se acerca a la imagen. Mientras tanto actúan filtros más cortos en vez de los largos de fase lineal. Dan forma al
tono de la misma manera, pero su tiempo difiere, así que el sonido puede cambiar ligeramente. Al cambiar puede bajar un
instante.

## Errores frecuentes
- **Escuchas música en el navegador (Windows, macOS).** El programa no distingue si es vídeo o música. Bajo la fila «Límite
  de latencia en vivo», pulsa «Lo uso para escuchar música» junto al navegador. La elección se recuerda.
- **Confiar en Automático en el navegador en Linux.** Allí solo reconoce reproductores de vídeo conocidos.
- **Usas auriculares Bluetooth.** Bluetooth tiene su propio retardo. Prueba con cable; si así va bien, la causa no es el
  programa.
- **El búfer es grande.** El **búfer** es una pequeña reserva de sonido que el equipo prepara por adelantado. En Linux y
  macOS, en la pestaña [Ajustes](ui:nav.settings) → [Salida de audio](ui:dev.tabOutput), pon
  [Tamaño del búfer](ui:ao.buffer) en [Automático](ui:ao.auto).

## Límites
- Ningún procesador de sonido trabaja completamente sin retardo, pero unas pocas milésimas de segundo no se notan.
- Unos 10 segundos después del vídeo, en un momento tranquilo, vuelve la calidad que elegiste.
- El modo «Todo el audio» tiene su propio retardo. Con vídeo también cambia a uno corto, pero queda alrededor de una décima
  de segundo.
- Si empieza un vídeo en el modo «Todo el audio» mientras suena música, al cambiar se saltan unos 0,7 segundos de sonido. Si
  antes había silencio, no notas nada.
- Si pulsas «Lo uso para escuchar música» mientras suena algo, se repiten más o menos los últimos 0,7 segundos.
- En macOS, reconocer la fuente de sonido requiere al menos la versión 14.2.
