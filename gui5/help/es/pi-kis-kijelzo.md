---
id: pi-kis-kijelzo
title: "Raspberry Pi con pantalla pequeña"
lang: es
group: beallitasok
order: 8
platforms: [pi, linux]
keywords: [Raspberry Pi, pantalla pequeña, táctil, VU, magnetófono, giradiscos]
phrases: [pantalla táctil pequeña, pantalla raspberry, pantalla de 7 pulgadas, faltan menús en pantalla pequeña]
related: [analog-nezet, megjelenes-nyelv, vezerles-telefonrol]
checked: 15b7bf5
source: 133aa9622206
---

**En resumen:** en una pantalla táctil pequeña el programa cambia a una vista más sencilla: carátula, equipo analógico y
unos pocos botones grandes.

## ¿Para qué sirve?
En una pantalla del tamaño de la palma, la interfaz completa es demasiado pequeña para manejarla. La vista pequeña muestra
solo lo que necesita un reproductor en una estantería.

## Cuándo usarlo
Si conectaste una pantalla pequeña a la Raspberry Pi, por ejemplo 800×480. En una pantalla así se activa sola.

## Pasos
1. Inicia el programa en la Pi. En una pantalla pequeña la vista pequeña aparece de inmediato.
2. Desliza el equipo hacia un lado para cambiar a otro: [VU](ui:pi.machine.vu), [Magnetófono](ui:pi.machine.reel) o
   [Vinilo](ui:pi.machine.tt).
3. Abre la ventana [Ajustes de pantalla](ui:pi.settings) con el engranaje.
4. Elige un diseño: [Completa](ui:pi.preset.full), [Equipo y controles](ui:pi.preset.machineControls) o
   [Solo equipo](ui:pi.preset.machine).
5. Si no ves los botones, toca la pantalla. Vuelven a desaparecer pasados unos segundos.
6. El botón [Escritorio](ui:pi.desktop) cambia a la interfaz completa.

## ¿Qué vas a oír?
El mismo sonido. Es solo la imagen en la pantalla; tus ajustes de sonido siguen funcionando.

## Errores frecuentes
- **Quieres la vista pequeña también en una pantalla grande.** En la pestaña [Ajustes](ui:nav.settings) →
  [General](ui:dev.tabGeneral), bajo [Vista de pantalla pequeña (Pi)](ui:pi.mode.title), elige
  [Pantalla pequeña](ui:pi.mode.pi).
- **Hiciste la ventana pequeña y no cambia.** El programa mira el tamaño de la pantalla, no de la ventana.
- **Quieres cambiar un ajuste que no está aquí.** Pasa a la interfaz completa o usa la app del teléfono.

## Límites
- La vista pequeña no tiene editor de EQ ni medición.
- El cambio automático ocurre en pantallas de hasta unos 900×540.
- Puedes controlar una Pi sin pantalla desde tu teléfono.
