---
id: elo-spektrogram
title: "Espectrograma: la música vista desde arriba"
lang: es
group: hangzas
order: 22
platforms: [linux, pi, windows, macos]
keywords: [espectrograma, espectro, tono, vista superior, tiempo, mapa de calor, detener imagen]
phrases: [imagen de la música desde arriba, qué significan los colores, dónde están los graves en la imagen, activar vista oculta]
related: [vizeses, grafikon-kezelese, latvany-nezet, zaj-zenges]
checked: e0ae9da3
source: 0026e3da8492
---

**En resumen:** muestra en directo los últimos 15 segundos de la música: cuándo, cuán altos y cuán fuertes fueron los
sonidos.

## ¿Cómo se activa?
La vista está oculta por defecto.
1. Abre la página [Sonido](ui:view.sound).
2. En el menú «…» junto al selector de perfiles elige [Vista de espectrograma](ui:sgram.menu). La vista se abre y su
   pestaña queda junto a las demás.
3. Puedes ocultarla en el mismo sitio. El programa recuerda tu elección.

## ¿Qué ves?
- **Tiempo de izquierda a derecha:** el borde derecho es lo que suena ahora, el izquierdo es hace 15 segundos.
- **Tono de abajo hacia arriba:** graves abajo, platillos y siseos arriba.
- **El color es el nivel:** la escala está sobre la imagen, entre [Suave](ui:sgram.quiet) y [Fuerte](ui:sgram.loud). En tema
  claro las partes más fuertes son más oscuras; en tema oscuro, más brillantes.

Una nota sostenida es una línea horizontal; un golpe de tambor, una vertical. Líneas paralelas unas sobre otras son los
armónicos de una nota.

## Pasos
1. Pon algo de música.
2. Señala la imagen: aparecen el tiempo, la altura y el nivel. Con el teclado las flechas avanzan paso a paso y Mayús da
   pasos más grandes.
3. Usa [Detener imagen](ui:sgram.freeze) para mirar los detalles con calma. La música sigue sonando. Tras
   [Reanudar imagen](ui:sgram.resume), el tiempo que saltaste queda vacío.
4. Haz clic en [Pantalla completa](ui:analog.fullscreen.enter) o doble clic en la imagen para ampliarla.

## ¿Qué vas a oír?
Nada. Es solo una imagen; no cambia el sonido.

## Problemas frecuentes
- **La imagen está vacía.** No suena música o no hay conexión con el motor; el texto del centro te dice qué ocurre.
- **Se mueve poco, a saltos.** En tu sistema está activado el movimiento reducido.

## Límites
- Muestra el sonido que sale del programa, izquierda y derecha juntas. No muestra el sonido de tu sala.
- El nivel está en dBFS: 0 dB es el límite superior de la señal digital. Es una guía, no una medición precisa.
- Para notas muy graves la imagen es más gruesa.
