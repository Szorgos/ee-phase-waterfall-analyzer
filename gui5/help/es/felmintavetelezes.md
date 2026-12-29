---
id: felmintavetelezes
title: "Sobremuestreo"
lang: es
group: beallitasok
order: 4
platforms: [linux, pi, windows, macos]
keywords: [sobremuestreo, upsampling, frecuencia de muestreo, filtro, 96 kHz, DAC]
phrases: [sonido de mayor resolución, 96 en vez de 44100, escalar música, sonido hi-res, sobremuestreo]
related: [hangeszkoz-puffer, terhelesjelzo, most-szol-jelut]
checked: cad1727
source: bbf411c11e71
---

**En resumen:** convierte la música a una frecuencia de muestreo más alta antes de reproducirla. Viene activado en una
instalación nueva. No añade detalle nuevo y puedes desactivarlo en cualquier momento.

## ¿Para qué sirve?
Los DAC hacen este tipo de conversión ellos mismos, con un filtro más simple. Aquí el equipo hace lo mismo con más
precisión. Tiene sentido sobre todo con DAC antiguos y música a 44,1 kHz.

## Cuándo usarlo
Déjalo activado si tu equipo puede con ello. Si quieres que el archivo suene sin cambios, desactívalo.

## Pasos
1. Abre la pestaña [Ajustes](ui:nav.settings) → [Frecuencia de muestreo](ui:dev.tabRate).
2. En la lista [Regla](ui:ups.rule), mira qué está elegido. En una instalación nueva es
   [Síncrono: la mayor frecuencia de la misma familia del DAC (recomendado)](ui:ups.ruleSync). Trabaja con múltiplos enteros,
   por ejemplo 44,1 → 88,2 kHz.
3. Deja el resto de valores en sus predeterminados.
4. Inicia una pista y mira [Recorrido del audio](ui:ups.chainTitle): muestra en qué se convirtió qué.
5. Si no lo necesitas, elige [Desactivado](ui:ups.ruleOff).

Para el sonido del navegador y otros programas, usa el interruptor [Todo el audio (también del sistema)](ui:ups.systemAudio).

## ¿Qué vas a oír?
Con un DAC moderno, probablemente nada. Si notas alguna diferencia, será sutil, en los sonidos más agudos.

## Errores frecuentes
- **Esperas que el archivo pase a ser hi-res.** No añade nada que no esté en la grabación.
- **Tu equipo es lento y el sonido se entrecorta.** Elige un objetivo más bajo o desactívalo. El doble de frecuencia ya
  basta.
- **El sonido se retrasa respecto a un vídeo.** [Todo el audio (también del sistema)](ui:ups.systemAudio) añade unos
  100–1100 ms de retardo. Desactívalo para vídeo.
- **El DAC sigue mostrando la frecuencia original.** El sistema la convierte de vuelta. Usa modo exclusivo o, en Linux,
  [Seguir la fuente](ui:ao.rateFollow).

## Límites
- No convierte archivos DSD ni archivos por encima de 192 kHz.
- En Windows, [Todo el audio (también del sistema)](ui:ups.systemAudio) necesita además un cable de audio virtual aparte (un
  programa que parece una tarjeta de sonido). El instalador puede descargarlo e instalarlo si lo pides (unos 1,3 MB, un
  programa de otro fabricante); aparece tras reiniciar. Desinstalar Aqulify no lo elimina. Al activarlo, Aqulify lo pone
  como salida de Windows y al desactivarlo restaura la anterior.
- Por encima de 384 kHz el EQ y los demás módulos dejan de tener efecto.
