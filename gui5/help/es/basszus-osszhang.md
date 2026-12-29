---
id: basszus-osszhang
title: "Armonía de graves: ambos altavoces juntos"
lang: es
group: meres
order: 5
platforms: [linux, pi, windows, macos]
keywords: [graves, dos altavoces, estéreo, corrección de sala]
phrases: [dos altavoces se cancelan, graves débiles cuando suenan ambos, alinear graves izquierdo y derecho]
related: [elso-szobameres, ellenorzo-meres, bal-jobb-bekotes]
checked: 8362dfa
source: eaf0c92622bc
---

**En resumen:** ajusta los graves de ambos altavoces juntos, porque en la sala también suenan a la vez.

## ¿Para qué sirve?
El altavoz izquierdo y el derecho pueden estar bien por separado, pero en la sala sus graves pueden reforzarse o cancelarse
entre sí. Esta función mira el resultado conjunto y calcula filtros para eso.

## Cuándo usarlo
Con dos altavoces, si los graves siguen desiguales tras la corrección de sala habitual. No tiene función con auriculares ni
con un solo altavoz.

## Pasos
1. Haz una nueva medición con el ajuste [Ambos canales (estéreo)](ui:rw.chBoth). Necesitas al menos 2 puntos en tu asiento y
   alrededor.
2. En la vista de medición, abre la sección [Armonía de graves](ui:bj.title).
3. La primera vez deja la banda y los demás valores en sus predeterminados.
4. Pulsa [Calcular](ui:bj.run). Puede tardar unos segundos.
5. En la tabla mira la desviación antes y después. Lee también la comprobación en los puntos dejados fuera.
6. Si se ve bien, pulsa [Aplicar](ui:bj.apply). El botón [Deshacer](ui:bj.undo) devuelve el EQ anterior.
7. Con [Medición de comprobación (juntos)](ui:bj.sum.run) también puedes medir cómo suenan los dos altavoces a la vez.

## ¿Qué vas a oír?
Graves más parejos: las notas sueltas sobresalen menos. Los medios y agudos no cambian, salvo que cambie el modo de EQ. Si la
propuesta se hizo en modo FFT, el EQ cambia a ese modo y [Bandas de graves:](ui:eq.lowBands) pasa a
[Totalmente lineal](ui:eq.lowBandsLinear). El botón [Deshacer](ui:bj.undo) restaura ambas cosas.

## Errores frecuentes
- **Mediste puntos muy separados.** El cálculo es para un solo asiento. Quédate cerca de la silla.
- **El programa dice que la propuesta no aguanta.** Mide más puntos o estrecha la banda.
- **El sonido va con retraso en un vídeo.** Un filtro de fase lineal añade retardo. Elige el modo
  [Fase mínima](ui:bj.mode.min).

## Límites
- Si la serie tiene un punto medido con teléfono, no se crea propuesta. Borra los puntos de teléfono o mide una serie nueva.
- Solo actúa en los graves, hasta 250 Hz.
- Al aplicarlo se sustituyen tus bandas actuales de EQ en graves. Guarda antes tu perfil.
- No da un buen resultado para varios asientos a la vez.
