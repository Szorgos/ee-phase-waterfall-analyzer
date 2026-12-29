---
id: csatornak-dither
title: "Canales y dither"
lang: es
group: hangzas
order: 14
platforms: [linux, pi, windows, macos]
keywords: [izquierda, derecha, retardo, posición de escucha, polaridad, dither, profundidad de bits]
phrases: [un lado suena más fuerte, el sonido sale solo por la izquierda, la voz no está centrada, me siento descentrado]
related: [stereo-tools, elso-szobameres, eredeti-feldolgozott]
checked: cad1727
source: 42789e752ecb
---

**En resumen:** si no te sientas justo en medio de tus altavoces, aquí puedes volver a centrar el sonido.

## ¿Para qué sirve?
Este módulo contiene dos cosas.
- **Canales:** si te sientas más cerca de un altavoz, su sonido te llega antes y más fuerte, y la voz se desplaza hacia ese
  lado. Si retrasas un poco el altavoz más cercano y le bajas el nivel, la imagen vuelve al centro.
- **Dither:** ruido muy suave e intencionado que oculta los errores de redondeo del cálculo.

## Cuándo usarlo
- Usa los canales con altavoces si tu asiento no está centrado. Con auriculares no hacen falta.
- Usa dither si utilizas el EQ u otro módulo. Es opcional y la diferencia es muy pequeña.

## Centrar el sonido
1. Usa una cinta métrica para medir la distancia desde tus oídos hasta cada altavoz.
2. Resta una de otra. Divide la diferencia en centímetros por 34,3. Ese es el número de milisegundos (ms) que necesitas. Por
   ejemplo, 34 cm de diferencia son aproximadamente 1 ms.
3. Abre la página [Sonido](ui:view.sound), elige el módulo [Canales](ui:os.tab) y actívalo.
4. En el lado del altavoz **más cercano**, introduce el [Retardo](ui:ctl.osDelay).
5. En el mismo lado, baja el [Nivel](ui:ctl.osGain) hasta que la voz venga del centro. 1–2 dB puede ser un buen comienzo.

## Ajustar el dither
1. Deja [Profundidad de bits de la tarjeta de sonido](ui:ctl.osBits) en 24 si no la sabes. La **profundidad de bits** indica
   cuán finos son los pasos con los que la tarjeta recibe el sonido.
2. Pon [Dither](ui:ctl.osDither) en [TPDF](ui:os.ditherTpdf). Para una tarjeta de 16 bits es mejor
   [Con modelado de ruido](ui:os.ditherShaped).

## ¿Qué vas a oír?
Con el retardo correcto, la voz viene justo de frente. A volumen normal probablemente no oigas el dither.

## Errores frecuentes
- **El sonido se va aún más a un lado.** Retrasaste el altavoz más lejano. Intercámbialos.
- **El sonido es fino y hueco.** Activaste [Polaridad invertida](ui:ctl.osInvert) en un lado. Esto solo hace falta si el
  cable de un altavoz está conectado al revés.

## Límites
- El ajuste sirve solo para un asiento. Para quien esté al lado puede sonar peor.
- Si ningún módulo cambia el sonido, el dither no se ejecuta por sí solo.
- El nivel de calidad de sonido «Mejor» activa este módulo solo, con dither con modelado de ruido, pero únicamente si aquí no
  hay ningún nivel, polaridad ni retardo ajustados.
