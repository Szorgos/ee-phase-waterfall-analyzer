---
id: hangutankenti-eq
title: "EQ por vía"
lang: es
group: hangzas
order: 16
platforms: [linux, pi, macos]
keywords: [crossover, vía, EQ, subwoofer, banda, altavoz]
phrases: [tono aparte para el subwoofer, ajustes separados para cada altavoz, eq propio para el tweeter]
related: [tobb-kimenet-keresztvalto, parametrikus-eq, preamp-tulvezerles]
checked: cad1727
source: 30cb2ac8c4f3
---

**En resumen:** con un crossover activo, cada altavoz puede tener su propio pequeño ecualizador (EQ).

## ¿Para qué sirve?
El EQ compartido afecta a todos los altavoces. El EQ por vía afecta solo al altavoz para el que lo ajustas. Una «vía» es una
banda del crossover: graves, medios o agudos. Por ejemplo, aquí puedes domar un subwoofer retumbón.

## Cuándo usarlo
Cuando el [Crossover activo](ui:mo.modeXover) ya funciona y solo un altavoz suena raro.

## ¿Qué necesitas?
Linux, Raspberry Pi o macOS con varias salidas. Consulta Varias salidas y crossover.

## Pasos
1. En el módulo [Salidas](ui:mo.tab), pon [Modo](ui:mo.mode) en [Crossover activo](ui:mo.modeXover).
2. En la salida que quieras, pulsa [EQ](ui:way.editBtn).
3. Pulsa [+ Añadir banda](ui:way.addBand).
4. Elige un tipo: [Campana (Bell)](ui:way.typeBell) para un rango más estrecho,
   [Estante grave (Low shelf)](ui:way.typeLowShelf) para los graves,
   [Estante agudo (High shelf)](ui:way.typeHighShelf) para los agudos.
5. Ajusta la frecuencia (altura), la ganancia (volumen, dB) y Q (anchura del cambio).
6. Compara con el interruptor [Activado (A/B)](ui:way.enable).
7. Para empezar de cero: [Restablecer](ui:way.reset).

## ¿Qué vas a oír?
Solo cambia el tono de ese altavoz. El gráfico muestra las curvas [Vía actual](ui:way.legendWay) y
[Suma total](ui:way.legendSum).

## Errores frecuentes
- **Ajustar todo aquí en vez de en el EQ compartido.** Lo que afecta a todo el sonido va en el EQ compartido.
- **Realzar mucho.** Con el limitador desactivado (el limitador frena picos demasiado fuertes), la salida puede distorsionar.
  Mejor recorta.

## Límites
- Como máximo 10 bandas por vía, con realce de hasta +6 dB.
- Frecuencia 20–20000 Hz, ganancia −18 a +6 dB, Q 0,3–10.
- Los cambios tienen efecto al instante; no hay botón aparte de Aplicar.
- En el modo de zonas independientes este EQ queda oculto, pero el ajuste se conserva.
