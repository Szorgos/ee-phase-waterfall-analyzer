---
id: meres-vizeses
title: "La cascada de medición: qué muestra y para qué sirve"
lang: es
group: meres
order: 1.7
platforms: [linux, pi, windows, macos]
keywords: [cascada, medición, caída, cresta, corte, CSD, girar, punto de vista]
phrases: [qué significan las crestas en la medición, imagen tridimensional de mi sala, por qué se alargan los graves, cascada en la medición de sala]
related: [zaj-zenges, lecsenges-ajanlas, gorbek-olvasasa, grafikon-tartomany]
checked: b7e9c07
source: 7ced73776696
---

**En resumen:** muestra cómo se apagan los sonidos en tu sala después de detenerse el tono de prueba.

## ¿Qué muestra?
Una imagen tridimensional que puedes **girar**. Los sonidos van de graves a la izquierda a agudos a la derecha. La altura es
el volumen. La imagen está hecha de cortes: el primer instante está al fondo y cada corte más cercano a ti es un poco
posterior.

Donde la superficie cae rápido, el sonido muere pronto. Donde una **cresta** larga avanza hacia ti, esa nota resuena durante
mucho tiempo.

Con el interruptor [Color](ui:csd.color) eliges qué representa el color: la fuerza del sonido o el tiempo transcurrido.

No es lo mismo que la cascada 3D de la página Sonido. Aquella muestra tu música en directo; esta muestra tu sala a partir de
una medición.

## Pasos
1. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen).
2. Elige arriba la página [Caída](ui:meas.page.decay) y luego la vista [Cascada](ui:meas.view.csd).
3. Pulsa [Rango](ui:chart.range), elige [Graves (10–200 Hz)](ui:chart.range.bass) y busca la cresta más larga.
4. Mueve el cursor sobre ella: el programa muestra la frecuencia, el tiempo y el nivel.

## Girar la imagen
- **Arrastrar con el ratón:** girar. **Rueda del ratón:** zoom. **Mayús + arrastrar:** mover.
- [Frontal](ui:wf3d.view.front): así empieza la imagen y es la más fácil de leer.
- [Lateral](ui:wf3d.view.side): muestra bien cuánto dura cada nota.
- [Superior](ui:wf3d.view.top): se parece al espectrograma.
- [Restablecer vista](ui:wf3d.home) o doble clic: vuelve a la vista inicial.
- **Con el teclado:** las flechas giran, + y − hacen zoom, Inicio restablece.

En [Dibujo](ui:wf3d.style) puedes elegir el aspecto de la superficie: [Cortinas](ui:wf3d.style.curtains),
[Superficie suave](ui:wf3d.style.surface) o [Solo líneas](ui:wf3d.style.lines).

El programa recuerda desde dónde miraste por última vez. Girar solo cambia la imagen, no la medición.

## ¿Para qué sirve?
- Muestra de un vistazo qué nota grave resuena más tiempo.
- Ayuda a entender por qué una nota retumba incluso donde la respuesta en frecuencia no destaca.
- Para comparar dos mediciones cuando cambiaste algo en la sala entre medias. Pon el mismo rango en ambas.

## ¿Para qué no sirve?
- **Lectura exacta.** Es difícil leer números de una imagen tridimensional, y los cortes delanteros pueden tapar los
  traseros. Usa para eso [Espectrograma](ui:meas.view.spectrogram) y [Respuesta en frecuencia](ui:meas.view.response).
- **Reconocer ruido.** El ruido constante también parece una cresta larga. La vista [Ruido o resonancia](ui:meas.view.noise)
  separa ambos.
- **Decidir si tu sala es buena.** La vista [Tiempos de reverberación](ui:meas.view.acoustics) te da un número para eso.
- **Comprobar la corrección.** El efecto del EQ se ve con una medición nueva.

## Errores frecuentes
- **Te asustan las crestas en los graves.** En una sala de estar las notas graves suelen durar más que las agudas.
- **Comparas dos imágenes con distinta escala o desde distintos ángulos.** La misma sala se ve entonces muy diferente.

## Límites
- En los graves la imagen solo puede mostrar el tiempo borroso. No tomes en serio diferencias de unas pocas centésimas de
  segundo allí.
- Por debajo del nivel de ruido de la medición ya no ves la sala, sino el ruido de fondo.
- Si el equipo no tiene aceleración 3D, o si la cascada de la página Sonido está en 2D, ves una imagen fija de frente.
