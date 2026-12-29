---
id: frissites-hibabejelentes
title: "Actualizar e informar de un problema"
lang: es
group: kezdo
order: 12
platforms: [linux, pi, windows, macos]
keywords: [actualización, nueva versión, fallo, registro, privacidad]
phrases: [cómo actualizar, hay una nueva versión, encontré un fallo, dónde informar de un error, algo se rompió, el programa se bloqueó]
related: [nem-szol-semmi, torz-vagy-recseg]
checked: 8362dfa
source: acaf0341baee
---

**En resumen:** cómo conseguir la nueva versión y cómo avisarnos cuando algo falla.

## Actualizar
Como máximo una vez al día el programa comprueba si hay una versión nueva y te avisa si la hay. No envía ningún
identificador.

1. Abre la pestaña [Ajustes](ui:nav.settings) → [General](ui:dev.tabGeneral).
2. En [Actualizaciones](ui:upd.section) pulsa [Buscar ahora](ui:upd.checkNow).
3. Si hay versión nueva, puedes leer qué ha cambiado. Luego pulsa [Actualizar](ui:upd.update).
4. El resto depende del equipo:
   - **Windows:** el programa descarga y verifica el instalador. Acepta el aviso de Windows. Aqulify se cierra y vuelve a
     iniciarse. Al actualizar, el instalador también reinicia el servicio de audio de Windows si hace falta; el sonido se
     corta un momento. Si eso falla, tienes que reiniciar el equipo: si ejecutas el instalador tú mismo, su última página lo
     indica, pero una actualización lanzada desde el programa no. Si tras actualizar tus ajustes no afectan al sonido,
     reinicia el equipo.
   - **macOS:** se abre la imagen de disco descargada. Sal de Aqulify desde su icono en la barra de menús, arrastra el nuevo
     Aqulify a la carpeta Aplicaciones en lugar del antiguo e inícialo.
   - **Linux, Raspberry Pi:** el programa muestra el comando adecuado para tu equipo. Cópialo con [Copiar](ui:upd.copy) y
     ejecútalo en la terminal (línea de comandos). En algunos sistemas la nueva versión llega también con las actualizaciones
     del sistema.

En Windows y macOS el programa pregunta antes de descargar nada. La primera vez que inicias la nueva versión aparece una vez
la lista [Novedades](ui:whatsNew.title).

Tus ajustes y perfiles se conservan.

## Informar de un problema
1. Abre los tres puntos de la barra superior ([Más acciones](ui:ui5.moreMenu)) y elige
   [Informar de un problema](ui:er.reportBtn).
2. Selecciona qué fue mal.
3. Describe brevemente qué hiciste justo antes. Eso es lo que más ayuda.
4. Revisa qué se va a enviar; la ventana lo muestra. Luego pulsa [Enviar](ui:er.sendBtn).
5. Al final recibes un número de referencia. Si escribes sobre el problema en otro sitio, inclúyelo.

Sin internet puedes guardar el informe con el botón [Guardar en archivo](ui:er.saveBtn).

## ¿Qué datos se envían?
La versión del programa, datos del sistema, el recorrido del sonido, el nombre del modelo de la tarjeta de sonido, las
últimas líneas del registro del motor y lo que escribas en el cuadro. Ningún nombre, nombre de equipo, nombre de carpeta ni
dirección. Guardamos el informe durante 90 días.

El informe automático y anónimo es un interruptor aparte: [Informe de errores anónimo](ui:er.setting). Solo funciona si lo
activas, y puedes apagarlo en cualquier momento.

## Errores frecuentes
- **La actualización falla.** Pulsa [Actualizar](ui:upd.update) otra vez: se abre la página de versiones y puedes
  descargarla tú mismo allí.
- **Escribes datos personales en la descripción.** El programa intenta filtrarlos, pero es más seguro no escribir nombres,
  direcciones ni contraseñas.

## Límites
- No puedes iniciar una actualización mientras controlas otro equipo. Hazlo en el equipo donde se ejecuta Aqulify.
