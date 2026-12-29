---
id: internetradio
title: "Radio por internet"
lang: es
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [radio, emisora, stream, emisión, género, recomendado]
phrases: [escuchar la radio, cómo añadir una emisora de radio, la radio no suena, emisora online]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
source: f2aec3d0da3c
---

**En resumen:** elige una de las emisoras recomendadas, busca por género, país o nombre, o añade tu propia emisora.

## ¿Para qué sirve?
La radio suena con los mismos ajustes de sonido que tu propia música. No necesitas navegador.

## Cuándo usarlo
Si tienes una emisora favorita que también emite por internet.

## Pasos
**Desde las emisoras recomendadas:**
1. En la pestaña [Biblioteca](ui:view.library) abre [Radio](ui:lib.radio) y elige [Descubrir](ui:radio.discover).
2. Pulsa el icono de reproducir en la imagen de la emisora: empieza al instante.
3. Si te gusta, el signo más la añade a [Mis emisoras](ui:radio.own).

**Entre todo lo disponible:**
1. Elige un género y pulsa [Activar la búsqueda de emisoras](ui:lib.radioCatalogOn). Lee el aviso y, si lo aceptas, pulsa
   [Activar](ui:lib.radioCatalogOk).
2. Pulsa el nombre de tu país para ver sus emisoras, también las locales. El programa deduce el país por la zona horaria del
   equipo.
3. Puedes filtrar la lista por país y calidad, y pasar de página abajo.
4. Escribe el principio de un nombre en el buscador: a partir de dos letras busca solo.

**Con una dirección:**
1. Busca la dirección de escucha en la web de la emisora. Suele llamarse «Escuchar» o «Stream».
2. Arriba, pulsa [Nueva emisora](ui:lib.radioAdd), escribe el nombre y la dirección, y pulsa [Guardar](ui:lib.save).

Para apagarla, pulsa [Detener](ui:lib.radioStop) arriba o en la tarjeta de la emisora que está sonando.

En la tarjeta de una emisora, el menú [Más](ui:lib.more) (⋯) permite cambiar el orden ([Subir](ui:lib.moveUp),
[Bajar](ui:lib.moveDown)), cambiar la dirección ([Cambiar dirección](ui:lib.radioEditUrl)) o borrar la emisora
([Eliminar](ui:lib.delete)).

## ¿Qué vas a oír?
La emisión en directo de la emisora. La calidad depende de la emisora; el programa no puede hacer sonar bien una emisión
pobre.

## Errores frecuentes
- **«Esta dirección es una página web, no una transmisión de audio.»** Introdujiste la dirección de la web de la emisora, no
  la de su transmisión. Necesitas la dirección de escucha.
- **«Esta transmisión está cifrada y no se puede reproducir.»** Una emisión así está protegida y el programa no puede
  reproducirla. Comprueba si la emisora tiene otra dirección.
- **«Esta transmisión segmentada (HLS) usa un formato que el programa no reconoce.»** La mayoría de las direcciones acabadas
  en .m3u8 funcionan, pero hay algunos formatos poco comunes que el programa no conoce. Otra dirección puede ayudar aquí
  también.
- **En Linux o Raspberry Pi el programa pide «curl».** Es una pequeña herramienta de descarga; instálala con el gestor de
  paquetes del sistema.
- **No arranca porque estás reproduciendo en un reproductor de red.** La radio solo puede sonar en este equipo. Vuelve a
  elegir este equipo en el selector de salida de la barra inferior.

## Límites
- Nosotros elegimos las emisoras recomendadas, pero la dirección de una emisora puede cambiar. Si una no arranca, búscala en
  la lista completa.
- Cuando buscas, los servidores del catálogo de emisoras ven la dirección de internet de tu equipo y lo que buscas. Puedes
  apagar la búsqueda en cualquier momento ([Desactivar la búsqueda](ui:lib.radioCatalogOff), abajo del todo en la vista); las
  emisoras que añadiste se quedan.
- La emisión es en directo: tras una pausa continúa por donde va ahora la emisora, o como mucho unos 10 segundos antes.
- Una transmisión segmentada (HLS, terminada en .m3u8) tarda más en empezar y puede ir medio minuto por detrás del directo.
