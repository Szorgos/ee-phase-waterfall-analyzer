---
id: zaj-zenges
title: "Espectrograma: ¿qué es ruido y qué es resonancia?"
lang: es
group: meres
order: 1.6
platforms: [linux, pi, windows, macos]
keywords: [espectrograma, ruido, resonancia, franja, zumbido, caída]
phrases: [hay una franja en el espectrograma, es ruido o resuena mi sala, imagen en color de la medición, una nota grave sigue zumbando]
related: [lecsenges-ajanlas, meres-vizeses, brumm-zaj, grafikon-tartomany]
checked: b7e9c07
source: 61e15beb2484
---

**En resumen:** lo que dura de principio a fin es ruido. Lo que se apaga despacio tras el sonido es tu sala resonando. Ambos
necesitan soluciones distintas.

## ¿Qué muestra?
En la vista [Espectrograma](ui:meas.view.spectrogram), los sonidos van de graves a la izquierda a agudos a la derecha, y **el
tiempo pasa de arriba hacia abajo**. Parece como si el sonido escurriera por la imagen.

El color muestra cuán fuerte es el sonido ahí. Por defecto ves tonos de un solo marrón. Con tema claro, más oscuro significa
más fuerte; con tema oscuro, más claro significa más fuerte. La barra de color junto a la imagen indica cuántos dB representa
cada tono. Si te resultan más fáciles de leer varios colores, elige [Colorido](ui:spec.scale.multi) en
[Colores](ui:spec.scale).

## Cómo distinguirlos
- **Una franja vertical que no acaba nunca: ruido constante.** Recorre la imagen de arriba abajo y su tono apenas cambia. Está
  ahí incluso antes del sonido de prueba. Si aparece en 50 o 60 Hz o un múltiplo, probablemente es zumbido de red.
- **Una lengua que baja y se desvanece: resonancia.** Empieza con el sonido y se va apagando despacio. Cuanto más larga es la
  lengua, más tiempo queda esa nota en la sala.
- **Zona rayada:** ahí el programa no puede saberlo. No se inventa un resultado.

El interruptor [Dónde es más fuerte](ui:spec.peaks) dibuja una línea sobre la imagen: para cada nota muestra el instante en
que sonó más fuerte.

La imagen más pequeña de la vista [Ruido o resonancia](ui:meas.view.noise) se lee igual.

## Pasos
1. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen).
2. Elige arriba la página [Caída](ui:meas.page.decay) y luego la vista [Espectrograma](ui:meas.view.spectrogram).
3. Pulsa el botón [Graves (10–200 Hz)](ui:spec.band.low). La mayor parte de los problemas están en esta zona.
4. Mueve el cursor a una franja o lengua: el programa muestra frecuencia, tiempo y nivel.
5. La lista de la vista [Ruido o resonancia](ui:meas.view.noise) también te dice en números qué nota es cada cosa.

## Si es ruido
- Busca su origen: un ventilador, la nevera, un ordenador, una fuente de alimentación. Apágalos uno por uno y mide de nuevo.
- El zumbido de red suele llegar por el cable, no por el aire. El artículo **Zumbido y ruido** te da los pasos.
- No lo arregles con el EQ. El ruido no forma parte de tu música, pero el filtro también recortaría la música.

## Si es resonancia
- La sala la añade a la música. Cortinas y alfombras hacen poco en notas graves; allí ayudan más absorbentes gruesos.
- El EQ no acorta la resonancia. Pero si baja una nota que se volvió demasiado fuerte, la resonancia también suena más baja y
  molesta menos.
- Los altavoces y el punto de escucha también importan: en otro sitio se refuerzan otras notas. El programa no elige un sitio
  por ti, pero en la página [Plano de sala](ui:meas.page.plan) calcula lo que quieras probar.

## Errores frecuentes
- **Quieres quitar todas las lenguas.** Algo resuena en toda sala. Lo importante es lo que es largo y fuerte a la vez.
- **Tomas la franja más ancha por la más fuerte.** El nivel está en el color, no en la anchura.

## Límites
- Para las notas más graves el tiempo sale borroso en la imagen. Incluso un sonido corto parece allí más largo.
- Si el silencio previo a la medición no está en la grabación, cuesta más reconocer el ruido. Una nueva medición lo mostrará.
