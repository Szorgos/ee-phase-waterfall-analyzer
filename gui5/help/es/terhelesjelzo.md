---
id: terhelesjelzo
title: "Indicador de carga: cuando el equipo no da abasto"
lang: es
group: beallitasok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [carga, procesador, cortes, margen, alivio]
phrases: [el ordenador va lento, procesador sobrecargado, el equipo se calienta, el ventilador suena fuerte, aviso de carga alta]
related: [torz-vagy-recseg, felmintavetelezes, hangeszkoz-puffer]
checked: 15b7bf5
source: e055facddc0d
---

**En resumen:** muestra cuánta capacidad le queda al equipo para el sonido y, cuando se entrecorta, sugiere qué recortar.

## ¿Para qué sirve?
El ordenador calcula el sonido todo el tiempo. Si no llega a tiempo, la música se entrecorta. El **margen** muestra cuánto
espacio queda hasta ese punto.

## Cuándo usarlo
Si el sonido se entrecorta o si activaste muchos módulos en un equipo modesto, como una Raspberry Pi.

## Pasos
1. Pon música. El programa solo mide durante la reproducción.
2. Abre la pestaña [Ajustes](ui:nav.settings) → [Frecuencia de muestreo](ui:dev.tabRate) y busca la tarjeta
   [Carga](ui:la2.cardTitle).
3. Mira el estado: [Bien](ui:la2.statusOk), [Poco margen](ui:la2.statusWatch) o [Sobrecargado](ui:la2.statusOverload).
4. Si aparece una sugerencia durante los cortes, puedes aceptarla con [Aplicar](ui:la2.apply).
5. Si prefieres recortar otra cosa, pulsa [Otras opciones…](ui:la2.moreBtn). Cada fila indica si el cambio se nota al oído.
6. Con [Restaurar](ui:la2.restore) puedes volver al ajuste anterior en cualquier momento.

## ¿Qué vas a oír?
Música sin cortes en lugar de tirones. Algunas opciones no cambian el sonido en absoluto.

## Errores frecuentes
- **Se entrecorta, pero el indicador dice que está bien.** El disco o la red pueden ir lentos, u otro programa está cargando
  el equipo.
- **Rechazas todas las sugerencias a la vez.** Empieza por las que dicen [No cambia el sonido](ui:la2.impact.none).
- **El aviso te molesta.** Puedes apagarlo con el interruptor [Avisar si el audio se entrecorta](ui:la.setting).

## Límites
- El programa no cambia nada sin tu permiso. Hay una excepción: con cortes graves y continuos pausa el sobremuestreo del
  audio del sistema y te avisa.
- El margen es una estimación. Si abres un programa pesado mientras tanto, puede agotarse rápido.
