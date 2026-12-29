---
id: nem-szol-semmi
title: "No hay sonido"
lang: es
group: kezdo
order: 8
platforms: [linux, pi, windows, macos]
keywords: [sin sonido, silencio, salida, motor, permiso]
phrases: [no hay sonido, los auriculares no suenan, no oigo nada, silencio, se fue el sonido, no suena nada]
related: [torz-vagy-recseg, elso-inditas, frissites-hibabejelentes]
checked: 8362dfa
source: a24b5fc3d1aa
---

**En resumen:** sigue estos pasos en orden. Los primeros son las causas más frecuentes.

## Cuándo leer esto
Si no hay sonido, o hay sonido pero tus ajustes no tienen efecto.

## Pasos
1. **Volumen.** Comprueba la barra inferior de la ventana, el volumen del sistema y el amplificador. Alguno puede estar
   silenciado.
2. **¿Va el sonido al sitio correcto?** Abre la pestaña [Ajustes](ui:nav.settings) → [Dispositivo](ui:dev.tabDevice) y en la
   lista [Dispositivo de salida (DAC)](ui:sink.label) elige por dónde quieres escuchar. El **DAC** es la pieza o caja externa
   que pasa el sonido a los auriculares o al amplificador.
3. **¿Está el motor en marcha?** Mira la esquina superior derecha. Si pone [Motor desconectado](ui:engine.offline), cierra
   Aqulify por completo y vuélvelo a abrir.
4. **¿Está sonando en un reproductor de red?** Si la barra inferior muestra el nombre de otro dispositivo, vuelve a elegir
   este equipo.
5. **¿Tiene otro programa ocupada la tarjeta de sonido?** Cierra otros reproductores de música.

## Si usas Linux (incluido Raspberry Pi)
- En los ajustes de sonido del sistema, **Aqulify** debe ser la salida. Si hay otra seleccionada, habrá sonido pero tus
  ajustes no tendrán efecto.

## Si usas Windows
- La etiqueta [En espera – nada en reproducción](ui:engine.idle) no es un error. Desaparece al empezar la música.
- Si un aviso amarillo arriba dice que el procesamiento de audio no está activo en este dispositivo, pulsa su botón. Marca
  el dispositivo en la lista que se abre y reinicia el equipo. Los dispositivos nuevos o vueltos a emparejar pueden
  necesitar esto.

- ¿Los ajustes no tienen efecto tras una actualización? Reinicia el equipo: puede seguir cargado el plugin antiguo.

## Si usas macOS
- Si ves [Permiso necesario](ui:engine.macPermission), abre Ajustes del Sistema → Privacidad y seguridad → Grabación de
  pantalla y audio del sistema. Permite Aqulify y reinícialo si sigue sin sonido. Si tu salida también tiene micrófono (como
  unos auriculares USB), hace falta además el permiso de Micrófono; Aqulify no graba del micrófono para esto.
- Las versiones de macOS anteriores a 14.2 necesitan también un dispositivo de audio virtual gratuito. El programa muestra su
  nombre al señalar la etiqueta de estado arriba.

## Errores frecuentes
- **Solo los demás programas están en silencio.** Activaste el modo exclusivo. Entonces solo el reproductor de Aqulify usa la
  tarjeta de sonido. Desactívalo en la pestaña [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer).
- **Desconectaste los auriculares.** Vuélvelos a conectar o elige otra salida como en el paso 2.

## Si nada de esto ayuda
Abre los tres puntos de la barra superior ([Más acciones](ui:ui5.moreMenu)) y elige
[Informar de un problema](ui:er.reportBtn). Selecciona allí [No hay sonido](ui:er.sym_noSound).
