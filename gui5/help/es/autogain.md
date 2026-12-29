---
id: autogain
title: "Autogain: volumen uniforme"
lang: es
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [volumen, nivelación, LUFS, película, anuncios, ReplayGain]
phrases: [el volumen sube y baja, los anuncios suenan mucho más fuerte, igualar el volumen de todo, diálogos bajos explosiones fuertes]
related: [loudness, limiter, preamp-tulvezerles]
checked: 15b7bf5
source: f50d833245c7
---

**En resumen:** sube despacio las partes suaves y baja las fuertes, para que no tengas que andar tocando el volumen.

## ¿Para qué sirve?
Una pista apenas se oye y la siguiente grita. Autogain comprueba continuamente cuán fuerte parece el sonido y lo lleva hacia
un nivel que tú eliges. Trabaja despacio para que no notes saltos.

## Cuándo usarlo
- Para listas mezcladas, radio y vídeos.
- Para música de fondo, cuando no quieres pensar en el volumen.

**Desactívalo para música clásica y álbumes completos.** Ahí la diferencia entre suave y fuerte forma parte de la música.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Autogain](ui:mod.autogain) y actívalo.
2. El valor predeterminado de [Sonoridad objetivo](ui:agc.target) es −18; puede ser un buen comienzo. La unidad es **LUFS**:
   indica cuán fuerte parece algo al oído. Un número más cercano a cero es más fuerte.
3. [Corrección máxima](ui:agc.maxGain) fija cuánto puede cambiar el programa el nivel como máximo. El valor predeterminado es
   6 dB.
4. Pon una pista suave y luego una fuerte. Si la diferencia sigue siendo grande, sube la corrección máxima.

## ¿Qué vas a oír?
El volumen de las pistas se acerca entre sí. El cambio tarda unos segundos; no es instantáneo.

## Errores frecuentes
- **El ruido sube en las partes silenciosas.** El programa también sube los pasajes suaves. Baja la corrección máxima.
- **Todo suena más bajo.** La mayor parte de la música moderna está más fuerte que el objetivo, así que el programa la baja.
  Sube el volumen.
- **Es demasiado lento para un anuncio repentino.** No está pensado para eso: cambia el nivel alrededor de 1 dB por segundo.

## Límites
- No amplifica el silencio completo.
- Para tu propia música puede ir mejor [ReplayGain](ui:ao.replayGain); está en [Ajustes](ui:nav.settings) →
  [Reproductor](ui:dev.tabPlayer). Ajusta el nivel una vez por pista o álbum y no lo toca durante la pista. No uses ambos a
  la vez.
