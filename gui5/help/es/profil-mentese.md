---
id: profil-mentese
title: "Guardar un ajuste y vincularlo a un dispositivo"
lang: es
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [perfil, guardar, Perfil auto, dispositivo, cambio, cadena de sonido, cadena completa, módulos]
phrases: [guardar mis ajustes, no perder lo que ajusté, volver a mis ajustes antiguos, guardar varios ajustes, cambiar entre película y música, cambiar el limitador con el perfil, cambiar desde un acceso directo, cambiar con atajo de teclado, cambiar desde un archivo bat]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8288b38
source: 8df0b447f2c2
---

**En resumen:** guarda tu ajuste de sonido con un nombre y vincúlalo a los auriculares o altavoces a los que pertenece.

## ¿Para qué sirve?
Lo que suena bien en auriculares puede no servir para tus altavoces. Si tienes un perfil para cada uno, el programa puede
cambiar entre ellos solo cuando el sonido pasa al otro dispositivo.

## Cuándo usarlo
Si escuchas en varios dispositivos o quieres probar cambios sin perder un ajuste que ya funciona.

## Guardar
1. Abre la pestaña [Sonido](ui:view.sound) y ajusta el sonido.
2. Pulsa los tres puntos junto al nombre del perfil ([Más acciones de perfil](ui:preset.moreTitle)).
3. Elige [Guardar como perfil nuevo](ui:preset.saveAs) y dale un nombre, por ejemplo «Altavoces del salón».
4. Elige qué debe incluir: [Solo tono](ui:chainp.toneOnly) o [Cadena completa](ui:chainp.tag).

## Lista de perfiles, minicurvas de EQ y renombrado directo
El selector de perfiles tiene arriba un buscador y debajo un filtro de tipo: [Todos](ui:preset.filterAll), EQ o
[Convolucionador](ui:mod.convolver). Una etiqueta al principio de cada fila indica si el perfil guarda un EQ, un archivo de
filtro o ambos.

Los perfiles van en orden alfabético, con un encabezado por cada letra. Los grupos Altavoces y Auriculares van primero; se
basan en los botones de cambio rápido y las asignaciones a dispositivos.

Cada fila muestra una minicurva de EQ calculada a partir de las bandas guardadas en una escala común de ±12 dB (sin el
desplazamiento del preamp). Un perfil que solo es un archivo de filtro no tiene curva. Cuando un perfil tiene tanto EQ como
archivo de filtro, aparece junto a la curva el aviso [+ archivo de filtro](ui:preset.curveConvolverBadge) porque la respuesta
del archivo de filtro no se calcula localmente.

Puedes renombrar cualquier perfil directamente en la lista con el icono del lápiz de su fila o pulsando **F2** (Enter
guarda, Esc cancela). Los botones de cambio rápido, las asignaciones a dispositivos y las reglas de cambio automático siguen
el nuevo nombre automáticamente.

## ¿Solo tono o cadena completa?
- **[Solo tono](ui:chainp.toneOnly):** el EQ, el preamp, el filtro y la curva objetivo. Al cambiar, los demás módulos se
  quedan como estaban.
- **[Cadena completa](ui:chainp.tag):** también el estado de los demás módulos, como Autogain, Limitador, Loudness o
  Crossfeed. Útil si usas módulos distintos para películas y para música.

Si vas y vuelves entre dos perfiles, **guarda ambos con la cadena completa**. Si no, con un perfil sin cadena siguen
sonando los módulos del perfil anterior; el programa te avisa y un botón añade la cadena. Para un perfil existente, en los
tres puntos están [Guardar la cadena de sonido en este perfil](ui:chainp.add) y
[Quitar la cadena de sonido del perfil](ui:chainp.remove).

Tras cargar un perfil de cadena completa, el sonido tarda alrededor de un segundo en alcanzar su nivel final, para que un
ajuste más fuerte no te sorprenda. El volumen, la salida, la frecuencia de muestreo y el nivel de calidad de sonido siempre
se mantienen compartidos.

