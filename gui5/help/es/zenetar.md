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
source: b016224504f0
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
- [Películas](ui:lib.filmsTitle) – las películas y series de tus carpetas. Solo aparece si tu equipo puede reproducir películas.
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

Puedes añadir una carpeta nueva en la ventana [Carpetas de música y cine](ui:lib.roots).

## Carpeta de red
1. Abre la ventana [Carpetas de música y cine](ui:lib.roots) y pulsa [Carpeta de red…](ui:library.btnNetwork).
2. **En Windows:** escribe la ruta de la carpeta compartida, por ejemplo `\\SERVIDOR\Carpeta`. Ábrela primero en el
   Explorador de archivos para que Windows recuerde el inicio de sesión.
3. **En Linux y macOS:** conecta primero el almacenamiento en red en el sistema y escribe luego la ruta de la carpeta
   montada (`/run/media/…`, `/mnt/…` o `/Volumes/…`).
4. Pulsa [Añadir](ui:library.btnAdd) y después [Guardar](ui:library.btnSave).

## El menú y varios elementos a la vez
- **Menú:** haz clic derecho en una carpeta, un álbum, una pista o una película. El botón de tres puntos y la tecla de menú
  del teclado abren el mismo menú.
- **Seleccionar:** Ctrl + clic selecciona uno a uno, Mayús + clic un tramo entero. Una barra en la parte inferior los
  reproduce o los añade a la cola o a una lista. Esc sale de la selección.

## Películas
- **[Estantes](ui:lib.viewShelves):** primero las películas a medias, luego las series y las demás películas. Haz clic en una serie para
  ver sus episodios y seguir donde lo dejaste.
- **[Lista](ui:lib.viewList):** a la izquierda todas las películas y series, a la derecha la elegida con una imagen grande.
- **[Por carpetas](ui:lib.viewFolders):** tal como están en el disco.
- **Por dónde vas:** el programa recuerda las películas que terminas. Si ya has visto algo en otro sitio, elige en su menú
  [Marcar como visto](ui:lib.markWatched); [Marcar como no visto](ui:lib.markUnwatched) quita la marca. También sirve para una
  serie entera.
- El programa reconoce las series por los nombres de archivo, por ejemplo: S01E02 o Parte 2.

## ¿Qué vas a oír?
Tu música, en orden. Dentro de un álbum, las pistas se suceden sin pausa si tienen la misma frecuencia de muestreo.

## Errores frecuentes
- **Un álbum nuevo no aparece.** En la ventana [Carpetas de música y cine](ui:lib.roots), pulsa [Reexplorar](ui:library.btnRescan).
- **Un álbum aparece en varios trozos.** El nombre del álbum o del artista difiere entre los archivos. Un editor de etiquetas
  puede arreglarlo.
- **Los episodios de una serie aparecen como películas sueltas.** Los nombres de archivo no tienen un número reconocible.
  Cámbialos todos de la misma forma, por ejemplo: Título S01E02.
- **Faltan algunas pistas.** El programa salta los archivos dañados o ilegibles e indica cuántos fueron.

## Límites
- El almacenamiento en red (NAS) debe conectarse primero en el sistema operativo.
- Si no indicas ninguna carpeta, el programa busca en la carpeta Música del sistema.
- La biblioteca pertenece al equipo que ejecuta Aqulify. Desde un teléfono ves la misma.
