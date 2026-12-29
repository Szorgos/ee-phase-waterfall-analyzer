---
id: eq-szuromodok
title: "Modos de filtro del EQ y Decramp"
lang: es
group: hangzas
order: 2
platforms: [linux, pi, windows, macos]
keywords: [IIR, FIR, FFT, SPM, decramp, fase, retardo]
phrases: [qué modo de eq es mejor, iir o fir, eq de fase lineal, pre-ringing]
related: [parametrikus-eq, video-kesik, torz-vagy-recseg]
checked: cad1727
source: 478dcc208306
---

**En resumen:** el programa puede calcular la misma curva de EQ de varias formas. La principal diferencia entre los modos es
el retardo.

## ¿Para qué sirve?
La curva de EQ indica **cuánto** debe cambiar el sonido. El modo de filtro es **cómo** lo calcula el programa.
- **IIR** – rápido, no retrasa el sonido. Los agudos y graves se desplazan ligeramente en el tiempo unos respecto a otros.
  Eso se llama cambio de fase y en la mayoría de la música no se nota.
- **FIR, FFT, SPM** – todos los sonidos mantienen su posición temporal entre sí (esto es **fase lineal**), pero todo el
  sonido llega más tarde. Los tres modos calculan distinto, pero su objetivo es el mismo. En los modos FIR y FFT, el ajuste
  [Bandas de graves:](ui:eq.lowBands) decide cómo se tratan los graves (ver abajo).

## Cuándo usarlo
- Para vídeo, juegos y llamadas: **IIR**.
- Para música: cualquiera. Si no quieres pensar en ello, elige un nivel de calidad de sonido y elegirá por ti.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Ecualizador](ui:mod.eq).
2. Elige en la lista [Modo de EQ:](ui:strip.eqMode) encima del gráfico.
3. Pon música que conozcas y mira también un vídeo. Si el sonido se retrasa respecto a la imagen, vuelve a **IIR**.

## Bandas de graves
Esta opción aparece solo en los modos FIR y FFT.
- [Preciso (recomendado)](ui:eq.lowBandsExact): las bandas estrechas de graves actúan exactamente en la cantidad que fijaste.
  La fase en los graves no es lineal. La corrección de sala está calculada para este ajuste.
- [Totalmente lineal](ui:eq.lowBandsLinear): la fase es lineal en todo el rango, pero las bandas estrechas de graves solo
  actúan parcialmente. La curva muestra lo que oyes de verdad.

## ¿Qué es Decramp?
En los modos IIR y FIR, la forma de las bandas puede deformarse ligeramente en los sonidos más agudos.
[Decramp:](ui:eq.decramp) (en el menú [Más ajustes](ui:eq.moreMenu)) reduce esto: el programa calcula internamente a una
frecuencia más fina. **x2** puede ser un buen comienzo. **x3** y **x4** son aún más finos, pero usan más potencia de
cálculo. En música con alta frecuencia de muestreo (176,4 kHz o más) el programa no lo usa porque allí no hace falta.

## ¿Qué vas a oír?
Por lo general nada, o muy poco. El tono viene de las bandas, no del modo. Al cambiar de modo, el sonido se silencia un
momento; no es un fallo.

## Errores frecuentes
- **El sonido empieza más tarde o va con retraso.** Es el precio de la fase lineal. A 48 kHz, **SPM** añade unos 85
  milisegundos, y **FIR** y **FFT** unos 128.
- **Un sonido débil justo antes de un golpe seco.** Con fase lineal, filtros muy pronunciados pueden provocar un ligero
  eco previo al sonido. Si te molesta, cambia a IIR o usa bandas más anchas.
- **El programa muestra un modo distinto al elegido.** En Linux y macOS el límite de latencia en vivo puede cambiar a un modo
  más corto para no retrasar el sonido de otros programas. Tu ajuste se conserva.

## Límites
- Deja el tipo de filtro de cada banda tal como lo fijó el perfil. Con otro valor, los mismos números pueden dar una curva
  distinta.
- La fase lineal no es «mejor calidad»; es otro compromiso.
