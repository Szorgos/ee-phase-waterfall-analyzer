---
id: dsd
title: "Reproducir archivos DSD"
lang: es
group: beallitasok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [DSD, DoP, DSF, DFF, SACD, DAC]
phrases: [no se reproduce el archivo dsd, reproducir imagen sacd, el dac no muestra dsd]
related: [kizarolagos-mod-asio, felmintavetelezes, zenelejatszas]
checked: 15b7bf5
source: c9c898682624
---

**En resumen:** los archivos DSD suenan sin configurar nada; si tu DAC admite DSD, también puede recibirlos sin conversión.

## ¿Para qué sirve?
**DSD** es un formato de audio distinto del habitual (**PCM**). También lo usaba el Super Audio CD. Por defecto el programa
lo convierte a PCM, así que suena en cualquier dispositivo y el EQ actúa sobre él.

## Cuándo usarlo
Usa la reproducción directa, llamada nativa, si tienes archivos DSD (.dsf o .dff) y la descripción de tu DAC menciona DSD.

## Pasos
1. Activa el modo exclusivo en la pestaña [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer). En Windows también
   sirve ASIO.
2. **Baja el volumen** en el amplificador.
3. Activa [DSD nativo (DoP)](ui:ao.dsdDop) (en [Más ajustes](ui:set.more)) y lee el aviso.
4. Inicia un archivo DSD. Si oyes música, todo está bien.
5. Si oyes ruido fuerte, páralo de inmediato y desactiva la opción. El DAC no reconoce este formato.

## ¿Qué vas a oír?
Es poco probable que notes diferencia entre ambos caminos. Sin embargo, la pantalla del DAC puede mostrar DSD.

## Errores frecuentes
- **El EQ no tiene efecto.** Con DSD nativo se omiten el EQ y todos los módulos. Si quieres usar el EQ, desactiva esta
  opción.
- **El volumen no hace nada.** Usa el volumen del DAC o del amplificador.
- **El interruptor está gris.** Solo se puede usar en modo exclusivo o con ASIO.

## Límites
- En macOS, el DSD se convierte siempre a PCM; allí no hay reproducción nativa.
- El tipo más grande, DSD1024, se reproduce convertido a PCM.
- Si el DAC no acepta la frecuencia del archivo, el programa convierte a PCM y muestra el motivo.
