---
id: celgorbe-profil
title: "Un objetivo para cada perfil y cambio entre altavoces y auriculares"
lang: es
group: hangzas
order: 4.5
platforms: [linux, pi, windows, macos]
keywords: [curva objetivo, perfil, cambio rápido, altavoces, auriculares, banda objetivo]
phrases: [cambiar rápido entre altavoces y auriculares, desapareció mi curva objetivo, este perfil no tiene objetivo, un botón para otro perfil]
related: [profil-mentese, varhato-gorbe, celgorbe-illesztes, auto-profil]
checked: 2b20168
source: 032c885d5b57
---

**En resumen:** cada perfil recuerda su propia curva objetivo, y dos botones te permiten alternar entre tu perfil de
altavoces y el de auriculares.

## ¿Qué es una curva objetivo?
La **curva objetivo** muestra en el gráfico a qué tipo de sonido quieres acercarte. Es solo un dibujo: no cambia el sonido.
Altavoces, auriculares e intraurales necesitan objetivos distintos, porque se miden de maneras diferentes.

## El objetivo cambia con el perfil
1. Abre la página [Sonido](ui:view.sound), elige el perfil y el módulo [Ecualizador](ui:mod.eq).
2. En la fila sobre el gráfico, haz clic en el nombre junto a [Objetivo](ui:eqTarget.btn) y elige en la lista. Los demás
   ajustes (varios objetivos, tolerancia, inclinación) están en el menú [Vista](ui:eq.viewMenu), bajo
   [Objetivo](ui:eqTarget.btn).
3. Listo: el objetivo pertenece a este perfil. Con otro perfil verás el objetivo de ese perfil.

La lista empieza por los objetivos adecuados para tu perfil. Marca [Todos los objetivos](ui:eqTarget.showAll) para ver también
los demás.

La parte [Objetivo](ui:st.target) de la fila de estado indica siempre qué objetivo se muestra y para qué sirve. Si dice
[este perfil no tiene objetivo](ui:st.targetNone), no es un error: el sonido es el mismo.

## Los botones Altavoces y Auriculares
1. Elige el perfil que usas con tus altavoces.
2. Pulsa los tres puntos junto al nombre del perfil ([Más acciones de perfil](ui:preset.moreTitle)) y fíjalo como perfil de
   [Altavoces](ui:quick.speaker).
3. Haz lo mismo con el otro perfil, como perfil de [Auriculares](ui:quick.headphone).

Desde ahora hay dos botones junto a la lista de perfiles, y un clic carga el otro perfil. Solo ves un botón si ya tiene un
perfil asignado. Puedes borrarlo en el mismo menú.

## ¿Qué vas a oír?
Nada por elegir una curva objetivo. El cambio rápido es distinto: carga el otro perfil, así que el tono también cambia.

## Errores frecuentes
- **Esperas que cambie también la salida.** El botón cambia solo el perfil. Elige el dispositivo de salida aparte. Para
  vincular un perfil a un dispositivo, consulta el artículo sobre guardar un ajuste y vincularlo a un dispositivo.
- **Un perfil importado no tiene objetivo.** Los perfiles cargados desde archivo propio o desde OPRA empiezan sin uno. Elige
  un objetivo para él.
- **El objetivo no está en este equipo.** Un objetivo que dibujaste tú se queda en el equipo donde lo creaste. Puedes
  conseguir un objetivo de investigación con el botón [Descargar](ui:tdl.btn) que aparece debajo del gráfico.

## Límites
- El ajuste de los dos botones pertenece a la ventana de este equipo y no viaja con los perfiles.
- Si borras el perfil de un botón, el botón no se puede pulsar hasta que asignes otro.
