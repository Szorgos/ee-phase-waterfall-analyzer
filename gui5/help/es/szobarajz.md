---
id: szobarajz
title: "Plano de sala: posición de altavoces y graves"
lang: es
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [plano de sala, plano, posición de altavoces, esquina, hueco, vano, simetría, panel, absorbente, reflexión, 3D, buhardilla, techo inclinado, sala en L, muebles, absorción, lana de roca, ventana]
phrases: [dónde poner mis altavoces, altavoz en una esquina, vano abierto en la pared, buhardilla, sala en forma de L, dónde poner un panel absorbente, qué grosor debe tener un panel, dónde sentarme en la sala, medidas de la sala]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa, lecsenges-ajanlas]
checked: 2b20168
source: 09f2bc43bfbe
---

**En resumen:** dibujas tu sala y el programa calcula cómo pueden sonar los graves donde te sientas. No necesitas micrófono.
**Es solo orientativo: no sustituye una medición con micrófono de medición.**

## ¿Para qué sirve?
Las notas graves rebotan en las paredes, así que se refuerzan en unos puntos de la sala y se debilitan en otros. En el plano
puedes arrastrar los altavoces y al oyente, y ver al instante cómo se mueve la curva. Así ahorras mover muebles.

## Pasos
1. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) y elige arriba la página
   [Plano de sala](ui:meas.page.plan).
2. Introduce las [Dimensiones](ui:roomplan.sizes) de la sala: ancho, fondo y alto.
3. Arrastra los altavoces y al oyente a su sitio, o escribe las distancias en la tabla
   [Posiciones (m)](ui:roomplan.places).
4. Encima de la curva elige si suena el altavoz izquierdo, el derecho o ambos.
5. Prueba otro sitio y compara la curva.

## Buhardilla, forma en L, recoveco
Si tu sala no es un rectángulo, elige arriba [Cualquier forma · 3D](ui:shape.modeShape). Este modo es experimental.

- **Forma.** Arrastra las esquinas en la [Vista superior](ui:shape.viewPlan). El + sobre la pared elegida añade una esquina;
  un doble clic quita una. También puedes empezar desde una forma en L.
- **Ángulos y curvas.** Las paredes pueden unirse en cualquier ángulo: arrastra la esquina o escribe el ángulo.
  [Pared curva](ui:shape.arc) convierte la pared en un arco; puedes elegir su radio y si se curva hacia fuera o hacia
  dentro.
- **Techo inclinado.** Elige una pared y marca [Techo inclinado sobre esta pared](ui:shape.slope). Puedes indicar la altura
  del lado bajo y la anchura de la inclinación. Cualquier pared puede tener pendiente, e incluso varias.
- **3D.** Arrastra para girar la sala y usa la rueda para zoom. Puedes coger y mover los altavoces, al oyente y los muebles.
- **Posición exacta.** En la tarjeta [Posiciones (m)](ui:roomplan.places) puedes escribir a qué distancia están cada altavoz
  y el oyente de las dos paredes más cercanas y del suelo. Los números de pared se ven en la vista superior. Las flechas
  mueven en pasos de 5 cm, con Mayús en pasos de 1 cm.
- **Vanos y ventanas.** Selecciona una pared recta y añade un [Vano](ui:shape.addDoor) o una [Ventana](ui:shape.window). El
  sonido sale por un vano; el programa no conoce la sala que haya detrás.
- **Muebles y materiales.** Puedes elegir tamaño y color de los muebles y el material de las superficies. En las notas más
  graves los muebles ayudan poco, así que la curva de graves sigue suponiendo una sala vacía.
- **Guardar.** Conserva la sala terminada con [Guardar en archivo](ui:shape.save) y ábrela de nuevo cuando quieras.

La tarjeta gráfica hace el cálculo si puede; si no, lo hace el procesador más despacio.

## ¿Dónde podría ayudar la absorción?
Junto a 3D, elige la vista [Absorción](ui:shape.viewHeat). El programa lanza millones de rayos de sonido y calcula qué parte
de las paredes, el techo o el suelo te envía más sonido reflejado temprano. Puede tardar hasta medio minuto.

La primera vez pregunta qué temperatura tiene la sala: el sonido viaja más rápido en aire cálido. Puedes escribirlo en °C,
°F o kelvin.

1. **Mira las manchas.** Una mancha más roja envía más sonido a tu asiento. La lista numerada ordena los sitios por fuerza.
   Las líneas en movimiento muestran el recorrido del sonido a cámara lenta: azul es [Sonido directo](ui:shape.direct),
   amarillo es [Sonido reflejado](ui:shape.reflected). El botón [Pausa](ui:shape.pause) detiene el movimiento.
2. **Elige un número** y debajo verás cuánto podría debilitar cada material el sonido que llega desde allí.
3. **Haz clic en un material** y el programa lo coloca a modo de prueba: recalcula las manchas y cuánto resuena la sala. Con
   el deslizador [Antes](ui:shape.before) – [Después](ui:shape.after) puedes comparar ambos.
4. **Crea tu propio panel** en [Panel propio](ui:shape.own): material, grosor, cámara de aire y densidad. Un panel más
   grueso y una cámara de aire mayor pueden llegar también a notas más graves.

