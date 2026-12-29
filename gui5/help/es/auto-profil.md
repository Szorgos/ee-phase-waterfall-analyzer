---
id: auto-profil
title: "Perfil auto: cambio automático"
lang: es
group: eszkozok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [automático, perfil, cambio, Bluetooth, DAC, auriculares]
phrases: [cambiar ajustes automáticamente, perfiles distintos para auriculares y altavoces, cambiar solo al conectar]
related: [profil-mentese, hangeszkoz-puffer, kesz-profil-fejhallgatohoz]
checked: 8288b38
source: ffe161765c00
---

**En resumen:** cuando pasas de auriculares a altavoces, el programa carga por sí solo el perfil adecuado.

## ¿Para qué sirve?
Un ajuste hecho para auriculares puede sonar mal en altavoces. Perfil auto observa por dónde está saliendo el sonido y cambia
el perfil para que no tengas que acordarte.

## Cuándo usarlo
Si usas al menos dos dispositivos de audio y tienes un perfil para cada uno.

## Pasos
1. En la página [Herramientas](ui:nav.tools), bajo [Perfil auto](ui:profile.autoSwitch), pulsa
   [Configurar reglas](ui:tools.btnAutoProfile).
2. Activa el cambio automático.
3. Elige un perfil para cada tipo de dispositivo: auriculares, altavoces, DAC USB externo, Bluetooth.
4. Donde no necesites un perfil propio, deja [(Sin asignar)](ui:profile.unassigned).

## Para un dispositivo concreto
1. Haz que el sonido salga por ese dispositivo.
2. En la página [Sonido](ui:view.sound), elige el perfil y pulsa los tres puntos a su lado.
3. Elige [Para este dispositivo](ui:preset.deviceAssignPlain).

Un perfil vinculado a un dispositivo concreto tiene **más prioridad** que el de su tipo. Así, aunque todos los dispositivos
Bluetooth compartan perfil, tu coche puede tener el suyo propio.

## ¿Qué vas a oír?
Al cambiar de dispositivo, cambia el tono. La ventana no tiene que estar abierta para esto.

## Si algo no estaba guardado todavía
Si el sonido antes del cambio no estaba en ninguno de tus perfiles, por ejemplo una nueva corrección de sala, el programa lo
conserva como perfil nuevo. Luego te pregunta qué hacer con él: [Conservar](ui:autokept.keep), [Volver a él](ui:autokept.back)
o [Eliminar](ui:autokept.drop). Si la ventana no estaba abierta, lo encontrarás entre tus perfiles.

## Errores frecuentes
- **No cambia.** Comprueba que el cambio automático esté activado y que haya un perfil en esa fila.
- **Carga el perfil equivocado.** Puede que el dispositivo tenga su propio perfil. Puedes quitarlo en la lista
  [Perfiles por dispositivo](ui:profile.devicesTitle).
- **Conectaste auriculares al DAC y no pasó nada.** El equipo solo ve el DAC, no lo que enchufas en él.

## Límites
- Cambia el EQ o el Convolucionador. El estado de los demás módulos solo cambia si el perfil se guardó como
  [Cadena completa](ui:chainp.tag).
- El programa decide según el nombre del dispositivo. Si el nombre es poco habitual, es más seguro vincular el perfil
  directamente al dispositivo.
