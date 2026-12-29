---
id: hangeszkoz-puffer
title: "Dispositivo de sonido, búfer y frecuencia de muestreo"
lang: es
group: beallitasok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [salida, DAC, búfer, frecuencia de muestreo, cortes, chasquido]
phrases: [elegir otra tarjeta de sonido, dónde elijo los altavoces, la tarjeta de sonido no aparece, configurar la salida de audio]
related: [nem-szol-semmi, torz-vagy-recseg, kizarolagos-mod-asio, terhelesjelzo]
checked: 15b7bf5
source: 324914e72a21
---

**En resumen:** aquí eliges dónde suena el audio y qué cambiar si se entrecorta o va con retraso.

## ¿Para qué sirve?
El **búfer** es una pequeña reserva de sonido que el equipo prepara por adelantado. Con un búfer grande la música no se
corta, pero reacciona más tarde. La **frecuencia de muestreo** indica cuántas veces por segundo describe el archivo el
sonido.

## Cuándo usarlo
Cambia de dispositivo si el sonido no sale por donde quieres. Toca el resto solo si hay algún problema: el ajuste automático
va bien en la mayoría de los equipos.

## Pasos
1. Abre la pestaña [Ajustes](ui:nav.settings) → [Dispositivo](ui:dev.tabDevice).
2. Elige el dispositivo en la lista [Dispositivo de salida (DAC)](ui:sink.label).
   [Predeterminado del sistema](ui:sink.systemDefault) sigue siempre lo que hayas elegido en tu equipo.
3. Para el resto, abre la pestaña [Salida de audio](ui:dev.tabOutput).
4. Si el sonido se entrecorta, sube [Tamaño del búfer](ui:ao.buffer) un paso. Si va retrasado con un vídeo, bájalo.
5. En Linux, en la fila [Frecuencia de muestreo](ui:ao.rate), puedes elegir [Seguir la fuente](ui:ao.rateFollow). Cada
   archivo suena entonces a su propia frecuencia, si el DAC la admite.

En Linux hay otro interruptor útil: [Mantener la tarjeta de sonido activa](ui:ao.keepAwake). Ayuda si tu tarjeta hace
chasquidos o se traga el principio de las pistas.

## ¿Qué vas a oír?
Con un buen ajuste nada, solo música sin cortes. Puede haber una breve pausa al cambiar de dispositivo o de frecuencia.

## Errores frecuentes
- **El búfer es demasiado pequeño.** El sonido chisporrotea y se corta. Vuelve a poner [Automático](ui:ao.auto).
- **Fijas la frecuencia de muestreo más alta.** Eso no hace que suene mejor; el equipo solo trabaja más.
- **No ves el dispositivo.** Enciéndelo, vuélvelo a conectar y comprueba que aparezca en los ajustes de sonido del sistema.

## Límites
- El búfer se puede ajustar en Linux, Raspberry Pi y macOS. En Windows lo gestiona el sistema.
- Elegir la frecuencia de muestreo y mantener la tarjeta activa solo están disponibles en Linux y Raspberry Pi.
- Con Bluetooth, la mayor parte del retardo viene de la propia conexión y este búfer apenas ayuda.
