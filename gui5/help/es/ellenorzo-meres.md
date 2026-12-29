---
id: ellenorzo-meres
title: "Medición de verificación: ¿ayudó la corrección?"
lang: es
group: meres
order: 4
platforms: [linux, pi, windows, macos]
keywords: [verificación, refinamiento, ronda, corrección de sala]
phrases: [ayudó la corrección, volver a medir, comprobar el resultado tras corregir]
related: [elso-szobameres, gorbek-olvasasa, bal-jobb-bekotes]
checked: 8362dfa
source: 994afe38f37c
---

**En resumen:** vuelves a medir con la corrección activada y ves en números si el sonido se acercó al objetivo.

## ¿Para qué sirve?
La corrección es un cálculo, pero la sala es real. Esta medición muestra qué salió en realidad. Si queda alguna diferencia,
el programa puede ofrecer un refinamiento.

## Cuándo usarlo
Después de aplicar la corrección de sala, antes de guardar el micrófono.

## Pasos
1. Mide y aplica primero la corrección de sala. Sin eso no hay nada con qué comparar.
2. En la vista de medición, pulsa [Medición de verificación…](ui:verify.openBtn).
3. Coloca el micrófono de nuevo en **el mismo sitio** que en la primera medición. El programa te indica qué posición toca.
4. Pulsa [Iniciar medición de verificación](ui:verify.startSweep) y guarda silencio.
5. Repite en las demás posiciones y luego pulsa [Ver resultado](ui:verify.viewResult).
6. En [Verificación](ui:verify.sectionTitle), mira si la desviación respecto al objetivo se redujo.
7. Si el programa sugiere un refinamiento, puedes aplicarlo y medir una ronda más.

## ¿Qué vas a oír?
Nada por la medición en sí. El refinamiento es un cambio pequeño: la primera corrección hizo casi todo el trabajo.

## Errores frecuentes
- **Pusiste el micrófono en otro sitio.** Entonces mides la diferencia entre sitios, no la corrección.
- **Usas un micrófono distinto al de la primera vez.** El programa te avisa porque la comparación no sería precisa.
- **Cambiaste el EQ entre medias.** Vuelve a medir todas las posiciones con el ajuste actual.
- **Persigues el cero.** Cuando la desviación es menor que la diferencia entre posiciones, el programa también se detiene.

## Límites
- Si la medición de verificación se hizo con teléfono, no se crea refinamiento y la corrección no cambia.
- Durante esta medición solo actúa la corrección. Los módulos que cambian el tono, como Loudness, quedan desactivados.
- El refinamiento tampoco puede rellenar valles profundos. Para eso ayuda mover el altavoz o tu asiento.
- En una medición cargada desde archivo no se puede aplicar el refinamiento.
