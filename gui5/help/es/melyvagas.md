---
id: melyvagas
title: "Corte subsónico"
lang: es
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [corte subsónico, vinilo, retumbe, paso alto]
phrases: [ruido grave del tocadiscos, cortar notas muy graves, el cono del altavoz se mueve demasiado]
related: [mono-melyvagas, elso-szobameres, video-kesik]
checked: d8a8008b
source: 178668d72d1a
---

**En resumen:** el corte subsónico elimina sonidos demasiado graves para oírse, para que tus altavoces no trabajen en vano
con ellos.

## ¿Para qué sirve?
Los altavoces hacen un esfuerzo inútil con sonidos muy graves, apenas audibles, y eso puede perjudicar también los demás
sonidos. El corte subsónico los elimina.

## Cuándo usarlo
- Con **discos de vinilo**, si el altavoz de graves se mueve solo o se oye un retumbe.
- Con **altavoces pequeños**, para ahorrarles graves que de todos modos no pueden reproducir.

## Paso a paso
1. Abre la página [Sonido](ui:view.sound).
2. En la lista [Cadena DSP](ui:chain.title), activa la fila [Corte subsónico](ui:ctl.monoSubsonic). No necesitas el módulo
   [Mono](ui:mod.mono) para esto: las dos filas funcionan de forma independiente.
3. Abre la fila. Pon [Frecuencia de corte](ui:mono.subFreq) en 15 Hz para música o 25 Hz para vinilo.

Al desactivarlo, el programa recuerda la frecuencia y vuelve a usarla la próxima vez que lo actives. Después de una medición
de sala, también puede sugerir un valor para tus altavoces. No lo hace si la serie contiene algún punto medido con teléfono.

## ¿Qué vas a oír?
Idealmente nada, o como mucho unos graves más limpios.

## Errores frecuentes
- **Los graves quedaron finos.** Pusiste el corte subsónico demasiado alto. Vuelve a 15–25 Hz.
- **El sonido va con retraso respecto al vídeo.** Elegiste [Fase lineal (FIR)](ui:mono.modeFir). Para vídeo usa
  [IIR](ui:mono.modeIir), que no tiene retardo. La fila abierta muestra el retardo del modo en ejecución.

## Límites
- El corte subsónico se puede ajustar entre 10 y 60 Hz.
- No protege frente a cualquier sobrecarga: música demasiado fuerte puede dañar un altavoz igualmente.
