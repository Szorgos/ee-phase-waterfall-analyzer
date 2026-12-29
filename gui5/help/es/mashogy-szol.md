---
id: mashogy-szol
title: "El tono cambia entre dos modos"
lang: es
group: kezdo
order: 10
platforms: [linux, pi, windows, macos]
keywords: [modo exclusivo, mejoras de sonido, tono, portátil, diferencia]
phrases: [suena diferente que antes, mejor en el reproductor que en el navegador, sonido distinto en los dos modos, sonido raro en portátil]
related: [torz-vagy-recseg, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
source: e3877481092b
---

**En resumen:** si la misma música suena distinto en dos casos, suele seguir dos caminos distintos y algo más la está
modificando en uno de ellos.

## Cuándo leer esto
Si el tono cambia cuando activas o desactivas el modo exclusivo, aunque no hayas tocado nada más. O si el reproductor de
Aqulify suena distinto a otro programa.

## ¿Por qué ocurre?
Normalmente el sonido pasa por el mezclador del sistema. El **modo exclusivo** se lo salta: el reproductor envía la música
directo a la tarjeta de sonido. En muchos portátiles el fabricante añade su propio ajuste a la ruta del sistema, por ejemplo
un realce de graves para altavoces pequeños. El modo exclusivo lo omite y por eso suena distinto.

## Pasos en Windows
1. Abre la configuración de Windows: Sistema → Sonido.
2. Elige el dispositivo de salida por el que escuchas.
3. En ajustes avanzados, **Mejoras de audio** debe estar desactivado.
4. **Sonido espacial** también debe estar desactivado.
5. Vuelve a escuchar ambos modos. Ahora deberían sonar igual.

Si te gusta más el ajuste de fábrica, puedes dejarlo activado. Es cuestión de gusto, no un fallo.

## Pasos en Linux, Raspberry Pi y macOS
1. Comprueba en los ajustes de sonido del sistema y en otros programas si hay un segundo ecualizador. Si lo hay, apágalo.
2. En Linux, la salida del sistema debe ser **Aqulify**; si no, el sonido de otros programas evita tus ajustes.
3. En macOS prueba la música también en modo exclusivo: [Ajustes](ui:nav.settings) → [Reproductor](ui:dev.tabPlayer) →
   [Modo exclusivo (hog mode)](ui:ao.exclusiveHog). Surte efecto a partir de la siguiente pista.

## ¿Qué vas a oír?
Los dos caminos suenan mucho más parecidos. Si sigue habiendo diferencia, comprueba el volumen: lo más fuerte casi siempre
parece mejor.

## Errores frecuentes
- **Dos correcciones a la vez.** La app propia de los auriculares y un perfil de Aqulify juntos son demasiado.
- **Otros programas quedan en silencio en modo exclusivo.** No es un fallo: entonces solo el reproductor usa la tarjeta de
  sonido.

## Límites
- Bluetooth comprime el sonido, así que siempre puede diferir de un cable.
- Las tarjetas USB externas rara vez llevan ajuste de fábrica, así que con ellas casi nunca ocurre.
