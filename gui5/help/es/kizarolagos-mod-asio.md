---
id: kizarolagos-mod-asio
title: "Modo exclusivo y ASIO"
lang: es
group: beallitasok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [exclusivo, WASAPI, ALSA, hog mode, ASIO, DAC]
phrases: [el navegador se quedó mudo, otros programas no tienen sonido, usar la tarjeta de sonido en exclusiva, saltar el mezclador del sistema]
related: [hangeszkoz-puffer, dsd, most-szol-jelut, nem-szol-semmi]
checked: 15b7bf5
source: a6bf38ae7db5
---

**En resumen:** el reproductor integrado usa la tarjeta de sonido directamente y en exclusiva, para que el sistema no toque
el sonido.

## ¿Para qué sirve?
Normalmente el equipo mezcla el sonido de todos los programas y puede convertir la música en el proceso. El modo exclusivo se
salta esto: el archivo suena a su propia frecuencia de muestreo.

## Cuándo usarlo
Con un DAC externo y tu propia música, cuando no necesitas sonido de otros programas. Para el uso diario no hace falta.

## Pasos
1. Elige el DAC en la pestaña [Ajustes](ui:nav.settings) → [Dispositivo](ui:dev.tabDevice).
2. Abre la pestaña [Reproductor](ui:dev.tabPlayer).
3. Activa el modo exclusivo. Su nombre varía según el sistema, pero empieza por «Modo exclusivo».
4. Inicia una pista y mira la ruta de señal: muestra si funcionó.

## ASIO (solo Windows)
**ASIO** es la ruta directa del fabricante del DAC hacia la tarjeta de sonido.
1. Instala el controlador desde la web del fabricante.
2. En la pestaña [Reproductor](ui:dev.tabPlayer), activa
   [Salida ASIO (mediante el controlador del fabricante del DAC)](ui:ao.asio).
3. Si hay varios, elige el tuyo en la lista [Controlador ASIO](ui:ao.asioDriver).

## ¿Qué vas a oír?
Por lo general ninguna diferencia. La ventaja es saber que nadie convierte el sonido por el camino.

## Errores frecuentes
- **El navegador se quedó mudo.** Va incluido en este modo: mientras el reproductor ocupa la tarjeta de sonido, ningún otro
  programa puede sonar por ella.
- **No arranca.** Otro programa está usando el dispositivo o este no admite la frecuencia del archivo. La música suena
  entonces de la forma habitual. En Windows, si así pudiera sonar más fuerte, queda en pausa; con ASIO siempre queda en
  pausa. El programa muestra el motivo y el botón de reproducción lo intenta de nuevo.
- **El control de volumen no hace nada.** En Windows, cambia [Volumen en modo exclusivo](ui:ao.exclVol) a
  [Digital (predeterminado)](ui:ao.exclVolDigital).

## Límites
- Solo afecta al reproductor integrado, no al navegador ni a otros programas.
- No merece la pena con un dispositivo Bluetooth, porque este comprime el sonido de todos modos.
- En Linux y macOS el cambio surte efecto a partir de la siguiente pista.
