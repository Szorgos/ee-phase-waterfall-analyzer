---
id: magic-touch
title: "Magic Touch: mejora automática del sonido"
lang: es
group: hangzas
order: 7
platforms: [linux, pi, windows, macos]
keywords: [magic touch, automático, grabación antigua, voz, ruido, zumbido]
phrases: [mejora con un botón, hacer que suene mejor, arreglar grabaciones antiguas, grabación antigua con siseo, solo quiero que suene bien]
related: [eredeti-feldolgozott, parametrikus-eq, autogain]
checked: 15b7bf5
source: 466fabcbb6ec
---

**En resumen:** escucha la música y corrige suavemente, por sí solo, lo que falta o molesta.

## ¿Para qué sirve?
No todas las grabaciones salieron bien. Una suena encajonada, otra apagada y una antigua sisea o zumba. Magic Touch analiza
el sonido continuamente y corrige cada pista de forma distinta. No sube el volumen: lo que sale suena igual de fuerte que lo
que entró.

## Cuándo usarlo
- Para música de calidad desigual, como grabaciones antiguas y radio.
- Para voz y pódcasts difíciles de entender.

Si escuchas buenas grabaciones y quieres oír exactamente lo que contienen, déjalo apagado.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Magic Touch](ui:mod.magic) y actívalo.
2. Pon algo de música y espera unos segundos. El análisis necesita ese tiempo.
3. Usa el deslizador [Magic Touch (intensidad)](ui:ctl.magicAmount) para elegir cuánto debe actuar. Por defecto es 50 %.
4. Elige un [Carácter](ui:ctl.magicCharacter): [Natural](ui:mt.charNatural), [Cálido](ui:mt.charWarm),
   [Brillante](ui:mt.charBright) o [Espacioso](ui:mt.charSpacious).
5. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

[Contenido](ui:ctl.magicContent) puede quedar en [Automático](ui:mt.contentAuto). Si el programa se equivoca, elige tú mismo
música, voz o grabación antigua.

## ¿Qué vas a oír?
Un cambio sutil que varía de una pista a otra. Con una buena grabación, quizá nada. Con una mala, medios más claros, agudos
más vivos y menos ruido.

Si tienes curiosidad por ver qué está haciendo, abre [Detalles / diagnóstico](ui:mt.diagTitle).

## Errores frecuentes
- **Lo activaste y no notas diferencia.** Probablemente la grabación sea buena. Prueba una pista antigua o de baja calidad.
- **Es demasiado.** Por encima del 100 % entras en la zona [Audaz](ui:mt.bold), donde incluso las buenas grabaciones cambian
  de forma audible. Vuelve hacia el valor predeterminado, 50 %.
- **Dos cosas corrigen a la vez.** Si también subes mucho los agudos en el EQ, ambos juntos pueden sonar punzantes.

## Límites
- No puede recuperar realmente lo que falta en una grabación; solo hace el sonido más agradable.
- La reducción de ruido puede añadir un pequeño retardo. Puedes ver su valor en los detalles.
