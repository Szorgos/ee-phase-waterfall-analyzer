---
id: zenetar
title: "La biblioteca: álbumes, carpetas, cola"
lang: es
group: zene
order: 1
platforms: [linux, pi, windows, macos]
keywords: [biblioteca, álbum, carpeta, cola, NAS, reexplorar]
phrases: [no aparece el álbum nuevo, faltan canciones, buscar mis álbumes, álbumes en orden incorrecto, el álbum sale dividido]
related: [zenelejatszas, listak-okos-listak, most-szol-jelut]
checked: 15b7bf5
source: 5abb3a05dda1
---

**En resumen:** aquí encuentras tu propia música por álbum y por carpeta, y preparas lo que suena a continuación.

## ¿Para qué sirve?
El programa recorre las carpetas que le diste y ordena los archivos por los datos guardados en ellos (artista, álbum,
título). No mueve ni modifica tus archivos.

## Cuándo usarlo
Si tienes música en archivos en el ordenador, en un disco externo o en almacenamiento en red.

## Las pestañas
- [Álbumes](ui:lib.albums) – con carátulas. Es la forma más cómoda de explorar.
- [Carpetas](ui:lib.folders) – tal como están en el disco. Útil cuando los archivos tienen pocos datos. Haz clic en una
  carpeta para abrirla; a la derecha ves su nombre y dónde estás. [Atrás](ui:lib.back) sube un nivel.
- [Listas de reproducción](ui:lib.lists) – tus propias listas. Las listas inteligentes van arriba y las tuyas debajo. La que
  pulses se abre a la derecha.
- [Cola](ui:lib.queue) – las pistas que sonarán después. Una franja sobre la lista muestra toda la cola.
- [Radio](ui:lib.radio) – emisoras por internet, una tarjeta para cada una.

## Pasos
1. Abre la página [Biblioteca](ui:view.library).
2. Haz clic en un álbum. Sus pistas aparecen al lado. El botón [Reproducir](ui:lib.play) lo inicia y sustituye la cola
   actual.
3. Si no quieres interrumpir la música, pulsa [Añadir a la cola](ui:lib.playLast). Debajo está también
   [Reproducir siguiente](ui:lib.playNext): suena justo después de la pista actual.
4. En la pestaña [Cola](ui:lib.queue) puedes reordenar o vaciar la cola. Los botones de orden aparecen al señalar una pista
   con el ratón o moverte con el teclado.
5. Si te gusta la selección, pulsa [Guardar como lista de reproducción](ui:lib.saveAsList).

Puedes añadir una carpeta nueva en la ventana [Carpetas de música](ui:lib.roots).

## ¿Qué vas a oír?
Tu música, en orden. Dentro de un álbum, las pistas se suceden sin pausa si tienen la misma frecuencia de muestreo.

## Errores frecuentes
- **Un álbum nuevo no aparece.** En la ventana [Carpetas de música](ui:lib.roots), pulsa [Reexplorar](ui:library.btnRescan).
- **Un álbum aparece en varios trozos.** El nombre del álbum o del artista difiere entre los archivos. Un editor de etiquetas
  puede arreglarlo.
- **Faltan algunas pistas.** El programa salta los archivos dañados o ilegibles e indica cuántos fueron.

## Límites
- El almacenamiento en red (NAS) debe conectarse primero en el sistema operativo.
- Si no indicas ninguna carpeta, el programa busca en la carpeta Música del sistema.
- La biblioteca pertenece al equipo que ejecuta Aqulify. Desde un teléfono ves la misma.
