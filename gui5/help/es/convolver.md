---
id: convolver
title: "Convolucionador: corrección desde un archivo de sonido"
lang: es
group: hangzas
order: 5
platforms: [linux, pi, windows, macos]
keywords: [convolucionador, convolver, respuesta al impulso, IR, WAV, IRS, corrección de sala]
phrases: [cargar un archivo de corrección, corrección de sala hecha en otro programa, archivo irs, archivo de reverberación]
related: [varhato-gorbe, elso-szobameres, parametrikus-eq, preamp-tulvezerles]
checked: 8362dfa
source: eeafa825c678
---

**En resumen:** el Convolucionador aplica a tu música un cambio de sonido ya listo, guardado en un archivo.

## ¿Para qué sirve?
El efecto de una sala, unos auriculares o un filtro puede describirse en un archivo de sonido corto. Esto se llama
**respuesta al impulso** o **IR**. Es como una huella dactilar. El Convolucionador aplica este archivo a todo el sonido que
pasa por él.

## Cuándo usarlo
- Si un programa de medición de sala te dio un **filtro de corrección** listo en formato WAV o IRS.
- Si alguien ha creado un archivo así para tus auriculares.

Si usas la medición de sala propia de Aqulify, no lo necesitas: escribe la corrección en el EQ.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Convolucionador](ui:mod.convolver).
2. Baja el volumen. Un archivo desconocido puede sonar sorprendentemente fuerte.
3. Pulsa [Examinar WAV / IRS...](ui:cv.browse) y elige el archivo. La imagen muestra lo que contiene.
4. El módulo se activa solo al cargar el archivo. Puedes desactivarlo con su interruptor en cualquier momento.
5. Vuelve a subir el volumen y alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

Si solo quieres probarlo, [Sala de muestra (48k)](ui:cv.sampleRoom) y [Auricular de muestra](ui:cv.sampleHp) cargan un
archivo de ejemplo. No están hechos para tu sala ni para tus auriculares.

Para conservar el filtro, guárdalo en un perfil con [Guardar como perfil nuevo](ui:preset.saveAs); consulta el artículo
Guardar un ajuste y vincularlo a un dispositivo.

## ¿Qué significan los ajustes?
- [Ancho de IR](ui:ctl.irWidth) – cuánto deben diferir los lados izquierdo y derecho. 100 % es el original.
- **Autogain** – iguala el volumen del archivo para que no suene demasiado fuerte ni demasiado bajo. Déjalo activado.
- **Dry** y **Wet** – la mezcla entre el sonido original y el modificado. Para corrección solo debe sonar Wet; es el valor
  predeterminado.

## ¿Qué vas a oír?
Lo que haya en el archivo: un sonido más equilibrado con una corrección, o eco con el sonido de una sala.

## Errores frecuentes
- **La música tiene eco.** Cargaste una grabación en bruto de la sala, no una corrección. Exporta el filtro de corrección
  desde el programa de medición.
- **Estás corrigiendo dos veces.** Si el archivo ya contiene la corrección, no dejes la misma también en el EQ.
- **El programa dice que falta un archivo.** Importaste un perfil que apunta a otro archivo. Carga también ese archivo con
  el botón [Examinar WAV / IRS...](ui:cv.browse).

## Límites
- En Windows, desde la versión 5.3.0 los cálculos del Convolucionador reciben prioridad para que no hagan que el sonido se
  entrecorte en un equipo ocupado.
- Acepta archivos de uno, dos o cuatro canales.
- A 48 kHz, un archivo puede durar hasta unos 5,5 segundos. Eso sobra para corrección.
- Si el archivo incluye un retardo, el sonido se retrasa lo mismo. Esto puede ser un problema con vídeo.
