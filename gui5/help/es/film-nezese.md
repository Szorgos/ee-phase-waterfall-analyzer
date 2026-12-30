---
id: film-nezese
title: "Ver películas"
lang: es
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [película, serie, episodio, temporada, vídeo, subtítulos, pista de audio, imagen, marcador, repetición, temporizador, ventana pequeña]
phrases: [no empieza el siguiente episodio, dos subtítulos a la vez, la película está oscura, bandas negras en la imagen, voces bajas en la película, parar al dormirme, repetir una escena, otro audio para la película, subtítulos más grandes]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 049115a
source: 4bbbbe7155c3
---

**En resumen:** las películas se ven en la página [En reproducción](ui:nav.cover), y tu EQ y tu corrección también actúan sobre su sonido. Todo lo demás está tras los botones de la imagen.

## Pasos
1. Abre la película con el botón [Abrir](ui:video.open) de la barra inferior, o arrástrala a la ventana.
2. Mueve el ratón sobre la imagen: aparecen los botones. Desaparecen a los pocos segundos.
3. Haz clic en un botón y ajusta en su página lo que quieras. Esc cierra la página.

Solo se ven las filas que tu equipo y el motor admiten.

## Ver una serie
- **Haz clic en un episodio:** las demás películas de la carpeta también pasan a la [Cola de reproducción](ui:queue.title), en orden.
- **Al final, el siguiente empieza solo** si los nombres de los archivos muestran que continúa la misma serie: por ejemplo, S01E02, 1x02 o «Parte 2». En los últimos diez segundos, una tarjeta en la esquina de la imagen muestra lo que viene. [Reproducir ahora](ui:video.playNow) lo inicia enseguida; tras [Cancelar](ui:common.cancel), el programa se detiene al final de este episodio. Con películas sueltas siempre se detiene al final.
- **Cambia de episodio cuando quieras:** con los botones [Siguiente](ui:np.next) y [Anterior](ui:np.prev), o con Mayús+N y Mayús+P.
- **El idioma del audio y de los subtítulos se mantiene:** lo que eliges en un episodio vale también para los demás, si tienen una pista así.

## Subtítulos
- **Aspecto:** elige uno de los tres estilos listos, o con [Propio](ui:video.st.custom) ajusta tú la letra, el color, el contorno y el fondo. El aspecto vale para todas las películas; los subtítulos con formato conservan el suyo.
- **[Segundo subtítulo](ui:video.sub2):** dos idiomas a la vez. Los subtítulos de imagen no pueden ser el segundo.
- **[Leer los subtítulos](ui:video.read):** el texto de la película en una lista, con buscador. Haz clic en una línea y la película salta allí. En una película larga el texto se carga poco a poco. Si se interrumpe, empiézalo de nuevo con el botón [Reintentar](ui:chart.retry). Los subtítulos de imagen no tienen texto que leer.
- **[Ajustar de oído](ui:video.alignTitle):** si los subtítulos no coinciden, haz clic en la línea que estás oyendo.

## Pista de audio
- **[Modo nocturno](ui:video.night):** las voces bajas suben y las explosiones bajan. Lo hace el módulo [Compresor](ui:mod.compressor). Si el [Limitador](ui:mod.limiter) estaba apagado, el programa lo enciende para que el sonido no distorsione. Vale para todas las películas y no cambia tus propios ajustes del compresor. Si tocas el Compresor durante una película, el modo se apaga.
- **[Archivo de audio aparte para la película…](ui:video.audioFile):** por ejemplo, otro idioma de otro archivo. La X devuelve el audio de la película. El programa también usará ese archivo la próxima vez con esta película. Con un archivo MP3, el sonido puede llegar unos 25 milisegundos tarde; si te molesta, ajústalo en la fila [Sonido retrasado / adelantado](ui:video.audioDelay).
- **[Canales](ui:os.tab):** está en [Más ajustes](ui:eq.moreMenu). En una película con dos idiomas puedes elegir aquí el lado izquierdo o el derecho. También puedes intercambiar los lados o elegir [Mono](ui:video.ch.mono). Con sonido multicanal esta parte no aparece.
- **[Sonido retrasado / adelantado](ui:video.audioDelay):** solo hace falta con películas defectuosas o con un archivo de audio aparte; el programa compensa su propio retardo.

