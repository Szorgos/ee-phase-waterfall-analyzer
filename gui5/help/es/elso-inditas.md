---
id: elso-inditas
title: "Primer inicio: ¿qué hay en cada sitio?"
lang: es
group: kezdo
order: 1
platforms: [linux, pi, windows, macos]
keywords: [primeros pasos, pestañas, idioma, tema, permiso, motor]
phrases: [cómo empiezo, recién instalado, qué hace este programa, dónde está todo]
related: [kesz-profil-fejhallgatohoz, zenelejatszas, nem-szol-semmi]
checked: cad1727
source: 997891f0c937
---

**En resumen:** Aqulify mejora y moldea la música que suena en tu equipo, y tiene su propio reproductor de música.

## ¿Para qué sirve?
Tiene dos partes. Una es la ventana que ves. La otra es el **motor**, que trabaja el sonido en segundo plano incluso cuando
la ventana está cerrada. Si el motor no está en marcha, los ajustes no afectan al sonido.

## Cuándo leer esto
Si ves el programa por primera vez o no encuentras algo en él.

## Pasos
1. Mira el estado del motor en la esquina superior derecha. Si pone «Motor» y un número de versión, todo está bien.
2. Permite el acceso al sonido si el sistema lo pide. Esto cambia según el equipo:
   - **Linux, Raspberry Pi:** en los ajustes de sonido del sistema, **Aqulify** debe ser la salida.
   - **Windows:** el instalador lo configura todo. Si conectas una tarjeta de sonido nueva, el programa te avisa si hay que
     activarla aparte.
   - **macOS 14.2 o posterior:** al iniciar por primera vez, permite grabar el audio del sistema. Las versiones anteriores de
     macOS también necesitan un dispositivo de audio virtual gratuito (un programa que parece una tarjeta de sonido); Aqulify
     muestra su nombre. Si tu salida también tiene micrófono (como unos auriculares USB) o usas el dispositivo virtual, hace
     falta también el permiso de Micrófono. Aqulify no graba del micrófono para esto.
3. Elige el idioma en la barra superior, en la lista [Idioma](ui:ui5.language).
4. Pon música en cualquier programa y abre la pestaña [Sonido](ui:view.sound). Detrás de la curva se mueve una imagen de la
   música.

## ¿Qué hay en cada sitio?
- [Sonido](ui:view.sound): moldear el sonido, por ejemplo con el ecualizador.
- [Biblioteca](ui:view.library): tu propia música, listas de reproducción y radio.
- [En reproducción](ui:nav.cover): la pista actual y el camino que sigue el sonido.
- [Herramientas](ui:nav.tools): búsqueda de perfiles de auriculares, medición de sala, mando a distancia.
- [Ajustes](ui:nav.settings): dispositivo de sonido, reproductor, aspecto, actualizaciones.

Si no encuentras un ajuste, escribe su nombre en el campo [Buscar ajustes](ui:set.search) en la página
[Ajustes](ui:nav.settings). Los que se usan menos están en [Más ajustes](ui:set.more).

También puedes cambiar con el teclado: Alt+1 a Alt+5. En la página Sonido el primer Tab muestra el botón
[Ir a la cadena DSP](ui:chain.skip); Enter te lleva a los módulos. La página [Herramientas](ui:nav.tools) se abre donde la
dejaste; el botón [Herramientas](ui:nav.tools) arriba a la izquierda te devuelve a la lista completa.

El **panel lateral** en el borde de la ventana guarda los ajustes detallados, por ejemplo la lista de módulos de sonido. En
una ventana pequeña está oculto. El botón [Panel lateral](ui:ui5.inspectorToggle) de arriba lo muestra.

## ¿Qué vas a oír?
Por defecto nada cambia hasta que actives algo. Para empezar, un perfil de auriculares marca la mayor diferencia.

## Errores frecuentes
- **Cerraste la ventana y el sonido cambió también.** Al cerrarla, el programa pregunta qué quieres hacer. Si eliges
  [Salir](ui:close.quit), el motor también se detiene y el sonido vuelve al original. Para dejarlo en marcha, elige
  [A la bandeja](ui:close.trayWin) en Windows, [A la barra de menús](ui:close.trayMac) en macOS o
  [A segundo plano](ui:close.trayLinux) en Linux.
- **El programa hace una pregunta al iniciar.** [Restaurar](ui:restore.restore) recupera tus últimos ajustes;
  [Valores por defecto](ui:restore.default) arranca con todo apagado.

## Límites
- En Linux, ejecutarse en segundo plano necesita un escritorio con área de iconos (bandeja). Sin ella solo puedes salir.
