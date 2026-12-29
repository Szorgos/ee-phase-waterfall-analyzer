---
id: halozati-vevo-upnp
title: "Receptor de red y UPnP: música desde tu teléfono"
lang: es
group: beallitasok
order: 6
platforms: [linux, pi, windows, macos]
keywords: [UPnP, DLNA, receptor de red, teléfono, NAS, mando]
phrases: [enviar música desde mi móvil al ordenador, usar el ordenador como altavoz de red, recibir música de otro dispositivo]
related: [vezerles-telefonrol, halozati-lejatszok, internetradio]
checked: 15b7bf5
source: 4e6ba64b7182
---

**En resumen:** otros dispositivos pueden enviar música a Aqulify por la red doméstica, y suena en los altavoces de este
equipo.

## ¿Para qué sirve?
Tu equipo se convierte en un reproductor de red. Eliges la música en el teléfono y suena en tu buen sistema de sonido, con
tus ajustes de sonido.

## Cuándo usarlo
Hay dos tipos, ambos desactivados por defecto:
- [Reproductor UPnP / DLNA](ui:ao.upnp) – para una app capaz de enviar a un reproductor UPnP o DLNA. Suena el archivo
  original. Funciona en todos los sistemas.
- [Receptor de red](ui:ao.netRecv) – si tu teléfono u ordenador busca un altavoz de red entre sus propias salidas de audio.
  Calidad aproximada de CD. Solo en Linux y Raspberry Pi.

## Pasos
1. Abre la pestaña [Ajustes](ui:nav.settings) → [Salida de audio](ui:dev.tabOutput).
2. Activa el que necesites.
3. Ponle un nombre si quieres. Es el que verás en el teléfono.
4. Espera a que la línea de estado indique que está en marcha.
5. En el teléfono, elige ese nombre como reproductor e inicia la música.

## ¿Qué vas a oír?
La música elegida en el teléfono, por los altavoces del equipo. Ambos dispositivos deben estar en la misma red.

## Errores frecuentes
- **No lo ves en el teléfono.** Estás en una red de invitados o el cortafuegos del equipo lo bloquea. UPnP necesita el puerto
  UDP 1900 y el TCP 49494.
- **[Receptor de red](ui:ao.netRecv) no arranca.** Necesita un programa aparte. La app indica qué instalar con el gestor de
  paquetes.
- **El volumen no cambia desde el teléfono.** Está activado [Volumen fijo (bit-perfect)](ui:ao.upnpFixed).

## Límites
- UPnP no tiene contraseña: cualquiera en la red doméstica puede controlarlo. En
  [Solo desde estas direcciones](ui:ao.upnpAllow) puedes indicar qué dispositivos acepta.
- [Receptor de red](ui:ao.netRecv) no es bit-perfecto y no transmite música de alta resolución.
