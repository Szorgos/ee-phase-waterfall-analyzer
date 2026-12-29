---
id: vizeses
title: "Cascada 3D: una imagen de la música"
lang: es
group: hangzas
order: 19
platforms: [linux, pi, windows, macos]
keywords: [cascada, espectro, 3D, visual, tarjeta gráfica]
phrases: [vista tridimensional, imagen en movimiento de la música, montañas de colores]
related: [grafikon-kezelese, analog-nezet, torz-vagy-recseg, meres-vizeses]
checked: 15b7bf5
source: f37460bed102
---

**En resumen:** muestra en directo qué sonidos graves y agudos están sonando y qué pasó en los últimos segundos.

## ¿Qué muestra?
Los sonidos van de graves a la izquierda a agudos a la derecha. Cuanto más alto es un pico, más fuerte suena la música ahí.
Las filas de la imagen muestran un instante de la música tras otro. Con el botón de flujo sobre la imagen eliges si lo más
reciente aparece delante o detrás.

## Cuándo usarlo
- Para ver qué está sonando: dónde están los graves, dónde está la voz, hasta dónde llegan los agudos.
- Si simplemente quieres una bonita imagen en movimiento con tu música.

No cambia el sonido.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige arriba la vista [Cascada 3D](ui:ui5.stageWaterfall).
2. Pon algo de música.
3. Elige un nivel de calidad. [1 · 2D](ui:wf.lv1) es una imagen sencilla y plana; [4 · 3D máxima definición](ui:wf.lv4) es la
   más detallada.
4. Cambia el aspecto con el botón [Ajustes](ui:nav.settings) encima de la imagen:
   - [Tiempo:](ui:strip.time) – cuánto tiempo hacia atrás muestra;
   - [Desvanecimiento:](ui:strip.fade) – cuánto se atenúa la imagen;
   - punto de vista – en ángulo desde delante, de lado o desde arriba.

Para desactivarla, usa el botón [Visualización: SÍ](ui:wf.on).

## En qué fijarte
- **Picos altos a la izquierda que bajan despacio:** graves fuertes o graves que retumban largo tiempo.
- **La imagen se corta de golpe en un punto:** la grabación termina ahí. Es frecuente en música comprimida y radio.
- **Una línea fina constante, incluso en silencio:** un zumbido, a menudo a 50 Hz, de la red eléctrica.

## ¿Qué vas a oír?
Nada. Es solo una imagen.

## Errores frecuentes
- **La imagen se queda quieta.** No suena música o el motor no está en marcha. Mira el estado en la esquina superior derecha.
- **Va a tirones o el equipo se calienta.** Elige [2 · 3D ahorro de energía](ui:wf.lv2) o [1 · 2D](ui:wf.lv1).
- **Solo se puede elegir 2D.** Tu ordenador o su controlador gráfico no puede mostrar la vista 3D. Esto no afecta al sonido.

## Límites
- No muestra el sonido de tu sala, solo lo que sale del programa. Para eso necesitas una medición de sala.
- Sirve para orientarse, no para medir con precisión.
