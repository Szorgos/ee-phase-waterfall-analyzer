---
id: most-szol-jelut
title: "En reproducción y la ruta de señal"
lang: es
group: zene
order: 5
platforms: [linux, pi, windows, macos]
keywords: [en reproducción, carátula, ruta de señal, bit-perfecto, formato]
phrases: [qué está sonando, algo cambia el sonido, reproducir en calidad original, dónde se ve el formato, carátula del álbum]
related: [dalszoveg, zenelejatszas, hangeszkoz-puffer, felmintavetelezes]
checked: 15b7bf5
source: ad26840f8d26
---

**En resumen:** una página muestra qué está sonando y cómo llega el sonido del archivo a la tarjeta de sonido.

## ¿Para qué sirve?
La página [En reproducción](ui:nav.cover) muestra la carátula, los datos de la pista y los módulos de sonido activos. La
**ruta de señal** muestra qué le ocurre al sonido por el camino.

## Cuándo usarlo
Como fondo agradable mientras escuchas. Mira la ruta de señal si dudas de si algo cambia el sonido o si parece salir por el
sitio equivocado.

## Pasos
1. Elige [En reproducción](ui:nav.cover) en el menú.
2. En la tarjeta [Sonido](ui:view.sound), un clic activa o desactiva un módulo.
3. Abre la tarjeta con [Desplegar](ui:np.dspExpand) y busca la sección [Ruta de señal activa](ui:sig.title).
4. Léela de izquierda a derecha: [Fuente](ui:sig.source), [DSP](ui:sig.dsp), [Salida](ui:sig.output).

## ¿Qué significa cada parte?
- [Fuente](ui:sig.source) – de dónde viene el sonido y cuál es su frecuencia de muestreo.
- [DSP](ui:sig.dsp) – cuántos módulos modifican el sonido. Si ninguno lo hace y la frecuencia de muestreo tampoco cambia,
  puedes ver [Bit-perfecto](ui:sig.bitperfect).
- [Salida](ui:sig.output) – qué dispositivo está sonando y qué recibe.

**Bit-perfecto** significa que el programa no cambia ni un solo número de tus datos de audio.

## Errores frecuentes
- **Piensas que todo lo que no sea bit-perfecto es malo.** Si activas el EQ, el sonido cambia a propósito. Ese es su
  trabajo.
- **Usas un dispositivo Bluetooth.** Bluetooth comprime el sonido. La ruta de señal lo indica aparte.
- **No hay carátula.** En la pestaña [Ajustes](ui:nav.settings) → [General](ui:dev.tabGeneral), dentro de
  [Más ajustes](ui:set.more), puedes activar [Buscar carátulas en internet](ui:covsrch.toggle).

## Límites
- Al buscar una carátula, el artista, álbum y título se envían a una base de datos abierta en internet. Si no lo quieres,
  déjalo desactivado.
- La ruta de señal muestra la parte que conoce el programa. No puede ver qué hacen con el sonido la tarjeta o el
  amplificador.
