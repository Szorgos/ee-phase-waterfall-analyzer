---
id: limiter
title: "Limitador: protección contra picos"
lang: es
group: hangzas
order: 13
platforms: [linux, pi, windows, macos]
keywords: [limitador, limiter, pico, distorsión, True Peak, protección]
phrases: [picos demasiado altos, distorsiona en partes fuertes, proteger mis altavoces, indicador de recorte]
related: [preamp-tulvezerles, torz-vagy-recseg, bass-enhancer]
checked: 15b7bf5
source: 86c13443b472
---

**En resumen:** si el sonido fuera demasiado grande por un instante, el Limitador lo baja rápido para que no distorsione.

## ¿Para qué sirve?
El sonido digital tiene un límite superior. Todo lo que pase de ahí se recorta con un chasquido. El Limitador mira un poco
hacia delante, baja suavemente el nivel antes del pico y luego suelta. Funciona como una **red de seguridad**.

## Cuándo usarlo
- Si realzas algo con el EQ, [Bass Enhancer](ui:mod.bass) u otro módulo.
- Si las partes fuertes distorsionan.

Muchas veces ni siquiera lo activas tú: cuando el programa baja el Preamp por un realce, activa también el Limitador.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Limitador](ui:mod.limiter) y actívalo.
2. Deja el resto en sus valores predeterminados. [Umbral](ui:ctl.limThreshold) es −1 dB: mantiene los picos por debajo.
3. Pon música fuerte y mira el medidor de reducción. Si se mueve poco y rara vez, todo está bien.
4. Si trabaja todo el tiempo, no toques el Limitador; baja en cambio el realce o el Preamp.

## Otros ajustes
- [Sobremuestreo](ui:ctl.limOvs) – el valor predeterminado **True Peak** vigila también los picos que solo aparecerían en el
  DAC, entre dos muestras. El **DAC** es la pieza que convierte los datos en una señal que puedes oír.
- [Anticipación (Lookahead)](ui:ctl.limLookahead) – cuánto mira hacia delante. El sonido se retrasa la misma cantidad; por
  defecto son 5 ms, que no notarás.
- [Ataque](ui:ctl.limAttack) y [Liberación](ui:ctl.limRelease) – cuán rápido actúa y suelta.
- [ALR (regulación automática de nivel)](ui:ctl.limAlr) – frena también pasajes largos y fuertes. Desactivado por defecto.
- **Gain Boost** – sube la música hasta el umbral. Suena más fuerte pero más plana; déjalo desactivado.

## ¿Qué vas a oír?
Con buenos ajustes, nada. Si trabaja mucho, la música queda más plana o su volumen «respira» con los golpes de batería.

## Errores frecuentes
- **Usar el Limitador para dar más volumen.** Le quita vida a la música. Usa el amplificador para el volumen.
- **La distorsión sigue ahí.** Puede que distorsione la propia grabación o el altavoz. Baja el amplificador y escucha de
  nuevo.

## Límites
- No protege tus oídos: los altavoces pueden seguir sonando a un volumen peligroso.
- A frecuencias de muestreo de 176,4 kHz o superiores no comprueba aparte los picos entre dos muestras.
