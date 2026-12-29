---
id: celgorbe-illesztes
title: "Curva objetivo y tu propio ajuste"
lang: es
group: eszkozok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [curva objetivo, ajuste, inclinación, gusto propio, auriculares]
phrases: [ajustar a mi gusto, sonido más cálido en auriculares, crear mi propio objetivo, ajustar desde mi propia medición]
related: [kesz-profil-fejhallgatohoz, fejhallgatok-osszevetese, parametrikus-eq]
checked: 15b7bf5
source: a055cb469621
---

**En resumen:** dices qué sonido te gustaría y el programa calcula el EQ de tus auriculares para conseguirlo.

## ¿Para qué sirve?
Los perfiles listos están pensados para un gusto medio. La **curva objetivo** describe adónde quieres llevar el sonido. Si te
gustan más los graves, cambias el objetivo, no las bandas del EQ una por una.

## Cuándo usarlo
Si el perfil listo está cerca de lo que te gusta, pero no del todo. Para empezar basta con el perfil listo.

## Pasos
1. En la página [Herramientas](ui:nav.tools) pulsa [Buscar e importar](ui:tools.btnAutoEq) y busca tus auriculares.
2. Junto al resultado, pulsa [Ajustar a mi objetivo](ui:hpc.fitBtn).
3. Elige un objetivo en la lista [Curva objetivo](ui:hpc.target). El recomendado puede ser un buen comienzo.
4. Ajústalo. [Inclinación](ui:hpc.tilt) hace todo el sonido más cálido o más brillante. Los dos estantes suben solo los
   graves o solo los agudos.
5. Mira la vista previa y luego pulsa [Aplicar y guardar](ui:hpc.apply). Se crea un perfil nuevo.

Puedes dibujar tu propio objetivo con [Editor de curvas objetivo](ui:tgt.openEditor). Arrastra los puntos con el ratón y
guarda la curva terminada con [Guardar en la biblioteca](ui:tgt.save).

## ¿Qué vas a oír?
El tono que pediste con el objetivo. Incluso un cambio de 1–2 dB puede notarse si abarca un rango amplio.

## Errores frecuentes
- **Usas un objetivo de sala para auriculares.** Son dos cosas distintas. Por eso el programa no ofrece uno en lugar del otro.
- **Eliges un objetivo de diadema para intraurales.** Pon [Tipo de curva objetivo](ui:tgt.kindLabel) acorde con tu dispositivo.
- **Los dos lados suenan raros.** Si las mediciones izquierda y derecha difieren mucho, prueba el modo
  [Corrección compartida](ui:rw.modeCommon) en vez de [Por canal](ui:hpc.modeSplit).

## Límites
- Donde los auriculares dan muy poca señal, el programa no realza sin límite. Te avisa si no alcanzó el objetivo.
- Puedes guardar hasta 200 curvas objetivo propias.
- Algunos modelos solo tienen un EQ listo y no tienen medición. Para esos no está disponible el ajuste.
