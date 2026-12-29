---
id: melyik-mikrofon
title: "¿Qué micrófono de medición elegir?"
lang: es
group: meres
order: 10
platforms: [linux, pi, windows, macos]
keywords: [micrófono de medición, UMIK-1, UMIK-2, iMM-6, iMM-6C, UMM-6, número de serie, compra]
phrases: [qué micrófono comprar, recomendación de micrófono de medición, qué micrófono sirve para medir, no tengo micrófono de medición, micrófono USB para medir sala]
related: [mikrofon-kalibracio, elso-szobameres, telefon-mikrofon]
checked: 7cfeec7
source: 58d91a7e9f09
---

**En resumen:** compra un micrófono de medición cuyo fabricante ofrezca un archivo de calibración para tu propia unidad,
según su número de serie.

## ¿Por qué importa el número de serie?
Incluso dos micrófonos del mismo modelo difieren. El **archivo de calibración** describe los errores del micrófono y el
programa los resta de la medición. Un archivo genérico para el modelo no sabe en qué se diferencia tu unidad.

## Algunos ejemplos
| Modelo | Conexión | ¿Para quién sirve? |
| --- | --- | --- |
| miniDSP UMIK-1 | USB | Para ordenador. Mide a 48 kHz y trae archivo de 0° y de 90°. |
| miniDSP UMIK-2 | USB | Para ordenador, si también necesitas frecuencias superiores a 48 kHz. También trae archivo de 0° y de 90°. |
| Dayton Audio UMM-6 | USB (cable incluido) | Para ordenador. |
| Dayton Audio iMM-6C | USB-C | Para ordenador con puerto USB-C. Pequeño y fácil de llevar. |
| Dayton Audio iMM-6 | Jack de 3,5 mm de cuatro polos | Para ordenador con toma combinada de auriculares y micrófono (headset). |

Cada uno tiene un archivo de calibración en la web del fabricante, según el número de serie. Para el iMM-6C, selecciona el
modelo iMM-6 en la página de descargas del fabricante.

Son solo ejemplos. Cualquier otro micrófono de medición sirve igual si su fabricante calibra cada unidad.

## ¿Hacia dónde debe apuntar el micrófono?
- **Archivo de 90°:** apunta el micrófono hacia arriba, hacia el techo. Si tienes un archivo así, úsalo.
- **Archivo de 0°:** apunta el micrófono hacia los altavoces.
- **¿No sabes cuál tienes?** Las fichas y guías de Dayton Audio no indican para qué dirección es el archivo. Pregunta al
  fabricante antes de corregir los agudos con esa medición.

La dirección importa sobre todo en los agudos. El archivo y la posición del micrófono deben coincidir siempre.

## ¿Para ordenador o teléfono?
Para obtener una corrección, conecta el micrófono al ordenador. Medir con un teléfono es experimental: solo puedes ver el
resultado y no se crea ninguna corrección. Algunos teléfonos recortan los graves incluso con un micrófono USB.

## Pasos cuando ya tienes el micrófono
1. Apunta su número de serie y descarga su archivo de la web del fabricante.
2. Conéctalo al ordenador y en la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen).
3. Inicia una nueva medición. En el primer paso elige el micrófono y carga el archivo.

## Errores frecuentes
- **Compras un micrófono normal de voz.** Colorea el sonido a propósito y no tiene archivo de calibración.
- **Cargas el archivo de otra unidad.** Comprueba que el número de serie coincida.
- **Enchufas el micrófono jack en una salida de auriculares.** Si la toma no admite micrófono, el programa no recibe sonido.
- **Eliges un micrófono Bluetooth.** No se puede usar para medir.
