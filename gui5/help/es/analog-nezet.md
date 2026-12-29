---
id: analog-nezet
title: "Vista analógica: magnetófono, giradiscos y vúmetros"
lang: es
group: hangzas
order: 20
platforms: [linux, pi, windows, macos]
keywords: [analógico, VU, vúmetro, aguja, magnetófono, giradiscos, LED, pico]
phrases: [aspecto hi-fi antiguo, carretes de cinta, medidor de aguja, imagen de tocadiscos]
related: [vizeses, limiter, preamp-tulvezerles]
checked: 15b7bf5
source: 51788813f3d4
---

**En resumen:** imágenes de equipos hi-fi antiguos que se mueven con la música real.

## ¿Para qué sirve?
Es sobre todo visual, pero los medidores muestran un valor real: el nivel de ambos lados. Un **vúmetro** es el medidor de
aguja de los amplificadores antiguos; muestra el nivel medio, tal como lo perciben tus oídos, no el pico momentáneo.

## Cuándo usarlo
Si quieres una imagen bonita mientras escuchas o ver rápidamente si suenan ambos lados.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige arriba la vista [Analógico](ui:analog.tab).
2. Elige un equipo: [Magnetófono](ui:analog.machine.reel), [Giradiscos](ui:analog.machine.tt),
   [Vúmetro](ui:analog.machine.vu) o [Barra LED](ui:analog.machine.led).
3. Elige un aspecto, por ejemplo [Metal](ui:analog.style.metal), [Madera](ui:analog.style.wood) o
   [Foto – en vivo](ui:analog.style.photo). La barra LED solo tiene un aspecto.
4. Pon algo de música.

## ¿Qué significan los indicadores?
- **La aguja está en la zona roja:** la música suena fuerte de media. No es un fallo ni distorsión.
- **Luz [Pico](ui:analog.peak):** la señal se acercó por un momento al límite superior. Si parpadea a menudo, baja los
  realces en el EQ.
- **[CLIP](ui:analog.clipOn) en la barra LED:** la señal llegó al límite, así que puede haber distorsión. El botón
  [Restablecer pico](ui:analog.resetPeak) borra el aviso.
- **–18, –14, –12:** la sensibilidad del vúmetro. Si la aguja está siempre en rojo, elige –12. Si apenas se mueve, –18.

## ¿Qué vas a oír?
Nada. La vista no toca el sonido y no añade un sonido «analógico».

## Errores frecuentes
- **Ambos carretes tienen el mismo tamaño o el brazo se queda en medio.** El programa no sabe en qué punto va la pista. Con
  la radio siempre es así.
- **La aguja no sigue al control de volumen.** No debe hacerlo: mide la señal de la música, sin el volumen del sistema ni del
  amplificador.
- **No gira nada.** No está sonando música o has pedido menos movimiento en tu sistema.

## Límites
- La aguja y la luz muestran la señal de salida, no lo fuerte que suena en la sala.
- No es un instrumento calibrado para ajustar niveles de grabación.
