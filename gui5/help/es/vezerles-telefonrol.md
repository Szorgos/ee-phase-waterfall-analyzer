---
id: vezerles-telefonrol
title: "Control desde un teléfono u otro ordenador"
lang: es
group: kezdo
order: 6
platforms: [linux, pi, windows, macos]
keywords: [mando, teléfono, código QR, emparejamiento, Wi-Fi, Bluetooth]
phrases: [mi móvil no encuentra el ordenador, controlar desde el teléfono, mando a distancia, app móvil, controlar otro ordenador]
related: [elso-inditas, zenelejatszas]
checked: 15b7bf5
source: b92884e2348c
---

**En resumen:** puedes controlar la música y los ajustes de sonido desde un teléfono Android o desde otro ordenador.

## ¿Para qué sirve?
Puedes pasar de pista, ajustar el volumen y retocar el sonido desde el sofá. También es útil cuando la música suena en un
equipo sin pantalla.

## Cuándo usarlo
Cuando el teléfono y el ordenador están en la misma red doméstica. No lo actives en un Wi-Fi público, porque la conexión no
va cifrada.

## Emparejar un teléfono
1. Instala la app **Aqulify Remote** en el teléfono desde la web de Aqulify.
2. En el ordenador, en la pestaña [Herramientas](ui:nav.tools), pulsa [Emparejar teléfono](ui:tools.btnRemote).
3. Activa [Acceso de red para el mando del teléfono](ui:remote.enable). Aparece un código QR.
4. En el teléfono elige emparejar un ordenador nuevo y escanea el código QR.

**Emparejar** significa que el ordenador recuerda tu teléfono. Sin emparejamiento nadie puede controlar el ordenador.

## Controlar otro ordenador
1. En el otro ordenador abre también la ventana del mando, activa el acceso de red y déjala abierta. Muestra la dirección y
   el código de 6 dígitos.
2. En este ordenador, en la pestaña [Herramientas](ui:nav.tools), elige [+ Añadir dispositivo…](ui:target.addMachine).
3. Introduce la dirección y el código y pulsa [Vincular y controlar](ui:target.btnPair).
4. Arriba en la ventana ves qué ordenador estás controlando. Para volver, pulsa
   [Volver al dispositivo local](ui:target.switchBack).

## ¿Qué vas a oír?
El sonido no cambia. La música sigue sonando en el ordenador que controlas.

## Errores frecuentes
- **El código ha caducado.** Un código solo vale un corto tiempo. Pulsa [Nuevo código](ui:remote.newCode).
- **El teléfono ve el ordenador pero no conecta.** Puede que lo bloquee el cortafuegos del ordenador. Si la ventana muestra un
  comando para esto, puedes copiarlo con el botón [Copiar](ui:remote.firewallCopy).
- **No es la misma red.** Desde un Wi-Fi de invitados o datos móviles el teléfono no puede ver el ordenador.
- **No puedes cambiar las carpetas de música desde el teléfono.** Esto requiere un permiso aparte que se da en el ordenador
  en la lista de dispositivos emparejados: marca la casilla **Admin** junto al teléfono.

## Límites
- La app móvil está hecha para Android.
- Como alternativa también funciona por Bluetooth si el ordenador usa Windows o Linux. No está disponible en macOS.
- Si pierdes un teléfono, puedes bloquearlo en la lista de dispositivos emparejados con el botón [Quitar](ui:remote.revoke).
