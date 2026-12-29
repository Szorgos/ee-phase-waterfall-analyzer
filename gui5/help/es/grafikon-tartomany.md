---
id: grafikon-tartomany
title: "Ajustar el rango de un gráfico de medición"
lang: es
group: meres
order: 1.9
platforms: [linux, pi, windows, macos]
keywords: [rango, gráfico, escala, zoom, eje, medición]
phrases: [solo quiero ver los graves, cambiar la escala del gráfico, mostrar de 10 Hz a 200 Hz, la medición no cabe en la imagen]
related: [gorbek-olvasasa, zaj-zenges, meres-vizeses, grafikon-kezelese]
checked: b7e9c07
source: ece668031fce
---

**En resumen:** con el botón [Rango](ui:chart.range) decides de dónde a dónde muestra el gráfico la frecuencia, el nivel y
el tiempo.

## ¿Para qué sirve?
Si solo te interesan los graves, la imagen completa resulta demasiado pequeña para verlos. También sirve para comparar dos
mediciones exactamente con la misma escala.

## Pasos
1. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) y elige un gráfico.
2. Pulsa el botón [Rango](ui:chart.range) encima de él.
3. Escribe el valor [Mínimo](ui:chart.range.min) y el [Máximo](ui:chart.range.max). La imagen se actualiza al instante.

Solo aparecen los campos que tienen sentido para ese gráfico. El tiempo, por ejemplo, solo aparece cuando el gráfico también
muestra tiempo.

## Botones rápidos
- [Graves (10–200 Hz)](ui:chart.range.bass): el rango donde resuenan las salas.
- [Completo (20 Hz – 20 kHz)](ui:chart.range.full): todo el rango audible.
- [Ajustar a la medición](ui:chart.range.fit): la imagen se adapta a las curvas visibles.
- [Restablecer](ui:chart.range.reset): vuelve el rango original.

Los botones Graves y Completo solo aparecen en gráficos que muestran todo el rango del sonido.

## El ratón ajusta lo mismo
En los gráficos planos también puedes hacer zoom con la rueda. El programa cambia el mismo rango, así que los campos siempre
muestran lo que ves. Si la rueda no hace zoom, mantén pulsada la tecla Ctrl al girarla. Al hacer zoom también puedes
arrastrar la imagen con el ratón. Un doble clic devuelve la vista completa. En la cascada tridimensional la rueda acerca o
aleja el punto de vista y no cambia el rango.

## ¿Qué recuerda el programa?
- Lo que pongas en la ventana [Rango](ui:chart.range) se guarda por separado para cada gráfico. El zoom hecho solo con la
  rueda dura hasta que cierres el programa.
- Los gráficos [Antes](ui:res.before) y [Después (calculado)](ui:res.after) comparten el mismo rango para que puedas
  compararlos.
- El rango elegido se aplica también a la imagen, la tabla y la exportación.

## ¿Qué vas a oír?
Nada. Solo cambia la imagen, no la medición ni la corrección.

## Errores frecuentes
- **La curva desapareció.** Pusiste un rango donde no hay datos. Pulsa el botón [Restablecer](ui:chart.range.reset).
- **El campo muestra un error.** El valor mínimo no puede ser mayor que el máximo, ni ambos demasiado cercanos. Mientras el
  número sea incorrecto, el gráfico no cambia.
- **La curva parece plana.** El rango de nivel es muy amplio. En una escala más estrecha la misma curva se ve mucho más
  ondulada.

## Límites
- En el gráfico de fase no se puede cambiar el eje vertical.
- Por debajo de 20 Hz obtienes imagen, pero el sonido de prueba no llega tan abajo, así que esa parte no es fiable.
