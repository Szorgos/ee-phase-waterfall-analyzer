---
id: lecsenges-ajanlas
title: "¿Cuánta caída es buena?"
lang: es
group: meres
order: 1.8
platforms: [linux, pi, windows, macos]
keywords: [caída, reverberación, eco, recomendado, seco, estudio]
phrases: [mi sala tiene eco, la sala está demasiado apagada, cuánta reverberación es buena para música, es buena la acústica de mi sala, necesito alfombra o cortinas]
related: [zaj-zenges, meres-vizeses, gorbek-olvasasa, szobarajz]
checked: b7e9c07
source: b7841fe0d34c
---

**En resumen:** para escuchar música en casa, una caída entre 0,2 y 0,5 segundos es un buen punto de partida. Es **una
recomendación, no una regla**: si te gusta distinto, no es un error.

## ¿Qué es la caída?
Es el tiempo que el sonido permanece en la sala después de detenerse la música. Más exactamente: el tiempo que tarda en bajar
60 dB. El programa calcula la media de los sonidos entre 200 Hz y 4 kHz.

## ¿Dónde se ve?
1. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) y elige arriba la página
   [Caída](ui:meas.page.decay).
2. Abre la vista [Tiempos de reverberación](ui:meas.view.acoustics).
3. Elige con qué comparar: [Escucha en casa](ui:decay.home) o [Estudio (EBU / ITU)](ui:decay.studio).
4. Mira por dónde va la curva medida frente al [rango recomendado](ui:decay.band) y lee la frase de debajo.

La comparación de estudio necesita además el volumen de la sala. El programa lo calcula desde las medidas del
[Plano de sala](ui:meas.page.plan), o puedes escribirlo en el campo [Volumen de la sala (m³)](ui:decay.volume).

## Los cuatro grados
| Caída media | ¿Qué significa? |
| --- | --- |
| por debajo de 0,2 s | Muy seca. La música puede sonar sin vida. |
| 0,2–0,4 s | Agradable. Está en el rango recomendado para estudios. |
| 0,4–0,5 s | Buena para casa, un poco viva. |
| por encima de 0,5 s | Con eco. Una alfombra, cortinas, una estantería o absorbentes pueden ayudar mucho. |

## ¿Por qué no es buena una sala demasiado seca?
Parte de las reflexiones pertenece a la música: pueden hacerla sonar amplia y viva. Si las absorbes todas, el sonido puede
acercarse y quedar seco. Además, los absorbentes finos captan sobre todo los agudos. Los graves siguen resonando, así que el
sonido puede quedar apagado y retumbón a la vez.

## ¿Por qué los graves son distintos?
En una sala pequeña, por debajo de 200 Hz el sonido no cae de forma uniforme; notas sueltas resuenan por su cuenta. La media
no dice nada de eso, así que ahí el programa mira cada nota.

Cuanto más grave es una nota, más tiempo puede durar antes de molestar. Según estudios, con música este límite puede rondar
0,5 s a 63 Hz y unos 0,12 s a 250 Hz. El programa no comprueba esto, pero la vista [Ruido o resonancia](ui:meas.view.noise)
muestra cuánto tarda en apagarse cada nota grave para que puedas compararlo tú mismo.

## Si la caída es larga
- Las superficies grandes y blandas actúan sobre medios y agudos: alfombra, cortinas, muebles tapizados, una estantería.
- Para notas graves ayudan más los absorbentes gruesos.
- El EQ no acorta el eco de la sala. Cuando resuena una nota grave, bajar la parte demasiado fuerte sí puede ayudar.

## ¿De dónde salen los números?
- **EBU Tech 3276** (1998): 0,2–0,4 s para estudios. Una sala mayor conlleva un tiempo mayor, por ejemplo 0,25 s para
  100 m³.
- **ITU-R BS.1116-3** (2015): la misma fórmula para salas de pruebas de escucha.
- **F. Toole**, Acoustics Today (2013): como máximo unos 0,5 s para una sala doméstica, para que la voz siga clara.
- **Fazenda, Stephenson y Goldberg**, Journal of the Acoustical Society of America (2015): cuánto puede resonar una nota
  grave antes de que la percibamos.

## Errores frecuentes
- **Persigues el número.** Hay poca diferencia entre 0,35 y 0,45 s. Busca primero las notas que sobresalen.
- **Mides una sala vacía.** Mide tal como escuchas normalmente: amueblada y con la puerta cerrada.

## Límites
- No siempre se puede calcular la caída a partir de una medición ruidosa. En ese caso el programa no da veredicto.
- La recomendación es para escuchar con altavoces. Con auriculares la sala no importa.
