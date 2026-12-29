---
id: grafikon-kezelese
title: "Manejar el gráfico del EQ"
lang: es
group: hangzas
order: 3
platforms: [linux, pi, windows, macos]
keywords: [gráfico, curva, zoom, teclado, ratón, comparar, banda objetivo]
phrases: [hacer zoom en el gráfico, desapareció la curva, arrastrar puntos con el ratón, restablecer la vista]
related: [parametrikus-eq, eq-szuromodok, preamp-tulvezerles]
checked: 15b7bf5
source: 91442252c810
---

**En resumen:** cómo hacer zoom, mover y comparar curvas en el gráfico del EQ.

## ¿Qué muestra?
Los sonidos van de graves a la izquierda a agudos a la derecha. Arriba es más fuerte, abajo más suave. La línea es la curva
del EQ y los puntos son las bandas. La imagen en movimiento detrás es la música que suena ahora.

## Cuándo usarlo
Cuando quieres ajustar una banda con precisión o ver dos perfiles juntos.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Ecualizador](ui:mod.eq) y arriba la vista
   [Curva + espectro](ui:ui5.stageCurve).
2. Haz clic en un punto. Desde ahora las teclas actúan sobre esa banda.
3. Si te pierdes al hacer zoom, abre el menú [Vista](ui:eq.viewMenu) sobre el gráfico y pulsa [Ajustar](ui:zoom.fit): toda
   la curva vuelve a verse.

## Ratón y teclado
- **Doble clic** en un espacio vacío: nueva banda.
- **Arrastrar un punto:** tono y volumen.
- **Rueda del ratón** con una banda seleccionada: ancho (Q).
- **Ctrl + rueda:** zoom lateral. **Mayús + rueda:** mover lateralmente.
- **Ctrl + Mayús + rueda:** zoom vertical. **Alt + rueda:** mover arriba y abajo.
- **Teclas de flecha:** ajuste fino de la banda elegida. Arriba y abajo para volumen, izquierda y derecha para tono.
- **Mayús + arriba o abajo:** ancho. **Supr:** borrar la banda. **Inicio:** vista completa.
- **En los gráficos de medición:** flecha izquierda y derecha mueven el cursor 1/48 de octava, con Mayús 1/3 de octava.
  Inicio y Fin saltan al borde del gráfico. Un clic fija el cursor; otro clic o Esc lo suelta.

## ¿Qué más puede mostrar?
Los tres primeros están en el menú [Vista](ui:eq.viewMenu) sobre el gráfico.

- [Retardo (ms)](ui:eq.delayBtn) y [Fase (°)](ui:eq.phaseBtn): qué hace el EQ con el tiempo de los sonidos. Para usuarios
  avanzados.
- [Bandas](ui:zoom.bandLabels): etiqueta los graves, medios y agudos.
- [Objetivo](ui:eqTarget.btn): dibuja una curva objetivo detrás de la tuya, para ver a qué distancia estás.
- [Comparar](ui:eq.compareTitle): debajo del gráfico puedes poner hasta otros dos perfiles o archivos junto al tuyo.

## ¿Qué vas a oír?
Nada. Hacer zoom, la banda objetivo y comparar solo cambian la imagen. El sonido cambia cuando mueves una banda.

## Errores frecuentes
- **La rueda no cambia el ancho.** Haz clic primero en el gráfico y asegúrate de tener una banda seleccionada.
- **La curva desapareció.** Quedó fuera de la vista o está desactivada. Pulsa [Ajustar](ui:zoom.fit) y comprueba que
  [Curva EQ (dB)](ui:eq.curveBtn) esté activada.
- **Moviste una banda por error.** Vuelve a escribir el número en los ajustes de la banda o carga de nuevo el perfil
  guardado.

## Límites
- Puedes comparar hasta dos curvas a la vez con la tuya.
- Un perfil comparado solo se muestra, no suena. Para escucharlo, cárgalo.
