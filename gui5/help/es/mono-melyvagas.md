---
id: mono-melyvagas
title: "Graves en mono"
lang: es
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [mono, graves, subwoofer, vinilo]
phrases: [subwoofer en mono, mismos graves en ambos lados]
related: [melyvagas, elso-szobameres, bass-enhancer, video-kesik]
checked: d8a8008b
source: 6b16feea1520
---

**En resumen:** la mezcla mono hace que los graves sean iguales en ambos lados.

## ¿Para qué sirve?
Tus oídos apenas distinguen de dónde vienen los sonidos más graves. Si los graves difieren entre ambos lados, los dos
altavoces se cancelan parcialmente entre sí. La mezcla mono da a ambos lados los mismos graves.

Quitar sonidos demasiado graves para oírse es una fila aparte en la lista: [Corte subsónico](ui:ctl.monoSubsonic).

## Cuándo usarlo
Úsalo si los graves suenan débiles o imprecisos donde te sientas.

## Paso a paso
1. Abre la página [Sonido](ui:view.sound) y activa el módulo [Mono](ui:mod.mono).
2. Entre los preajustes, elige [Escuchar música](ui:mono.presetMusic) o [Vinilo](ui:mono.presetVinyl).
3. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original). Mientras suena Original, el corte subsónico
   también se omite.

Si quieres un valor propio, [Corte mono](ui:ctl.monoFreq) fija hasta qué altura se mezclan los sonidos. Lo habitual es
80–120 Hz.

## ¿Qué vas a oír?
Los graves pueden sonar más firmes. Si los graves de la grabación ya están en el centro, no hay diferencia.

## Errores frecuentes
- **El espacio se volvió más estrecho.** El corte mono es demasiado alto. Ponlo por debajo de 100 Hz.
- **El sonido va con retraso respecto al vídeo.** Elegiste [Fase lineal (FIR)](ui:mono.modeFir). Para vídeo usa
  [IIR](ui:mono.modeIir), que no tiene retardo.
