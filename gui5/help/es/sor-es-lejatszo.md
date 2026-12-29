---
id: sor-es-lejatszo
title: "Cola y reproductor"
lang: es
group: zene
order: 3
platforms: [linux, pi, windows, macos]
keywords: [cola de reproducción, aleatorio, repetir, lista, sin pausas, ReplayGain]
phrases: [reproducción aleatoria, repetir, siguiente pista, pausa entre pistas, qué suena después]
related: [zenelejatszas, zenetar, listak-okos-listak]
checked: cad1727
source: 2def300e8713
---

**En resumen:** la cola de reproducción muestra qué suena ahora y qué viene después.

## ¿Para qué sirve?
Puedes poner pistas en fila, cambiar su orden, mezclar y repetir. La cola vive en el programa, así que tu teléfono muestra lo
mismo que tu ordenador.

## Cuándo usarlo
Cuando no escuchas un álbum de principio a fin, sino que quieres decidir qué suena a continuación.

## Pasos
1. En la pestaña [Biblioteca](ui:view.library), elige [Reproducir siguiente](ui:lib.playNext) o
   [Añadir a la cola](ui:lib.playLast) en una pista o álbum.
2. Abre la cola con el botón [Cola de reproducción](ui:np.queue) en la barra del reproductor.
3. Haz clic en una pista para saltar a ella.
4. Reordena con [Subir](ui:lib.moveUp) y [Bajar](ui:lib.moveDown), y quita con [Eliminar](ui:lib.remove). En la sección
   [Cola](ui:lib.queue) de la Biblioteca aparecen al señalar una pista con el ratón o al moverte con el teclado.
5. Con [Aleatorio](ui:np.shuffle) y el botón de repetir eliges: desactivado, toda la cola o esta pista.
6. Para conservarla: en la sección [Cola](ui:lib.queue) de la Biblioteca,
   [Guardar como lista de reproducción](ui:lib.saveAsList).

En la sección [Cola](ui:lib.queue) de la Biblioteca una franja sobre la lista muestra toda la cola. Cada pista es un tramo y
las pistas más largas son más anchas. Lo ya reproducido aparece relleno; la pista que suena ahora se resalta. Si no se conoce
la duración de una pista, su tramo sale rayado. En una cola larga los tramos se tocan y debajo ves qué pista suena de cuántas
en total.

## ¿Qué vas a oír?
Si las pistas tienen la misma frecuencia de muestreo (número de muestras de sonido por segundo), no hay pausa entre ellas. Si
difieren, puede haber una breve pausa.

## Errores frecuentes
- **[Anterior](ui:np.prev) salta al principio.** Ocurre si la pista lleva más de 3 segundos sonando o si es la primera de la
  cola.
- **Silencio tras reiniciar.** La cola se conserva, pero no arranca sola. Pulsa reproducir.
- **Vaciar.** [Vaciar](ui:lib.clear) limpia toda la cola.

## Límites
- La cola admite como máximo 10.000 elementos.
- El volumen se ajusta en la barra del reproductor o con la rueda del ratón.
- [ReplayGain](ui:ao.replayGain) (iguala el volumen entre pistas) está en [Ajustes](ui:nav.settings) →
  [Reproductor](ui:dev.tabPlayer). Puesto en [Desactivado (bit-perfect)](ui:ao.rgOff) no cambia el volumen.
