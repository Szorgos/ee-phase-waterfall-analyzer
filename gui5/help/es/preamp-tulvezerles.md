---
id: preamp-tulvezerles
title: "Preamp y recorte"
lang: es
group: hangzas
order: 4
platforms: [linux, pi, windows, macos]
keywords: [preamp, nivel, distorsión, más bajo, recorte, clipping]
phrases: [la música está demasiado baja, bajó el volumen con el perfil, bajó el volumen tras el eq, subir el volumen]
related: [parametrikus-eq, limiter, torz-vagy-recseg]
checked: 15b7bf5
source: 7913bb3ce55b
---

**En resumen:** el Preamp es el nivel general del EQ. Si realzas algo, todo debe bajar en esa medida para evitar
distorsión.

## ¿Para qué sirve?
El sonido digital tiene un límite superior. Todo lo que pase de ahí se corta y produce una distorsión áspera y con
chasquidos. Esto se llama **recorte (clipping)**. La mayoría de las grabaciones modernas ya están cerca del límite. Si
entonces subes los graves 5 dB con el EQ, las partes fuertes lo superarán. El Preamp deja margen por adelantado.

## Cuándo fijarte en ello
- Si la música suena más baja tras cargar un perfil o cambiar el EQ y quieres saber por qué.
- Si las partes fuertes distorsionan.

Por lo demás no necesitas tocarlo: el programa se ocupa de ello.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Ecualizador](ui:mod.eq).
2. Mira el valor de [Preamp](ui:eq.preamp). Al lado ves de dónde viene: lo fijó el programa, vino con el perfil o lo
   escribiste tú.
3. Para ponerlo bien, pulsa el botón **Auto preamp**. El botón muestra cuál será el nuevo valor.
4. Compensa el volumen perdido con tu amplificador o con el volumen del sistema.

## ¿Qué hace el programa por sí solo?
Si la curva del EQ fuera a pasar del límite, el programa baja el Preamp y activa además el módulo [Limitador](ui:mod.limiter).
El Limitador frena los picos inesperados que queden. Si vuelves a bajar la curva, el Preamp automático vuelve a subir.

## ¿Qué vas a oír?
Toda la música suena más baja o más alta; el tono no cambia. Si antes distorsionaba, las partes fuertes quedan limpias.

## Errores frecuentes
- **Subir el Preamp porque la música está baja.** Eso quita justo la protección que necesitas, así que el programa lo vuelve
  a bajar. Sube el volumen en su lugar.
- **El sonido parece peor con el EQ.** Puede que solo esté más bajo. El botón [Original](ui:ab.original) te deja comparar al
  mismo volumen.
- **Apagaste el EQ y de golpe sonó más fuerte.** El Preamp forma parte del EQ y se apaga con él. Baja antes el volumen.

## Límites
- El ajuste automático solo mira la curva del EQ. Si otro módulo también realza, como [Bass Enhancer](ui:mod.bass), no se
  cuenta. En ese caso te protege el Limitador.
- Si la propia grabación está distorsionada, el Preamp no puede ayudar.
