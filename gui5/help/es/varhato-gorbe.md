---
id: varhato-gorbe
title: "Curva esperada: ¿qué promete la corrección?"
lang: es
group: hangzas
order: 5.5
platforms: [linux, pi, windows, macos]
keywords: [curva esperada, archivo de filtro, convolucionador, banda objetivo, calculado]
phrases: [qué significa esperado en el gráfico, qué hará el archivo de filtro en mi sala, falta el efecto del filtro en el gráfico]
related: [celgorbe-profil, convolver, eredmeny-oldal, grafikon-kezelese]
checked: 2b20168
source: 59009bc20ea3
---

**En resumen:** a partir de tu medición y la corrección, el gráfico calcula lo que oirías en la sala. Es un cálculo, no una
medición nueva.

## ¿Para qué sirve?
La curva del EQ sola solo muestra lo que cambia el programa. La **curva esperada** dice más: suma la corrección a la sala
medida, para que veas si te acercas al objetivo.

## ¿Qué necesitas?
- Para altavoces: una medición de sala y una curva objetivo hecha para salas. Con un objetivo de auriculares no se usa la
  medición de sala.
- Para auriculares: un perfil cargado de la lista AutoEq. Si existe una medición en bruto, viene con el perfil.
- Una corrección: bandas de EQ o un archivo de filtro en el módulo [Convolucionador](ui:mod.convolver).

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Ecualizador](ui:mod.eq).
2. En la fila sobre el gráfico, elige una curva objetivo en [Objetivo](ui:eqTarget.btn).
3. En la misma fila puedes alternar qué se muestra: [Medida](ui:eqTarget.measured), [Objetivo](ui:eqTarget.btn),
   [Resultado esperado](ui:eqTarget.expected), [Curva del EQ](ui:eqTarget.eqCurve). Para auriculares la curva del EQ y sus
   puntos están ocultos al principio.

## ¿Qué significa la etiqueta?
- [Esperado: medida + EQ](ui:eqTarget.expectedBadge) – la medición y tus bandas actuales de EQ juntas.
- [Esperado: medida + filtro (calculado, no vuelto a medir)](ui:eqTarget.expectedConv) – la medición y el archivo de filtro
  cargado juntos.
- [Curva medida sin el filtro: la interfaz no tiene datos para este filtro. Vuelve a cargar el archivo de filtro para ver la curva esperada.](ui:eqTarget.expectedConvNoData)
  – el filtro sigue funcionando; solo falta en el dibujo.

## Si no ves el efecto del filtro
El programa solo puede dibujar un filtro que hayas cargado en esta ventana desde que la abriste por última vez. No hay curva
para un filtro recuperado de un perfil. Vuelve a cargar el archivo en el panel del Convolucionador con
[Examinar WAV / IRS...](ui:cv.browse) y aparecerá la curva.

## ¿Qué vas a oír?
Nada. Es solo un dibujo; lo que cambia el sonido es la corrección.

## Errores frecuentes
- **Tomas la curva de auriculares como si fuera la de tu propio par.** Se midió otro par; el tuyo puede variar.
- **Lo tomas por una medición.** La realidad puede diferir. Para una respuesta segura, usa
  [Medición de verificación…](ui:verify.openBtn) en la vista de medición.
- **Comparas con una medición antigua.** Si has reordenado la sala desde entonces, la curva esperada tampoco vale ya.

## Límites
- Con un archivo de filtro de cuatro canales el programa dibuja solo los caminos izquierda–izquierda y derecha–derecha, no los
  cruzados.
- La curva está en el gráfico del Ecualizador. Si eliges el módulo Convolucionador, ves allí la forma de onda del filtro.
