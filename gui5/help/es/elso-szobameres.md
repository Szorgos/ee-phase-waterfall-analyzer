---
id: elso-szobameres
title: "Tu primera medición de sala"
lang: es
group: kezdo
order: 3
platforms: [linux, pi, windows, macos]
keywords: [sala, micrófono, calibración, graves, altavoces, corrección]
phrases: [mi sala retumba, graves retumbones en la sala, ajustar altavoces a la sala, cómo medir]
related: [melyik-mikrofon, korrekcio-beallitasai, telefon-mikrofon, brumm-zaj, profil-mentese]
checked: 8362dfa
source: fe18b12e6415
---

**En resumen:** el programa reproduce un sonido de prueba, lo graba con un micrófono y muestra qué hace tu sala con el
sonido.

## ¿Para qué sirve?
Una sala hace algunas notas graves más fuertes y otras más débiles. Por eso los graves pueden retumbar en un punto y
desaparecer en otro. La medición muestra esto como una curva y el programa sugiere una corrección.

## Cuándo usarlo
Con altavoces, si sueles sentarte en el mismo sitio. Vuelve a medir tras reordenar la sala o mover un altavoz. No está
pensado para auriculares.

## ¿Qué necesitas?
- Un micrófono de medición, idealmente con su propio **archivo de calibración**. Ese archivo describe los errores propios del
  micrófono.
- Un pie de micrófono, silencio y alrededor de un cuarto de hora.

No se puede usar un micrófono Bluetooth. El micrófono integrado de un portátil solo da una imagen aproximada.

## Pasos
1. Desactiva las mejoras de sonido del sistema para el micrófono (supresión de ruido, ganancia automática).
2. Coloca el micrófono en tu punto de escucha, a la altura del oído, apuntando hacia arriba. Esto requiere el archivo de
   calibración de 90°.
3. En la pestaña [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) y luego
   [Iniciar la primera medición…](ui:meas.emptyStart).
4. **Paso uno:** elige el micrófono y carga el archivo de calibración. Luego pulsa [Siguiente](ui:rw.navNext).
5. **Paso dos:** pulsa [Iniciar tono de prueba](ui:rw.levelStart). Empieza bajo y sube el volumen hasta que el programa
   muestre [nivel correcto](ui:rw.levelOk).
6. **Paso tres:** pulsa [Iniciar medición](ui:rw.startSweep) y guarda silencio. Primero oirás un ruido suave y un pitido
   corto, luego el sonido que va de grave a agudo y por último otro pitido corto.
7. Mide en 2–4 puntos más, moviendo el micrófono ligeramente alrededor del punto de escucha.
8. Mira la sugerencia en el resultado y pulsa [Aplicar corrección](ui:room.applyBtn). Si mediste sin archivo de calibración,
   pulsa primero [Objetivo que conserva el sonido (recomendado)](ui:rw.preserveRecBtn): corrige los picos fuertes y la
   diferencia entre ambos altavoces, sin fijar el tono.
9. Pon música que conozcas bien y alterna en la página [Resultado](ui:meas.page.result) con los botones
   [Original](ui:res.listen.original) y [Corregido](ui:res.listen.corrected). Si no te gusta: [Deshacer](ui:room.undoBtn).

Si el sonido de prueba está demasiado fuerte, el botón [Parada inmediata](ui:rw.emergencyStop) lo detiene.

**Si ya mediste antes:** la medición se guarda, incluso al cerrar el programa. Con [Nueva medición…](ui:meas.new) el programa
pregunta [¿Dónde debe ir la nueva medición?](ui:meas.appendLegend) Puedes añadirla a las existentes o empezar una
[Nueva serie de medición](ui:meas.appendNo). La opción también indica cuántos puntos se borrarán. Los puntos antiguos solo se
borran cuando la nueva medición termina bien. El programa avisa si las mediciones tienen más de 30 días.

Medir con teléfono es **experimental**: solo puedes ver el resultado, no se crea ninguna corrección a partir de ello y la
app móvil para esto aún no se ha publicado. Consulta el artículo Tu teléfono como micrófono.

## ¿Qué vas a oír?
Normalmente los graves retumban menos y suenan más uniformes. La diferencia varía de una sala a otra. Al principio puede
parecer que faltan graves, porque estabas acostumbrado al realce.

## Errores frecuentes
- **Medir solo un punto.** El resultado solo vale para ese sitio exacto. 3–5 puntos es mejor.
- **El archivo de calibración equivocado.** Con el micrófono apuntando arriba, el archivo de 0° da un resultado erróneo.
- **Desaparecieron tus propios ajustes de EQ.** La corrección sustituye el ajuste actual del ecualizador. Guárdalo antes en
  un perfil.

## Límites
- El programa reduce sobre todo picos por debajo de 500 Hz, es decir, en los graves. Realza como máximo 3 dB y ajusta solo
  suavemente por encima de 500 Hz. (dB mide una diferencia de volumen; 3 dB se notan fácilmente.)
- Si una nota grave casi desaparece en tu sala, realzarla no la devuelve. Ahí ayuda mover el altavoz o el punto de escucha.
- Por los dos pitidos el programa detecta si la reproducción se entrecortó y corrige pequeñas diferencias de reloj entre el
  micrófono y la tarjeta de sonido. No detecta cortes de pocos milisegundos. Si un pitido no se oye (por ejemplo si solo
  suena un subwoofer), la medición sigue sin esa comprobación.
- No quita el eco; para eso hacen falta alfombras, cortinas, muebles o absorbentes acústicos.
- La medición de sala es experimental: comprueba la sugerencia también con tus propios oídos.
