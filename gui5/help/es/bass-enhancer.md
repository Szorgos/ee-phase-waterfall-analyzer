---
id: bass-enhancer
title: "Bass Enhancer: más graves en altavoces pequeños"
lang: es
group: hangzas
order: 10
platforms: [linux, pi, windows, macos]
keywords: [graves, bajos, portátil, altavoz pequeño, armónicos]
phrases: [faltan graves, más bajos, altavoces pequeños sin graves, sonido fino en portátil]
related: [loudness, parametrikus-eq, limiter]
checked: 15b7bf5
source: 5cce88beb2d8
---

**En resumen:** añade sonidos que hacen que tus oídos perciban graves más profundos de lo que el altavoz puede reproducir.

## ¿Para qué sirve?
Un altavoz pequeño no puede reproducir las notas más graves. Si lo fuerzas con el EQ, solo vibra y distorsiona. Bass Enhancer
hace otra cosa: añade **armónicos** suaves por encima de los graves. Son «parientes» más agudos del sonido grave que un
altavoz pequeño sí puede reproducir. Tu cerebro los usa para completar los graves que faltan.

## Cuándo usarlo
- Con portátiles, altavoces pequeños de escritorio y monitores compactos.
- Con auriculares a los que les faltan graves.

No lo necesitas con altavoces grandes ni con un subwoofer.

## Pasos
1. Abre la página [Sonido](ui:view.sound), elige el módulo [Bass Enhancer](ui:mod.bass) y actívalo.
2. Pon una pista donde los graves se oigan bien.
3. Sube despacio [Cantidad](ui:ctl.bassAmount). 3–6 dB puede ser un buen comienzo.
4. [Alcance](ui:ctl.bassScope) fija hasta qué altura un sonido sigue contando como grave. El valor predeterminado es 100 Hz;
   con altavoces pequeños puedes subirlo un poco.
5. Alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

## Otros ajustes
- [Armónicos](ui:ctl.bassHarmonics) – cuántos armónicos generar. Más suena más áspero.
- [Mezcla](ui:ctl.bassBlend) – el carácter de los armónicos. Déjalo en 0 si no notas diferencia.
- [Límite inferior](ui:ctl.bassFloorActive) – deja fuera los sonidos por debajo de este punto. Conviene activarlo en
  altavoces pequeños.
- [Solo armónicos (Listen)](ui:ctl.bassListen) – oyes solo lo que añade el módulo. Útil al ajustar; desactívalo después.

## ¿Qué vas a oír?
Graves más llenos y fáciles de seguir. No trae el retumbar más profundo, porque el altavoz no puede reproducirlo.

## Errores frecuentes
- **Lo activaste y no cambió nada.** La cantidad sigue en 0 dB.
- **Un sonido retumbón y áspero.** Es demasiado. Baja la cantidad.
- **Solo oyes un sonido extraño y fino.** Se quedó activado [Solo armónicos (Listen)](ui:ctl.bassListen).
- **Las partes fuertes distorsionan.** El realce se suma al del EQ. Activa el módulo [Limitador](ui:mod.limiter) y baja la
  cantidad.

## Límites
- Colorea el sonido a propósito: añade a la música algo que no está en la grabación.
- No ayuda con una sala que retumba y puede empeorarlo. Para eso necesitas una medición de sala.
