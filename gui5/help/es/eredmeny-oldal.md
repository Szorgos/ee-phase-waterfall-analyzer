---
id: eredmeny-oldal
title: "La página Resultado: ¿qué hará la corrección?"
lang: es
group: meres
order: 1.5
platforms: [linux, pi, windows, macos]
keywords: [resultado, desviación media, calculado, antes, después, volumen]
phrases: [qué significa desviación media, cuánto ayuda la corrección, qué es una curva calculada, por qué suena más bajo tras corregir]
related: [korrekcio-beallitasai, ellenorzo-meres, gorbek-olvasasa, elso-szobameres]
checked: 2b20168
source: 566c9b241a6b
---

**En resumen:** aquí ves lado a lado lo que mediste y lo que cabe esperar de los filtros sugeridos. Lo segundo es calculado,
no medido.

## ¿Para qué sirve?
Después de medir, esta página te ayuda a decidir si quieres la corrección. El programa te trae aquí al abrir la medición
desde la página [Herramientas](ui:nav.tools).

## ¿Qué ves?
- [Pasos de medición](ui:res.steps) en el panel lateral: en qué punto vas de la medición. Hacer clic en un paso abre esa
  parte de la ventana de medición.
- [Desviación media respecto al objetivo](ui:res.dev): dos números en dB, antes y después. Abajo se explica qué significan.
- [Pérdida de volumen por la corrección:](ui:res.cost) cuánto más baja queda la música para que los realces no distorsionen.
  Puedes cambiarlo con el deslizador [Margen de seguridad (Headroom)](ui:rw.headroom).
- [Antes](ui:res.before): lo que midió el micrófono.
- [Después (calculado)](ui:res.after): la misma curva, calculada con los filtros sugeridos que están activados.
- **Tarjetas de propuesta:** [Simple](ui:res.card.simple) pone filtros en el EQ, [Detallada](ui:res.card.detailed) carga un
  archivo de filtro en el Convolucionador. Si tu motor solo conoce una de ellas, verás una tarjeta. La que recomienda el
  programa puede llevar la marca [Recomendada](ui:res.card.recommended).

## ¿Qué significa la desviación media?
Indica cuántos dB se aleja de media la curva respecto a la curva objetivo. Las desviaciones hacia arriba y hacia abajo
cuentan igual. Las octavas graves y agudas también tienen el mismo peso. El cálculo llega hasta 16 kHz; la línea debajo del
número muestra dónde empieza.

Cuanto menor sea, más cerca está el sonido del objetivo. **Cero no es la meta:** el programa deja a propósito sin rellenar
los valles profundos y cambia los agudos solo ligeramente.

## Qué es medido y qué es calculado
La curva Antes y su número vienen de la medición. La curva Después y su número son **calculados**: el programa suma el
efecto de los filtros a la curva medida. La realidad puede diferir. Una [Medición de verificación…](ui:verify.openBtn)
muestra qué pasó realmente.

## Pasos
1. Mira los dos números y las dos curvas. Si mediste ambos altavoces, puedes mirar cada lado por separado.
2. Si ves dos tarjetas, elige una con [Elegir esta](ui:res.card.pick). Si no sabes cuál necesitas, quédate con la
   recomendada.
3. Pulsa [Detalles y aplicar](ui:res.simple.details). Se abre el panel lateral y allí está el botón de aplicar.
   [Aplicar corrección](ui:room.applyBtn) también está disponible desde la tarjeta [Escuchar](ui:res.listen.title).
4. En [Escuchar](ui:res.listen.title) escucha la diferencia.

## Errores frecuentes
- **Miras solo el número.** Curvas muy distintas pueden dar el mismo número. Los bultos anchos son los que más importan.
- **Lo más fuerte parece mejor.** Si ambos tienen volumen distinto, el programa te avisa. Igualalos en volumen.
- **No puedes alternar entre los dos sonidos.** Si el cambio no funciona, aplica primero la corrección.

## Límites
- No se crea corrección a partir de una medición con teléfono.
- El número proviene de las mediciones en un solo punto de escucha. No vale para otras partes de la sala.
