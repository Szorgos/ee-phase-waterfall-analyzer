---
id: torz-vagy-recseg
title: "El sonido chisporrotea, se entrecorta o distorsiona"
lang: es
group: kezdo
order: 9
platforms: [linux, pi, windows, macos]
keywords: [chisporroteo, chasquidos, cortes, distorsión, búfer, limitador]
phrases: [sonido con chasquidos, la música se entrecorta, sonido cortado, distorsión, microcortes, la reproducción se detiene un momento]
related: [video-kesik, nem-szol-semmi, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
source: 35f8f7d803e9
---

**En resumen:** si se entrecorta, el equipo está demasiado ocupado; si distorsiona, la señal es demasiado fuerte. Ambos
necesitan soluciones distintas.

## ¿Cuál es tu caso?
- **Se entrecorta, chasquea o tiene cortes:** el ordenador no termina a tiempo el siguiente fragmento de sonido.
- **Distorsiona o suena áspero, sobre todo en partes fuertes:** la señal supera lo que admite la salida. Esto se llama
  **recorte (clipping)**.

## Si se entrecorta
1. Si el programa ofrece arriba un ajuste más ligero, pulsa [Aplicar](ui:la2.apply). Si no te gusta el resultado, puedes
   deshacerlo.
2. Cierra programas que carguen el equipo, como un juego o un editor de vídeo.
3. En la pestaña [Herramientas](ui:nav.tools) abre la ventana [Calidad de sonido](ui:sq.title) y elige el nivel
   [Carga baja](ui:sq.tierLow).
4. **En Linux y macOS:** en la pestaña [Ajustes](ui:nav.settings) → [Salida de audio](ui:dev.tabOutput) sube el
   [Tamaño del búfer](ui:ao.buffer). El **búfer** es sonido preparado de antemano: uno mayor significa menos cortes pero más
   retardo. En Windows lo decide el sistema.
5. Si la música viene de un disco externo o de la red, prueba un archivo guardado en el ordenador. Si ese va bien, la lectura
   del archivo es demasiado lenta. Para pausas entre pistas, en la pestaña [Ajustes](ui:nav.settings) →
   [Reproductor](ui:dev.tabPlayer) puede ayudar [Copiar por adelantado la siguiente pista](ui:ao.preload) (en
   [Más ajustes](ui:set.more)). No ayuda a una pista que ya está sonando.

## Si distorsiona
1. Abre la pestaña [Sonido](ui:view.sound) y selecciona el módulo [Ecualizador](ui:mod.eq).
2. Pulsa el botón **Auto preamp**. El **Preamp** es el nivel general antes del ecualizador: si realzas algo, tiene que bajar.
3. Activa el módulo [Limitador](ui:mod.limiter). Frena picos demasiado grandes.
4. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original). Si el original también distorsiona, el problema
   está en la grabación o en el altavoz.
5. Baja el volumen en el amplificador. Los altavoces también pueden distorsionar.

## ¿Qué vas a oír?
En cuanto das con la causa correcta, el problema desaparece al instante o en pocos segundos.

## Errores frecuentes
- **Varios realces seguidos.** El ecualizador, el realce de graves y el loudness suman mucho juntos. Ve desactivándolos uno
  por uno.
- **Bluetooth.** La conexión inalámbrica también puede sufrir cortes. Prueba con cable.
- **Ruido fuerte con un archivo DSD.** Baja el volumen de inmediato. En la pestaña [Ajustes](ui:nav.settings) →
  [Reproductor](ui:dev.tabPlayer) desactiva [DSD nativo (DoP)](ui:ao.dsdDop) (en [Más ajustes](ui:set.more)): tu dispositivo
  probablemente no admita este modo. **DSD** es un formato especial de música de alta resolución.

## Límites
- Si la propia grabación está distorsionada, no se puede reparar después.
