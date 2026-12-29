---
id: loudness
title: "Loudness: sonido lleno a volumen bajo"
lang: es
group: hangzas
order: 6
platforms: [linux, pi, windows, macos]
keywords: [loudness, bajo, noche, graves, oído, volumen]
phrases: [sin graves a volumen bajo, escuchar bajito por la noche, suena fino cuando está bajo, escucha nocturna]
related: [bass-enhancer, preamp-tulvezerles, autogain]
checked: 15b7bf5
source: 8cada9618b14
---

**En resumen:** cuando escuchas bajito, devuelve los graves y agudos que tus oídos perciben menos bien.

## ¿Para qué sirve?
A volumen bajo, nuestros oídos no oyen todo por igual: los sonidos más graves y más agudos se apagan más que los medios. Por
eso la música suena fina cuando la bajas por la noche. Loudness baja el volumen quitando menos graves y agudos.

## Cuándo usarlo
- Por la noche o en la oficina, cuando escuchas a volumen bajo.
- Cuando la música suena bien fuerte pero queda plana al bajarla.

Desactívalo para escuchar fuerte, porque entonces no hay nada que compensar.

## Pasos
1. Pon música que conozcas y ajusta el volumen como te gusta cuando escuchas **fuerte**.
2. Abre la página [Sonido](ui:view.sound), elige el módulo [Loudness](ui:mod.loudness) y actívalo.
3. Ahora baja la música aquí, no en el amplificador: baja el deslizador [Nivel de volumen (Volume)](ui:ctl.loudVolume). Por
   la noche −20 dB puede ser un buen comienzo, pero ningún valor es obligatorio: que decidan tus oídos.
4. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original). Ambos suenan al mismo volumen, así que solo
   comparas el tono.

## Otros ajustes
- [Estándar (Standard)](ui:ctl.loudStd) – qué estudio auditivo usar para el cálculo. Puedes dejar el predeterminado.
- [Modo de funcionamiento (Mode)](ui:ctl.loudMode) – FFT es más preciso pero retrasa el sonido. Para vídeo usa
  [IIR (sin latencia)](ui:loud.modeIir).
- [Protección contra recorte (Hard-clipping)](ui:ctl.loudHclip) – recorta picos demasiado grandes. Solo hace falta si oyes
  distorsión.

## ¿Qué vas a oír?
Graves más llenos y agudos más claros, incluso a volumen bajo. Cuanto más bajes el deslizador, más fuerte es el efecto.

## Errores frecuentes
- **Lo activaste y no cambió nada.** [Nivel de volumen (Volume)](ui:ctl.loudVolume) probablemente sigue en 0 dB.
- **Retumba.** Bajaste el sonido en Loudness pero subiste el amplificador. Vuelve a bajar el amplificador.
- **Otra cosa también realza los graves.** Desactiva el botón «Loudness» del amplificador y el módulo
  [Bass Enhancer](ui:mod.bass).

## Límites
- El programa no sabe lo fuerte que suena realmente en tu sala. Por eso importa el paso 1.
- No sigue el volumen del sistema. Si bajas ese, el efecto no aumenta.
