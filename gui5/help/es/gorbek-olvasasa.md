---
id: gorbek-olvasasa
title: "Cómo leer las curvas de medición"
lang: es
group: meres
order: 1
platforms: [linux, pi, windows, macos]
keywords: [medición, curva, respuesta en frecuencia, fase, cascada, espectrograma, resonancia, zumbido, caída]
phrases: [qué significa la curva, no entiendo la medición, es bueno mi resultado, leer el gráfico después de medir]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, mikrofon-kalibracio, zaj-zenges, lecsenges-ajanlas, grafikon-tartomany]
checked: 15b7bf5
source: 541ce1a7ecdd
---

**En resumen:** la respuesta en frecuencia responde a la mayoría de las preguntas; las demás vistas muestran cuándo llega un
sonido y cuánto dura.

## ¿Para qué sirve?
Tras medir, el programa dibuja varias curvas a partir de la misma grabación. Cada una responde una pregunta distinta: qué
sonido está fuerte, cuál llega tarde y qué resuena demasiado tiempo en la sala.

## Cuándo usarlo
Después de una medición de sala, si quieres entender por qué recibiste esa corrección o dónde colocar el altavoz.

## Las vistas
- [Respuesta en frecuencia](ui:meas.view.response) – cuán fuerte suena cada nota. Graves a la izquierda, agudos a la derecha.
  Es la más importante.
- [Fase](ui:meas.view.phase) y [Retardo de grupo](ui:meas.view.group_delay) – qué sonido llega más tarde a tus oídos.
- [Con ventana (FDW)](ui:meas.view.fdw) – lo mismo sin la mayoría de reflexiones: muestra más el altavoz que la sala.
- [Energía–tiempo](ui:meas.view.etc) – los picos son reflexiones. Cuanto más a la derecha, más tarde llegan.
- [Respuesta al escalón](ui:meas.view.step) – cómo sigue el altavoz a un sonido repentino.
- [Espectrograma](ui:meas.view.spectrogram) – donde el color dura mucho, ese sonido retumba mucho tiempo en la sala.
- [Cascada](ui:meas.view.csd) – donde queda una cresta larga, ese sonido retumba mucho tiempo en la sala. Arrastra la imagen
  para girarla.
- [Ruido o resonancia](ui:meas.view.noise) – qué viene de la sala y qué es un ruido constante, como el zumbido de red.
- [Espectrograma](ui:meas.view.spectrogram) – tiempo y altura en una sola imagen: qué resuena mucho y qué es ruido.
- [Ruido o resonancia](ui:meas.view.noise) – una lista de las notas que resuenan y los ruidos constantes.
- [Tiempos de reverberación](ui:meas.view.acoustics) – cuánto tarda el sonido en apagarse, banda por banda. Encima,
  [Caída recomendada](ui:decay.title) indica si la sala es seca, agradable o con eco.

## ¿Cuánta caída es buena?
En casa se recomienda una media entre 0,2 y 0,5 segundos. Ni una sala apagada ni una con eco son buenas. El artículo
**¿Cuánta caída es buena?** explica por qué y de dónde salen los números.

## Pasos
1. En la página [Herramientas](ui:nav.tools), pulsa [Abrir medición](ui:meas.cardOpen).
2. Elige arriba la página [Análisis](ui:meas.page.analysis) y luego una vista sobre el gráfico. Empieza por
   [Respuesta en frecuencia](ui:meas.view.response). [Espectrograma](ui:meas.view.spectrogram),
   [Cascada](ui:meas.view.csd), [Ruido o resonancia](ui:meas.view.noise) y
   [Tiempos de reverberación](ui:meas.view.acoustics) están en la página [Caída](ui:meas.page.decay).
3. Mira los **graves**, por debajo de 300 Hz. Un bulto ancho es un sonido retumbón; un valle profundo, uno que falta.
4. Mueve el cursor a un punto: el programa muestra frecuencia y nivel. Un clic fija el cursor.
5. Si la curva está demasiado dentada, elige un valor mayor de [Suavizado](ui:meas.smooth.label). Esto solo suaviza el
   dibujo.
6. La sección [Ayuda: cómo leerlo](ui:meas.helpTitle) explica siempre la vista que tienes abierta.

## Errores frecuentes
- **Quieres aplanar cada pequeño diente.** Tus oídos notan diferencias anchas y apenas notan valles estrechos.
- **Te preocupas por 1–2 dB de diferencia.** En una sala son habituales variaciones de 10 dB.
- **Miras solo un punto.** Unos centímetros más allá la curva es distinta. La media de varios puntos dice más.

## Límites
- Sin archivo de calibración, la curva incluye también los errores del micrófono.
- La zona por debajo de 20 Hz queda fuera del rango del sonido de prueba, así que no es fiable.
