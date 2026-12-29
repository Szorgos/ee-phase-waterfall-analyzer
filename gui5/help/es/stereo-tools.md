---
id: stereo-tools
title: "Stereo Tools: ajustar la imagen estéreo"
lang: es
group: hangzas
order: 9
platforms: [linux, pi, windows, macos]
keywords: [estéreo, anchura, balance, mono, centro, lateral]
phrases: [sonido más amplio, balance, quitar al cantante, efecto envolvente]
related: [crossfeed, csatornak-dither, mono-melyvagas]
checked: 15b7bf5
source: 464e290018e8
---

**En resumen:** puedes hacer el espacio más ancho o más estrecho, y ajustar el balance entre ambos lados.

## ¿Para qué sirve?
El sonido estéreo tiene un **centro** (lo que es igual en ambos lados, normalmente la voz) y un **lateral** (donde ambos
lados difieren, como el sonido de la sala). Este módulo puede ajustar ambos por separado.

## Cuándo usarlo
- Si la música suena demasiado estrecha o demasiado abierta.
- Si la voz se pierde detrás de los instrumentos.
- Si un lado suena más fuerte que el otro.

La mayoría de la gente no lo necesita. Tiene casi veinte ajustes, pero suelen bastar uno o dos.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Stereo Tools](ui:mod.stereo) y actívalo.
2. Para el espacio, mueve el deslizador [Base estéreo (Stereo base)](ui:ctl.stStereoBase). 0 es el original, a la izquierda
   es más estrecho y a la derecha más ancho. 0,1–0,2 puede ser un buen comienzo.
3. Para sacar adelante la voz, sube [Nivel central (Mid level)](ui:ctl.stMlev); 1–2 dB puede ser un buen comienzo.
4. Si un lado suena más fuerte, ayuda [Balance de salida (Balance out)](ui:ctl.stBalanceOut).
5. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

## Otros ajustes
- [Nivel lateral (Side level)](ui:ctl.stSlev) – cuán fuertes suenan la sala y los instrumentos en los extremos.
- [Invertir fase izquierda (Phase L)](ui:ctl.stPhasel) y su pareja – invierte la señal de un lado. Lo necesitas si un altavoz
  está cableado al revés. Arreglar el cable es mejor.
- [Recorte suave (Softclip)](ui:ctl.stSoftclip) – redondea picos demasiado grandes. Colorea el sonido a propósito; no es
  protección.
- [Modo de canal (Mode)](ui:ctl.stMode) – para grabaciones especiales. Déjalo en el primer valor.
- **Dry** y **Wet** – mezcla entre el sonido original y el modificado.

## ¿Qué vas a oír?
Ensanchar separa más los instrumentos; estrechar los acerca. El tono apenas cambia.

## Errores frecuentes
- **El centro del sonido queda vacío o extraño.** Lo hiciste demasiado ancho. Vuelve hacia 0.
- **Desaparecieron los graves.** Probablemente esté invertida la fase de un lado. Desactiva ambas.
- **Cambiaste algo y no sabes qué.** Desactiva el módulo: oyes el original al instante.

## Límites
- No puede convertir una grabación mono en estéreo.
- Si un lado suena más fuerte porque te sientas más cerca de él, el módulo [Canales](ui:os.tab) es mejor solución.
