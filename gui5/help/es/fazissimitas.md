---
id: fazissimitas
title: "Suavizado de fase (avanzado)"
lang: es
group: meres
order: 6
platforms: [linux, pi, windows, macos]
keywords: [fase, retardo, graves, experimental]
phrases: [retardo de las notas graves, corregir la fase, los graves llegan tarde]
related: [gorbek-olvasasa, basszus-osszhang, ellenorzo-meres]
checked: 8362dfa
source: cf26f47e315b
---

**En resumen:** puede igualar el retardo de los sonidos graves entre sí. Es experimental y avanzado, y la mayoría de las
salas no lo necesitan.

## ¿Para qué sirve?
Un altavoz no reproduce todos los sonidos graves exactamente en el mismo instante. La vista **Fase común** muestra el retardo
que se repite en todos los puntos de medición. Puedes suavizarlo a mano.

## Cuándo usarlo
Si tu corrección de sala ya está hecha y quieres experimentar. Si los graves simplemente retumban, esto no ayudará: usa el EQ
para eso.

## Pasos
1. Mide al menos 3, preferiblemente 4–5 puntos, separados 30–50 cm.
2. Elige la vista [Fase común](ui:meas.view.excess_common).
3. Mira la franja debajo del gráfico. Solo merece la pena trabajar en las zonas marcadas como
   [Corregible](ui:phase.common.state.correctable).
4. En [Suavizado de fase](ui:phase.smooth.title), pulsa [Añadir sección](ui:phase.smooth.add).
5. Coloca el centro de la sección sobre un valle medido. La vista previa muestra el efecto al instante.
6. Activa [Suavizado de fase común](ui:phase.smooth.enable). Hasta entonces el sonido no cambia.

## ¿Qué vas a oír?
Quizá nada. Si hay diferencia, los golpes de graves pueden sonar más secos y precisos. Escucha con ello activado y
desactivado; si no lo notas, déjalo apagado.

## Errores frecuentes
- **Los puntos estaban demasiado juntos.** Si el micrófono apenas se movió, un error local parece común.
- **Pones una sección donde no hay valle.** Ahí el filtro solo añade retardo. El programa te avisa de esto.
- **No tiene efecto.** El suavizado de fase no funciona en modo zonas, con varias salidas.

## Límites
- Si la serie tiene un punto medido con teléfono, no se puede activar ni cambiar. Un suavizado que ya esté activado sí puede
  apagarse.
- Solo puede **añadir** retardo, no quitarlo. No adelanta los graves.
- Las secciones pueden colocarse entre 30 y 300 Hz.
- El programa no rellena los valores por ti ni te dice cuál es el mejor.
