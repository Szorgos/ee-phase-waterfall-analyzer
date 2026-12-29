---
id: meresek-tara
title: "Almacén de mediciones: mediciones antiguas y comparación"
lang: es
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [medición antigua, medición guardada, comparación, comparar, archivo, volver a abrir]
phrases: [dónde están mis mediciones antiguas, comparar dos mediciones, qué mejoró el panel, guardar una medición]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: 200b22f2
source: f5a72bdf4874
---

**En resumen:** cada medición de sala se guarda automáticamente. Puedes volver a abrir cualquiera y dibujar dos superpuestas
para ver qué ha cambiado.

## ¿Dónde está?
En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) y elige arriba
[Mediciones](ui:meas.page.archive).

## Comparar dos mediciones
1. Haz clic en una medición de la lista: pasa a ser A.
2. Haz clic en otra: pasa a ser B. El botón [Intercambiar](ui:arch.swap) las cambia entre sí.
3. El gráfico superior muestra ambas curvas y el inferior la [Diferencia](ui:arch.diff).

Tres números resumen el cambio: dónde está la mayor diferencia, cuánto se acercó la curva al objetivo y cómo cambió el tiempo
de caída a 1 kHz. Lo que no pueda calcularse con ambas mediciones no se muestra.

**Para una buena comparación** coloca el micrófono en el mismo sitio, usa el mismo volumen y cambia solo una cosa cada vez.
El programa alinea ambas curvas en los medios para que veas el cambio de tono, no de volumen.

## Abrir una medición antigua
El botón [Abrir](ui:arch.open) carga la medición junto con su grabación detallada. Los análisis, la caída y la corrección
trabajan entonces con ella. Tu medición actual también pasa al almacén.

## Nombre, guardar, borrar
- Las mediciones nuevas se guardan sin nombre, con su fecha. Ponles nombre con [Renombrar…](ui:meas.rename).
- [Guardar en archivo](ui:arch.export) guarda las curvas en un archivo de texto.
- [Desde archivo…](ui:arch.fromFile) abre una medición completa que guardaste antes en archivo (.json).
- El programa nunca borra una medición por sí solo. Lo que borres no se puede recuperar.

## Errores frecuentes
- **Dos micrófonos distintos.** Entonces la diferencia puede venir de los micrófonos, no solo de la sala.
- **Cambiaron varias cosas a la vez.** No podrás saber cuál provocó qué.
