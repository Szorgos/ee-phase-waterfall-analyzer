---
id: brumm-zaj
title: "Zumbido y ruido"
lang: es
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [zumbido, ruido, medición, micrófono, red eléctrica, relación señal-ruido]
phrases: [el micrófono zumba, zumbido durante la medición, sala ruidosa al medir, zumbido de red]
related: [elso-szobameres, mikrofon-kalibracio, ellenorzo-meres, zaj-zenges]
checked: 8362dfa
source: b2649e3f8c0d
---

**En resumen:** el ruido de fondo durante una medición estropea el resultado. El programa puede reconocer el zumbido de la red
eléctrica.

## ¿Para qué sirve?
El **zumbido** es un ronquido grave procedente de la red eléctrica (50 o 60 Hz y sus múltiplos). Si está en la grabación,
puede alterar la curva medida. El programa avisa, y si el zumbido se mantiene constante durante la medición, puede
eliminarlo.

## Cuándo usarlo
Cuando avise de zumbido tras una medición o la curva salga con ruido.

## Pasos
1. Antes de medir, cierra la ventana y apaga ventiladores y aparatos ruidosos.
2. Después de la medición, comprueba si el programa menciona zumbido de red.
3. Si lo ofrece, marca [Eliminar zumbido en las próximas mediciones](ui:hum.toggle) y vuelve a medir.
4. ¿De dónde viene el zumbido? Toca la parte metálica del conector del micrófono. Si el zumbido baja, no viene de la sala.
5. Si el ruido es fuerte, sube un poco el volumen o elige una [Duración de la señal de prueba](ui:room.sweepLen) mayor (3, 6
   o 12 segundos).

## ¿Qué vas a oír?
Quitar el zumbido mejora la curva medida; no cambia el sonido de tu música.

## Errores frecuentes
- **No se puede eliminar.** Si el nivel del zumbido cambia durante la medición, puede no ser de la red eléctrica sino, por
  ejemplo, de un ventilador.
- **Señal de prueba baja en una sala ruidosa.** El programa dice que el ruido de fondo es demasiado alto o la señal demasiado
  baja. Mide primero con más volumen. Si no basta, reduce el ruido de la sala.

## Límites
- Solo elimina el zumbido de red y sus dos primeros armónicos, no otros ruidos.
- Una señal de prueba más larga ayuda sobre todo con ruido constante; en una sala silenciosa apenas hay diferencia.
- Con un zumbido de poco efecto, el programa no ofrece nada.
