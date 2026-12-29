---
id: tobb-kimenet-keresztvalto
title: "Varias salidas y crossover"
lang: es
group: hangzas
order: 15
platforms: [linux, pi, macos]
keywords: [varias tarjetas de sonido, zona, crossover, subwoofer, tweeter, retardo]
phrases: [dos tarjetas de sonido a la vez, subwoofer en salida aparte, reproducir en varias habitaciones, altavoces activos]
related: [hangutankenti-eq, mono-melyvagas, kizarolagos-mod-asio]
checked: 8362dfa
source: f3aa53f90a83
---

**En resumen:** puedes enviar sonido a 2–4 tarjetas de sonido a la vez. Cada una suena con sus propios ajustes, o cada una
recibe una parte del sonido.

## ¿Para qué sirve?
- **Zonas independientes:** cada salida tiene sus propios ajustes completos de sonido. Por ejemplo, auriculares con su propio
  perfil y altavoces con corrección de sala.
- **Crossover activo:** el programa divide el sonido en graves y agudos (o más bandas) y envía cada banda a una salida
  distinta. Por ejemplo, un subwoofer y altavoces pequeños.

## Cuándo usarlo
Si tienes varias tarjetas de sonido o DAC (un DAC convierte la señal digital en sonido analógico) y quieres usarlos todos a
la vez.

## ¿Qué necesitas?
Linux, Raspberry Pi o macOS y al menos dos dispositivos de salida. Esta función no está disponible en Windows.

## Pasos
1. En la pestaña [Sonido](ui:view.sound), abre el módulo [Salidas](ui:mo.tab) en la lista de módulos.
2. Elige el [Modo](ui:mo.mode): [Zonas independientes](ui:mo.modeZones) o [Crossover activo](ui:mo.modeXover).
3. Fija el [Número de salidas](ui:mo.count). La salida 1 es el dispositivo elegido en [Ajustes](ui:nav.settings) →
   [Dispositivo](ui:dev.tabDevice).
4. Para las demás salidas, elige un dispositivo en la lista [Tarjeta de sonido](ui:mo.device) y actívala.
5. **Crossover:** elige la [Pendiente](ui:mo.slope) y rellena los [Puntos de corte (Hz)](ui:mo.xover).
6. Puedes ajustar cada salida: [Ganancia](ui:mo.gain), [Retardo](ui:mo.delay) e [Invertir polaridad](ui:mo.invert).
7. **Zonas:** pulsa [Editar](ui:mo.edit) para elegir qué salida estás ajustando.

## ¿Qué vas a oír?
Con zonas, cada salida suena con sus propios ajustes. Con el crossover, cada altavoz recibe solo el rango pensado para él.

## Errores frecuentes
- **Un tweeter sin protección.** Puede llegarle sonido de rango completo, por ejemplo al cerrar el programa o apagar el
  crossover. En macOS el reproductor integrado también suena en rango completo porque el crossover no le afecta. Pon un
  condensador de protección delante (una pieza que bloquea las notas graves) y pruébalo primero bajito.
- **No notar que estás editando otra salida.** Lo indica la etiqueta [Editando salida:](ui:mo.editing).

## Límites
- En Linux, las salidas 2–4 no están sincronizadas muestra a muestra con la primera.
- Si desconectas la tarjeta de sonido de las salidas 2–4, esa salida queda muda. En Linux y macOS con el crossover activo,
  desconectar la tarjeta principal silencia todas las salidas hasta que vuelva (aún no probado con tarjeta real en macOS).
- Un crossover guardado se restaura al iniciar (si está activada la restauración); las zonas independientes permanecen
  apagadas hasta restaurarlas.
- En macOS esto no afecta ahora mismo al reproductor integrado; sí afecta al sonido de otros programas.
