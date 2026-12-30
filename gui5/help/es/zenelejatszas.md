---
id: zenelejatszas
title: "Reproducir música desde tus propias carpetas"
lang: es
group: kezdo
order: 4
platforms: [linux, pi, windows, macos]
keywords: [biblioteca, carpeta, álbum, NAS, FLAC, MP3, cola]
phrases: [dónde añado mi música, reproducir mi propia música, añadir una carpeta, reproducir mp3, música en disco externo]
related: [internetradio, nem-szol-semmi, mashogy-szol]
checked: 15b7bf5
source: c6caec9890a0
---

**En resumen:** dile al programa dónde está tu música y la reproducirá ordenada por álbum.

## ¿Para qué sirve?
Aqulify tiene su propio reproductor. No necesitas otro programa y tus ajustes de sonido también funcionan aquí.

## Cuándo usarlo
Si tu música está guardada en archivos en el ordenador, en un disco externo o en almacenamiento en red. Si escuchas en un
navegador o en una app de música, no necesitas esto: el programa trata su sonido sin pasos extra.

## Pasos
1. Abre la pestaña [Biblioteca](ui:view.library) y pulsa [Carpetas de música y cine](ui:lib.roots).
2. Pulsa [Carpeta de este equipo…](ui:library.btnBrowseFolder) y elige la carpeta. Si no ves este botón, usa
   [Carpeta del equipo que reproduce…](ui:library.browseBtn).
3. Pulsa [Guardar](ui:library.btnSave). El programa recorre la carpeta; con una colección grande tarda un poco.
4. En la pestaña [Álbumes](ui:lib.albums) haz clic en un álbum y luego en [Reproducir](ui:lib.play) a su lado. Si prefieres
   mirar por carpetas, elige la pestaña [Carpetas](ui:lib.folders).
5. Usa la barra inferior de la ventana para pausar, pasar de pista y ajustar el volumen.

Para escuchar algo más después de un álbum, haz clic en el siguiente y pulsa [Añadir a la cola](ui:lib.playLast). La **cola**
es la lista de pistas que vienen a continuación.

## ¿Qué vas a oír?
Tu propia música, con los ajustes de sonido que hayas activado.

## Errores frecuentes
- **La biblioteca está vacía.** Si no añadiste ninguna carpeta, el programa mira en la carpeta Música del sistema. Si tu
  música está en otro sitio, añade esa carpeta.
- **Copiaste un álbum nuevo y no aparece.** Pulsa [Reexplorar](ui:library.btnRescan) en la ventana
  [Carpetas de música y cine](ui:lib.roots).
- **En macOS no se puede leer la carpeta.** Permítelo aquí: Ajustes del Sistema → Privacidad y seguridad → Archivos y
  carpetas.
- **El almacenamiento en red (NAS) no aparece.** Conéctalo primero en el sistema: como unidad de red en Windows o montado en
  el sistema de archivos en Linux y Raspberry Pi.
- **El disco externo se duerme o la red va lenta y la música se entrecorta.** En la pestaña
  [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer) activa
  [Cargar la pista en la memoria](ui:ao.preload) (en [Más ajustes](ui:set.more)). La pista actual se carga en la memoria
  mientras suena, y después la siguiente de la cola. Juntas ocupan como máximo una octava parte de la memoria del equipo, y
  nunca más de 2 GB. Lo que no cabe suena desde su sitio original.

## Límites
- Formatos admitidos: FLAC, WAV, AIFF, ALAC, MP3, AAC, Ogg Vorbis, Opus, WavPack y DSD.
- No reproduce archivos protegidos contra copia comprados en una tienda.
