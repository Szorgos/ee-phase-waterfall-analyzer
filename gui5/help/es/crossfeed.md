---
id: crossfeed
title: "Crossfeed: un espacio más natural en auriculares"
lang: es
group: hangzas
order: 8
platforms: [linux, pi, windows, macos]
keywords: [crossfeed, auriculares, estéreo, fatiga, espacio]
phrases: [los auriculares me cansan, oídos cansados, sonido dentro de la cabeza, estéreo demasiado abierto en auriculares, sensación de altavoces en auriculares]
related: [kesz-profil-fejhallgatohoz, stereo-tools, eredeti-feldolgozott]
checked: 15b7bf5
source: f569dc825957
---

**En resumen:** en auriculares, envía un poco del sonido del lado izquierdo al oído derecho y al revés, igual que ocurre con
altavoces.

## ¿Para qué sirve?
Con altavoces, ambos oídos escuchan ambos altavoces. Con auriculares no: el sonido izquierdo llega solo al oído izquierdo y
el derecho solo al derecho. Así la música puede parecer sonar dentro de tu cabeza y resultar cansada. Crossfeed suaviza esto.

## Cuándo usarlo
- Con auriculares e intraurales.
- Sobre todo con grabaciones estéreo antiguas donde un instrumento suena entero en un solo lado.

**Desactívalo con altavoces.** Ahí esta mezcla ocurre sola en la sala y el módulo solo emborronaría el espacio.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Crossfeed](ui:mod.crossfeed).
2. Actívalo.
3. Elige uno de los tres preajustes. El valor en dB de los botones indica la intensidad: 3,5 dB es el más suave
   ([Estudio de campo cercano (600 Hz / 3,5 dB)](ui:cf.studio)), 4,5 dB es medio y 9,5 dB es el más fuerte.
4. Escucha una o dos pistas antes de decidir. Si antes habías puesto tus propios valores, pulsar de nuevo el botón activo los
   trae de vuelta.

Si prefieres tus propios valores, [Nivel de crossfeed (Feed Level)](ui:ctl.cfFeed) ajusta cuánto sonido cruza al otro lado.
[Frecuencia de corte (Cutoff)](ui:ctl.cfFcut) fija hasta qué altura pueden cruzar los sonidos.

## ¿Qué vas a oír?
Los instrumentos de los extremos se acercan hacia el centro y el sonido queda más unido. El efecto es sutil: al principio
quizá solo notes que escuchar cansa menos.

## Errores frecuentes
- **El espacio parece más estrecho.** Ese es el objetivo, pero puede ser demasiado. Elige el preajuste más suave.
- **No notas diferencia.** Prueba una grabación antigua donde la voz o la guitarra suenen en un solo lado.
- **Se quedó activado con altavoces.** Los perfiles no guardan el ajuste de Crossfeed, así que tienes que activarlo y
  desactivarlo a mano.

## Límites
- No convierte unos auriculares en altavoces reales; la música puede seguir sin parecer venir de delante.
- En una grabación de un canal (mono) no hay nada que mezclar, porque ambos lados son iguales.
