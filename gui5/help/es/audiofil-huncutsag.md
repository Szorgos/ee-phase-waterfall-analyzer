---
id: audiofil-huncutsag
title: "Audiophile indulgence: lo que puede esperar, espera"
lang: es
group: beallitasok
order: 20
platforms: [linux, pi, windows, macos]
keywords: [reproducción en RAM, bloqueo de memoria, mlock, VirtualLock, hilo de audio en tiempo real, prioridad del hilo de audio, SCHED_FIFO, MMCSS, gráficos en pausa, tareas en segundo plano, NAS, audiófilo]
phrases: [reproducir música desde la memoria, el gráfico está en pausa, desapareció el espectro, menos carga al escuchar]
related: [grafikon-kezelese, kizarolagos-mod-asio, terhelesjelzo, zenelejatszas]
checked: 25014c61
source: 0bd04ecd2e2c
---
**En resumen:** mientras suena la música, el programa aparta algunas tareas que el sonido no necesita. No toca las muestras de audio.

## ¿Dónde está?
Abajo de todo en la página [Reproductor](ui:dev.tabPlayer) dentro de [Ajustes](ui:nav.settings), entre las opciones que se
necesitan pocas veces. Se llama [Audiophile indulgence](ui:quiet.name).

## ¿Qué pasa al activarlo?
- **Reproducción en RAM:** la pista se carga en la memoria y suena desde ahí. Cuando termina de cargarse, no hacen falta ni
  el disco ni el NAS hasta que acabe la pista.
- **Precarga desde un NAS:** la siguiente pista de la cola también se carga antes, para que el cambio no espere a la red.
- **Bloqueo de memoria** (mlock o intercambio desactivado en Linux, VirtualLock en Windows): se pide al sistema que no mueva
  la música de la memoria al disco. El sistema puede limitarlo.
- **Gráficos en pausa:** los gráficos y los medidores de nivel se detienen mientras suena la música. El botón
  [Mostrar ahora](ui:quiet.showNow) vuelve a mostrar el gráfico.

## Qué funciona así incluso estando desactivado
- **Tareas en segundo plano:** el escaneo automático de la biblioteca y la búsqueda de actualizaciones esperan a que termine la
  música, pero como máximo 2 horas. Lo que inicias tú se ejecuta enseguida, también mientras suena la música.
- **Prioridad del hilo de audio:** pedimos SCHED_FIFO en Linux con salida ALSA directa y MMCSS en Windows con salida WASAPI.
  En Linux con salida compartida, el hilo de audio tiene prioridad normal. Lo que responde el sistema aparece debajo del
  interruptor.
- **Motor de audio separado:** en Linux y Windows el sonido se genera en su propio proceso, así que cerrar la ventana no lo
  detiene. En macOS el motor y la ventana son una sola aplicación.

## ¿Qué dice la línea debajo del interruptor?
El estado real, no la posición del interruptor. Si el sistema solo deja bloquear parte de la memoria o el hilo de audio solo
recibió prioridad normal, lo indica. El modo no actúa con la radio, con el sonido de otros programas ni durante una medición
de sala.

## ¿Qué no incluye?
- Aislamiento de núcleos de CPU (quitar un núcleo del procesador a otros programas).
- Cambios de governor y boost (cambiar la frecuencia del procesador).
- Bloqueo de C-states y latencia DMA (impedir que el procesador descanse).
- Un kernel PREEMPT_RT (otro núcleo del sistema).
- Detener servicios ni apagar la red.

El motivo: no intervenimos en tu sistema. El mando desde el teléfono, la reproducción en red y tus demás programas siguen
funcionando.

## Si la pista no cabe
Con un archivo muy grande o poca memoria libre, la pista suena desde su ubicación original. Todo lo demás sigue funcionando.

## ¿Entonces para qué sirve?
Porque sienta bien saber que todo lo que puede esperar espera hasta que termine la música. Un capricho. No afirmamos que
suene mejor.