El programa calcula los lugares y el efecto; qué va dónde al final es decisión tuya. Por debajo de unos 250 Hz el sonido ya
no viaja como un rayo; ahí te guían la curva de graves y una medición de sala. Los valores de materiales vienen de tablas o
estimaciones, así que el panel que compres puede diferir.

## Altavoces en las esquinas
El botón [Altavoces en las esquinas](ui:roomplan.corners) coloca ambos altavoces cerca de las esquinas delanteras. Una
esquina suele reforzar las notas más graves. Esto puede ser bueno, pero también causar retumbe: revisa la curva antes de
mover nada.

## Un hueco en la pared
Si una pared tiene un paso sin puerta o falta un trozo de pared, pulsa [Añadir hueco](ui:roomplan.openingAdd). Indica en qué
pared está, dónde empieza y qué ancho y alto tiene. También puedes deslizarlo en el plano. Puedes añadir como máximo dos
huecos.

El programa calcula como si el sonido saliera por el hueco y no volviera. Si solo una pared lateral tiene hueco, los graves
de ambos altavoces pueden diferir; lo verás bajo la etiqueta [No simétrico](ui:roomplan.symOff).

## ¿Dónde podría ir un panel?
Activa el interruptor [Posiciones de paneles](ui:roomplan.panels) sobre el plano. El programa calcula desde qué punto de las
paredes, el techo y el suelo rebota primero hacia tu asiento el sonido de los dos altavoces. Un panel absorbente podría
ayudar más en esos puntos, y una alfombra en el suelo.

- **Color y número.** El color de la franja indica lo fuerte que puede ser el sonido reflejado: fuerte, medio o débil. La
  lista de la derecha ordena los puntos por fuerza.
- **El panel.** Debajo del plano puedes elegir su material, grosor y cámara de aire frente a la pared. La curva muestra
  cuánto podría absorber de cada nota. Un panel más grueso y una cámara de aire pueden llegar a notas más graves.
- **Arrastrar.** Aquí también puedes arrastrar el asiento y los altavoces, y todo se actualiza al momento.
- **Volver a las medidas.** Las dimensiones, los huecos y la curva de graves vuelven a verse al apagar el interruptor.

Esto también es un cálculo, no una medición. No conoce los muebles, las cortinas ni la orientación de los altavoces. Usa
valores típicos de materiales, no datos de un producto concreto, y por debajo de unos 120 Hz la absorción es solo una
estimación. En las notas más graves una trampa de graves en la esquina puede ayudar más.

## Si ya has medido
La curva medida se dibuja encima de la calculada. El programa iguala su nivel al de la curva calculada, así que compara su
forma, no su altura. Una medición hecha con teléfono no se dibuja, porque un teléfono puede recortar las notas graves.

## ¿Por qué difiere el cálculo de la medición?
El programa calcula con una sala vacía cuyas paredes son todas igual de duras. Tu sala es distinta:

- **Muebles.** Un sofá, una cama y una estantería llena también absorben parte de los graves. El programa usa la misma
  absorción para cualquier sala, así que en la realidad los picos pueden ser más altos o más planos.
- **Puertas, ventanas, paredes ligeras.** Pueden dejar pasar parte de los graves. También influye si la puerta estaba abierta
  durante la medición.
- **Paredes inclinadas, recovecos, vigas.** Pueden reflejar el sonido desde otro sitio y desplazar un pico a otra nota.
  Puedes introducir paredes inclinadas y recovecos en el modo [Cualquier forma · 3D](ui:shape.modeShape).
- **La dirección del altavoz.** En el cálculo, el altavoz irradia igual en todas direcciones. Uno real se acerca a esto en
  las notas más graves, pero más arriba proyecta cada vez más hacia delante, donde sí importa hacia dónde apunta. El programa
  tampoco conoce el sonido propio de tu altavoz.
- **Medidas inexactas.** Incluso diez centímetros pueden mover los valles.

Si los picos caen aproximadamente en las mismas notas, el plano describe bien tu sala. Si no, revisa medidas, posiciones y
huecos. Si ambos se contradicen, confía en la medición.

## ¿Para qué no sirve?
- **No es una medición.** La curva es [Calculado, no medido](ui:roomplan.notMeasured). No se crea ninguna corrección a partir
  de ella.
- **No busca un sitio por ti.** Solo calcula lo que tú colocas.
- **Cubre solo los graves,** entre 20 y 300 Hz. No dice nada sobre el tono ni la imagen estéreo.
- **La curva de graves no conoce los muebles** ni el sonido de tus altavoces. La vista de absorción conoce los muebles, pero
  no la orientación de los altavoces.

## Errores frecuentes
- **Tomas la curva como exacta.** Muestra la tendencia, no los valores en dB. Comprueba tu decisión con una medición.
- **Mover un altavoz mueve también el otro.** Entonces está marcado
  [Mover ambos altavoces juntos, en espejo](ui:roomplan.mirror). Desmárcalo si quieres moverlos por separado.
- **El oyente está demasiado cerca.** El cálculo necesita al menos medio metro respecto a un altavoz.
