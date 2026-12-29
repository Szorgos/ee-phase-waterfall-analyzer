---
id: felharmonikusok
title: "Armónicos: un sonido más colorido con sobretonos"
lang: es
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [armónicos, sobretonos, calidez, modelo de válvulas, cinta, pares, impares]
phrases: [quiero un sonido más cálido, qué son los armónicos pares, modelo de amplificador de válvulas, el sonido es demasiado frío]
related: [bass-enhancer, eredeti-feldolgozott, limiter]
checked: 8fa287e5
source: 34253b6e3e14
---
**En resumen:** añade armónicos suaves a la música, ajustables por separado para cada banda. Es cuestión de gusto, no una
reparación.

## ¿Para qué sirve?
Todo sonido tiene armónicos: el doble, triple, cuádruple y quíntuple de la frecuencia de la nota. Dan color al sonido. El
módulo añade un poco de ellos. Los armónicos **pares** se integran con suavidad, los **impares** destacan más.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Armónicos](ui:mod.harmonics).
2. Elige un ambiente. Esto también activa el módulo.
3. Ajusta el deslizador [¿Cuánto?](ui:harm.amount) o escribe el número a su lado. Un doble clic vuelve al 100 %.
4. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

## Otros ajustes
- **Bandas:** graves, medios y agudos se ajustan por separado. Puedes arrastrar los límites en la imagen. Hacer doble clic en
  el deslizador de una banda lo devuelve al valor del ambiente elegido.
- [Solo esta banda](ui:harm.solo) – la música sigue completa; solo se silencia el efecto de las otras bandas.
- [A igual volumen](ui:harm.match) – déjalo activado; si no, lo más fuerte parece mejor.
- [Crece con volumen](ui:harm.dynLoud) – las partes suaves quedan limpias, las fuertes reciben más color.

## Modelo de válvulas
Un modelo calculado de dos circuitos de válvulas, no el sonido de un amplificador concreto. [Single-ended](ui:harm.single)
da sobre todo el 2.º armónico, [Push-pull](ui:harm.pp) sobre todo el 3.º. Se calcula una etapa de salida sin
realimentación. La mayoría de los amplificadores push-pull reales usan realimentación, por lo que distorsionan menos. En
pasajes fuertes largos la etapa push-pull comprime ligeramente, como hace el punto de trabajo autoajustable de las válvulas.
Con ajustes realistas el efecto es sutil, a menudo apenas audible.

Las columnas son los valores del modelo al nivel de señal actual, no distorsión medida sobre la música.

[Efecto del altavoz](ui:harm.load) muestra lo que haría la resistencia de salida de un amplificador de válvulas con un
altavoz medio de dos vías. Déjalo desactivado con un amplificador de válvulas real, con corrección de sala o con auriculares.

## Errores frecuentes
- **Sonido turbio y áspero.** Demasiado. Con muchos instrumentos basta con menos.
- **Distorsiona en partes fuertes.** Activa el módulo [Limitador](ui:mod.limiter).
- **Apenas noto diferencia.** Con un ambiente suave o un ajuste de válvulas realista, es normal.

## Límites
- Es coloración deliberada: añade algo que no está en la grabación.
- La imagen de los ambientes es calculada y muestra la parte añadida ampliada.
- El modelo de válvulas no incluye transformador de salida, fuente de alimentación ni etapa excitadora.
- No funciona por encima de 384 kHz.