**Si está sonando el Convolucionador:** [Guardar como perfil nuevo](ui:preset.saveAs) guarda entonces el archivo de filtro
en el perfil, no las bandas de EQ. También se guardan el retardo de salida y el suavizado de fase. A veces el perfil no se
crea y el programa te explica por qué:
- **La interfaz ya no tiene los datos del filtro.** Vuelve a seleccionar el archivo de filtro en el panel del Convolucionador
  con [Examinar WAV / IRS...](ui:cv.browse) y guarda otra vez.
- **El motor no confirmó que el filtro quedara guardado.** Inténtalo de nuevo. Si se repite, comprueba el espacio libre en
  disco.

## Vincular a un dispositivo
1. Pon música en el dispositivo al que pertenece el perfil.
2. Elige el perfil de la lista.
3. En los tres puntos elige [Para este dispositivo](ui:preset.deviceAssignPlain). Allí se muestra también el nombre del
   dispositivo.

A partir de ahora el programa carga este perfil cuando el sonido cambia a ese dispositivo. La ventana no tiene que estar
abierta.

También puedes fijar una regla más general, como «para cualquier dispositivo Bluetooth». La encontrarás en la pestaña
[Herramientas](ui:nav.tools), bajo [Perfil auto](ui:profile.autoSwitch), con el botón
[Configurar reglas](ui:tools.btnAutoProfile). Si un dispositivo tiene su propio perfil, ese tiene prioridad.

## Cambiar desde un acceso directo o un atajo (Windows, Linux)
Aqulify debe estar en ejecución; el comando no lo inicia.

**Windows, acceso directo:**
1. Abre la carpeta donde está instalado Aqulify (normalmente C:\Program Files\Aqulify). Haz clic derecho en Aqulify.exe y
   crea un acceso directo en el escritorio.
2. Haz clic derecho en el acceso directo y elige Propiedades.
3. Al final del campo Destino, después de las comillas, escribe un espacio y luego: --profile "Film". Pon el nombre de tu
   propio perfil en lugar de Film.
4. Para un atajo de teclado, haz clic en el campo Tecla de método abreviado y pulsa la combinación que quieras, por ejemplo
   Ctrl + Alt + F.

Si funciona, no aparece ninguna ventana, solo cambia el sonido. Si falla, un mensaje breve te dice por qué.

**Windows, archivo por lotes (.bat):** pon chcp 65001 en la primera línea y guarda el archivo con codificación UTF-8; si no,
un nombre con tildes no coincidirá. Segunda línea: "C:\Program Files\Aqulify\Aqulify.exe" --profile "Film". El resultado se
imprime y ERRORLEVEL también lo indica.

**Linux:** aqulify-engine --profile "Film". También puedes añadirlo a los atajos de teclado de tu sistema.

Código de salida: 0 hecho, 1 Aqulify no está en ejecución, 2 no existe ese perfil, 3 hay una medición en curso, 4 falta el
archivo de filtro, 5 el Aqulify en ejecución es más antiguo, 6 sin respuesta, 7 varios nombres de perfil solo se diferencian
en mayúsculas y minúsculas.

## ¿Qué vas a oír?
Al cambiar, el tono varía en un momento porque ya está sonando el otro perfil.

## Errores frecuentes
- **Sobrescribiste un buen ajuste.** Con un perfil propio el programa guarda los cambios solo, y en un perfil de cadena
  completa también guarda los módulos. Antes de experimentar, haz una copia con
  [Guardar como perfil nuevo](ui:preset.saveAs). Con perfiles descargados o importados no hace falta: si mueves una banda, el
  programa crea un perfil nuevo cuyo nombre termina en «– custom».
- **No cambia solo.** El cambio automático debe estar activado en la ventana de Perfil auto.

## Límites
- Un perfil solo de tono guarda los ajustes del ecualizador y su nivel general, o bien el archivo de filtro si el
  Convolucionador está activo. El estado de los demás módulos solo se guarda con la cadena completa.
- En macOS no se pueden cambiar perfiles desde un comando.
- Mientras editas una zona no se puede guardar la cadena de sonido, y cargar un perfil solo cambia el tono.
- Distintas salidas pueden cargar perfiles distintos, pero un dispositivo tiene un solo perfil a la vez.
