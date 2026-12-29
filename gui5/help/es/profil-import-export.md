---
id: profil-import-export
title: "Importar y exportar perfiles"
lang: es
group: eszkozok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [importar, exportar, perfil, respuesta al impulso, carpeta]
phrases: [llevar ajustes a otro equipo, cargar ajustes desde archivo, compartir mis ajustes, eq de otra persona]
related: [kesz-profil-fejhallgatohoz, profil-mentese, convolver, preamp-tulvezerles]
checked: 15b7bf5
source: f122e286406c
---

**En resumen:** puedes cargar un ajuste de sonido conseguido en otro sitio desde un archivo o texto pegado, y guardar el tuyo
en un archivo.

## ¿Para qué sirve?
En foros y páginas de análisis hay muchos ajustes listos en texto. No tienes que copiarlos a mano: el programa los lee y crea
perfiles a partir de ellos.

## Cuándo usarlo
Si tus auriculares no salen en la búsqueda integrada, si alguien te pasó un ajuste o si quieres llevar el tuyo a otro equipo.

## Importar
1. En la página [Herramientas](ui:nav.tools) pulsa [Buscar e importar](ui:tools.btnAutoEq) y elige la pestaña de importación
   manual.
2. Carga el archivo con [Examinar archivo / carpeta...](ui:imp.browse) o pega el texto en el cuadro.
3. Comprueba qué reconoció el programa: cuántas bandas y si omitió alguna línea.
4. Pulsa [Crear y aplicar perfil](ui:imp.create).

Si tienes muchos archivos, [Añadir carpeta](ui:imp.addFolder) recorre una carpeta entera y puedes elegir cuáles pasan a ser
perfiles.

## Exportar
1. Abre la página [Sonido](ui:view.sound) y elige el perfil.
2. Pulsa los tres puntos junto a su nombre ([Más acciones de perfil](ui:preset.moreTitle)).
3. Elige la opción que empieza por **Exportar**. Obtienes un archivo de texto que otros programas también pueden leer.

## ¿Qué vas a oír?
El perfil suena al instante. A menudo suena más bajo que antes porque el programa deja margen para los sonidos realzados.

## Errores frecuentes
- **Cargaste una curva de medición en vez de un ajuste.** Una curva medida no es una lista de filtros. Usa
  [Cargar tu propia medición](ui:hpc.ownBtn) para eso.
- **Se omitieron algunas líneas.** El programa solo toma los filtros que conoce. Muestra cuántas omitió y por qué.
- **Importaste una respuesta al impulso y se apagó el EQ.** Es correcto: un perfil así activa en su lugar el
  Convolucionador.

## Límites
- La exportación contiene solo el EQ y el nivel base, no los demás módulos.
- Todos los perfiles juntos pueden ocupar hasta 12 MB. Eso son unos 15.000 perfiles.
