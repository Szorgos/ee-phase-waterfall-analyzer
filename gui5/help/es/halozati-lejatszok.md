---
id: halozati-lejatszok
title: "Enviar música a un reproductor de red"
lang: es
group: zene
order: 4
platforms: [linux, pi, windows, macos]
keywords: [reproductor de red, streamer, DLNA, UPnP, amplificador]
phrases: [enviar música a mi amplificador, reproducir en altavoz wifi, amplificador de red, altavoz inteligente, reproducir en el salón]
related: [zenetar, halozati-vevo-upnp, nem-szol-semmi]
checked: 15b7bf5
source: 32105a4725e8
---

**En resumen:** tu biblioteca puede sonar también en otro dispositivo, como un amplificador de red. Esta función es
experimental.

## ¿Para qué sirve?
Muchos amplificadores y reproductores de red pueden recibir música de la red doméstica. Aquí Aqulify actúa como mando a
distancia: le dice al dispositivo qué reproducir y el dispositivo descarga el **archivo original** desde tu equipo.

## Cuándo usarlo
Si tu mejor equipo de sonido está conectado a un reproductor de red, pero tu música está en el ordenador.

## Pasos
1. Enciende el reproductor y asegúrate de que esté en la misma red que tu equipo.
2. Abajo en la ventana, en la barra del reproductor, abre [¿Dónde reproducir?](ui:streamer.where).
3. Pulsa [Buscar](ui:ao.streamersSearch).
4. Elige el dispositivo de la lista.
5. Inicia un álbum en la página [Biblioteca](ui:view.library).
6. Para volver, elige [Este equipo](ui:streamer.thisDevice) en el mismo sitio.

## ¿Qué vas a oír?
La música en el otro dispositivo, con el sonido propio de ese dispositivo.

## Errores frecuentes
- **La música no empieza.** Lo más frecuente es que el cortafuegos del equipo lo bloquee. Permite el puerto TCP 47825 en la
  red doméstica.
- **El EQ no hace nada.** El dispositivo recibe el archivo original, así que los ajustes de sonido de Aqulify no se aplican
  allí.
- **Se salta una pista.** El dispositivo no conoce ese formato. El programa indica cuál se saltó.
- **Otra app tomó el control del dispositivo.** Puedes recuperarlo con el botón de reproducción.

## Límites
- Solo se puede enviar la cola de la biblioteca. La radio y el sonido de otros programas no.
- El programa puede ver algunos dispositivos pero no controlarlos. Estos muestran el texto
  [solo detección](ui:streamer.discoveryOnly).
- La transferencia en la red doméstica no está cifrada. No la uses en una red pública.