## Imagen
- **[Recortar bandas negras](ui:video.crop):** quita los bordes negros que forman parte de la imagen.
- **[Ajuste fino de imagen](ui:video.fine):** brillo, contraste, saturación y gamma. La [Línea Antes / Después](ui:video.compareLine) muestra el original a la izquierda y tu ajuste a la derecha, y mientras tanto detiene la película. Puedes arrastrar la línea.
- **[Recordar para esta película](ui:video.keepPicture):** sin esto, el ajuste fino solo dura hasta el final de la película.

## Capítulos y marcadores
[Marcador aquí](ui:video.markHere) recuerda el punto. Los marcadores están en el botón [Capítulos](ui:video.chapters), con una imagen; puedes cambiarles el nombre y eliminarlos. En la línea de tiempo los señala un pequeño rombo.

## Más
- **[Ventana pequeña](ui:video.mini):** la película se ve en una ventana pequeña aparte, por encima de los demás programas; la recuperas con el botón que aparece en el lugar de la imagen. En algunos escritorios Linux no puede quedarse encima, y el programa te avisa.
- **[Repetir un fragmento](ui:video.loop):** el primer clic es el inicio del fragmento y el segundo, el final. Puedes arrastrar los dos tiradores de la línea de tiempo. El tercer clic lo termina. El programa no lo recuerda.
- **[Temporizador para dormir](ui:video.sleep):** la reproducción se detiene tras el tiempo elegido. Avisa un minuto antes, y con un botón puedes alargarlo.
- **[Detener al final de la película](ui:video.stopAtEnd):** el siguiente elemento de la cola no empieza.
- **Teclas durante la película:** Espacio: pausa, ← y →: 5 segundos, F: pantalla completa, K: ventana pequeña, C: subtítulos, D: segundo subtítulo, T: leer los subtítulos, E: Antes / Después, N: modo nocturno, J: marcador, R: repetición, M: silenciar, S: captura.
- Puedes cambiarlas todas en la página [Ajustes](ui:nav.settings) → [Atajos de teclado](ui:keys.title).

## Errores frecuentes
- **No empieza el siguiente episodio.** El orden no se deduce de los nombres de los archivos, o falta un episodio. El botón [Siguiente](ui:np.next) funciona igualmente.
- **La banda negra no desaparece.** Si la película es más ancha que la pantalla, la banda no forma parte de ella. En la fila [Relación de aspecto](ui:video.aspect) ayuda [Rellenar](ui:video.aspect.fill), pero recorta los bordes de la imagen.
- **El segundo subtítulo está arriba.** Si el primero tiene formato o es una imagen, se taparían.
- **Vuelve a sonar el audio de la película.** El archivo de audio aparte se movió o se eliminó.
- **En Linux, una película a 60 fps no se ve lo bastante fluida.** En la sesión X11, más antigua, pueden perderse algunos fotogramas; el sonido sigue sincronizado. En una sesión Wayland puede ir más fluida.

## Vídeo en Mac
- El vídeo en Mac todavía es experimental. Necesita un paquete aparte; la música suena sin él.
- Si falta el paquete, el botón [Obtener el paquete…](ui:video.pkg.get) muestra qué hacer. Más tarde lo encuentras en [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer).
- **La película no se inicia y el mensaje habla del crossover.** El crossover activo no actúa sobre el sonido de la película, así que el tweeter recibiría también los graves. Primero conecta un altavoz de rango completo o unos auriculares, y selecciónalos también como salida del sistema. Solo entonces desactiva el crossover.

## Límites
- Los marcadores y los ajustes recordados solo existen en este equipo.
- En las películas abiertas desde una dirección de red, los marcadores solo duran hasta que cierras el programa y los ajustes no se recuerdan. Sus subtítulos no se pueden leer completos, y el programa no busca bandas negras.
- Los ajustes no cambian el archivo de la película.
