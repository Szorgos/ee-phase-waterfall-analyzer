---
id: film-nezese
title: "Ver películas"
lang: es
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [película, vídeo, subtítulos, pista de audio, imagen, marcador, repetición, temporizador, ventana pequeña]
phrases: [dos subtítulos a la vez, la película está oscura, bandas negras en la imagen, voces bajas en la película, parar al dormirme, repetir una escena, otro audio para la película, subtítulos más grandes]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 2c4b0b6
source: f0365a0e68d8
---

**En resumen:** las películas se ven en la página [En reproducción](ui:nav.cover), y tu EQ y tu corrección también actúan sobre su sonido. Todo lo demás está tras los botones de la imagen.

## Pasos
1. Abre la película con el botón [Abrir](ui:video.open) de la barra inferior, o arrástrala a la ventana.
2. Mueve el ratón sobre la imagen: aparecen los botones. Desaparecen a los pocos segundos.
3. Haz clic en un botón y ajusta en su página lo que quieras. Esc cierra la página.

Solo se ven las filas que tu equipo y el motor admiten.

## Subtítulos
- **Aspecto:** elige uno de los tres estilos listos, o con [Propio](ui:video.st.custom) ajusta tú la letra, el color, el contorno y el fondo.
- **[Segundo subtítulo](ui:video.sub2):** dos idiomas a la vez. Los subtítulos de imagen no pueden ser el segundo.
- **[Leer los subtítulos](ui:video.read):** el texto de la película en una lista, con buscador. Haz clic en una línea y la película salta allí. En una película larga el texto se carga poco a poco.
- **[Ajustar de oído](ui:video.alignTitle):** si los subtítulos no coinciden, haz clic en la línea que estás oyendo.

## Pista de audio
- **[Modo nocturno](ui:video.night):** las voces bajas suben y las explosiones bajan. Lo hace el módulo [Compresor](ui:mod.compressor). Si el [Limitador](ui:mod.limiter) estaba apagado, el programa lo enciende para que el sonido no distorsione.
- **Archivo de audio aparte:** por ejemplo, otro idioma de otro archivo. La X devuelve el audio de la película.
- **[Canales](ui:os.tab):** está en [Más ajustes](ui:eq.moreMenu). En una película con dos idiomas puedes elegir aquí el lado izquierdo o el derecho.
- **[Sonido retrasado / adelantado](ui:video.audioDelay):** solo hace falta con películas defectuosas; el programa compensa su propio retardo.

## Imagen
- **[Recortar bandas negras](ui:video.crop):** quita los bordes negros que forman parte de la imagen.
- **[Ajuste fino de imagen](ui:video.fine):** brillo, contraste, saturación y gamma. La [Línea Antes / Después](ui:video.compareLine) muestra el original a la izquierda y tu ajuste a la derecha, y mientras tanto detiene la película.
- **[Recordar para esta película](ui:video.keepPicture):** sin esto, el ajuste solo dura hasta el final de la película.

## Capítulos y marcadores
[Marcador aquí](ui:video.markHere) recuerda el punto. Los marcadores están en el botón [Capítulos](ui:video.chapters), con una imagen; puedes cambiarles el nombre y eliminarlos. En la línea de tiempo los señala un pequeño rombo.

## Más
- **[Ventana pequeña](ui:video.mini):** la película se ve en una ventana pequeña aparte, por encima de los demás programas; la recuperas con el botón que aparece en el lugar de la imagen. De forma predeterminada, la tecla K también la activa y la desactiva. En algunos escritorios Linux no puede quedarse encima, y el programa te avisa.
- **[Repetir un fragmento](ui:video.loop):** el primer clic es el inicio del fragmento y el segundo, el final. Puedes arrastrar los dos tiradores de la línea de tiempo.
- **[Temporizador para dormir](ui:video.sleep):** la reproducción se detiene tras el tiempo elegido. Avisa un minuto antes, y con un botón puedes alargarlo.
- **[Detener al final de la película](ui:video.stopAtEnd):** el siguiente elemento de la cola no empieza.
- Las teclas están en la página [Ajustes](ui:nav.settings) → [Atajos de teclado](ui:keys.title).

## Errores frecuentes
- **La banda negra no desaparece.** Si la película es más ancha que la pantalla, la banda no forma parte de ella. En la fila [Relación de aspecto](ui:video.aspect) ayuda [Rellenar](ui:video.aspect.fill), pero recorta los bordes de la imagen.
- **El segundo subtítulo está arriba.** Si el primero tiene formato o es una imagen, se taparían.
- **Vuelve a sonar el audio de la película.** El archivo de audio aparte se movió o se eliminó.

## Vídeo en Mac
- El vídeo en Mac todavía es experimental. Necesita un paquete aparte; la música suena sin él.
- Si falta el paquete, el botón [Obtener el paquete…](ui:video.pkg.get) muestra qué hacer. Más tarde lo encuentras en [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer).
- **La película no se inicia y el mensaje habla del crossover.** El crossover activo no actúa sobre el sonido de la película, así que el tweeter recibiría también los graves. Primero conecta un altavoz de rango completo o unos auriculares, y selecciónalos también como salida del sistema. Solo entonces desactiva el crossover.

## Límites
- Los marcadores y los ajustes recordados solo existen en este equipo. Las películas abiertas desde una dirección de red no los tienen.
- Los ajustes no cambian el archivo de la película.
