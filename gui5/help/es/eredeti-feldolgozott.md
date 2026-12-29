---
id: eredeti-feldolgozott
title: "Comparar el sonido original y el procesado"
lang: es
group: hangzas
order: 18
platforms: [linux, pi, windows, macos]
keywords: [comparar, A/B, original, procesado, volumen, oído]
phrases: [comparar con y sin, oír la diferencia, cómo sonaba originalmente, antes y después]
related: [parametrikus-eq, preamp-tulvezerles, magic-touch]
checked: 15b7bf5
source: 2f6322ba2706
---

**En resumen:** un botón alterna entre el sonido corregido y el original, al mismo volumen.

## ¿Para qué sirve?
Nuestros oídos se acostumbran rápido a algo nuevo y casi siempre prefieren lo que suena más fuerte. Eso dificulta juzgar de
memoria si un ajuste ayuda de verdad. La comparación hace dos cosas: cambia al instante e iguala el volumen.

## Cuándo usarlo
Después de cada ajuste nuevo: cuando cargas un perfil, cambias el EQ o activas un módulo nuevo.

## Pasos
1. Pon música que conozcas bien. Una pista con voz y no demasiado cargada funciona mejor.
2. Abre la página [Sonido](ui:view.sound).
3. Para el EQ, los botones [Procesado](ui:ab.processed) y [Original](ui:ab.original) están en la fila superior.
4. Alterna entre ellos varias veces en la misma parte de la música, por ejemplo cada 10–15 segundos.
5. Fíjate en una cosa cada vez: primero los graves, luego la voz, luego los agudos.
6. Al terminar, déjalo en [Procesado](ui:ab.processed).

Varios módulos tienen sus propios botones así: [Convolucionador](ui:mod.convolver), [Loudness](ui:mod.loudness),
[Bass Enhancer](ui:mod.bass), [Stereo Tools](ui:mod.stereo), [Mono](ui:mod.mono) y [Magic Touch](ui:mod.magic). Estos
alternan solo su propio módulo.

## ¿Qué vas a oír?
Solo lo que cambia ese módulo. Si no notas diferencia, eso también es una respuesta: quizá no necesites ese ajuste.

## ¿Comparar o desactivar?
Si apagas el EQ con su interruptor, también salta el volumen porque se apaga la bajada del nivel general (Preamp). El
original suena entonces más fuerte y puede parecer mejor. Para una comparación justa, usa los dos botones, no el interruptor.

## Errores frecuentes
- **No puedes pulsar los botones.** Ese módulo está desactivado, así que no hay nada que comparar.
- **El EQ no hace nada.** Puede haberse quedado en [Original](ui:ab.original).
- **Decidir demasiado rápido.** Escucha un perfil nuevo al menos media hora antes de descartarlo.

## Límites
- «Original» aquí significa: sin ese módulo. Los demás módulos activados siguen funcionando.
- [Crossfeed](ui:mod.crossfeed), [Autogain](ui:mod.autogain), [Limitador](ui:mod.limiter) y [Canales](ui:os.tab) no tienen
  estos botones; usa sus interruptores para probarlos.
