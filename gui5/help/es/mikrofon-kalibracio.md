---
id: mikrofon-kalibracio
title: "Calibración de micrófono"
lang: es
group: meres
order: 2
platforms: [linux, pi, windows, macos]
keywords: [micrófono, calibración, 90 grados, cal, número de serie]
phrases: [archivo que venía con mi micrófono, dónde cargar el archivo del micrófono, falta calibración]
related: [melyik-mikrofon, elso-szobameres, telefon-mikrofon, gorbek-olvasasa]
checked: 8362dfa
source: 074a2ba39be2
---

**En resumen:** el archivo de calibración describe los errores de tu micrófono y el programa los resta de la medición.

## ¿Para qué sirve?
Ningún micrófono es totalmente exacto. Si el tuyo capta los agudos 3 dB más bajos, sin calibración el programa creerá que tu
altavoz es flojo en agudos. El archivo corrige esto.

## Cuándo usarlo
Siempre que exista un archivo así para tu micrófono. Los fabricantes de micrófonos de medición lo ofrecen por número de
serie, normalmente en su web. Si aún no tienes micrófono, consulta: ¿Qué micrófono de medición elegir?

## Pasos
1. Consigue el archivo del fabricante. Si hay varios, elige el de **90°**: el micrófono apunta hacia arriba durante la
   medición.
2. En la página [Herramientas](ui:nav.tools) pulsa [Abrir medición](ui:meas.cardOpen) e inicia una nueva medición.
3. En el primer paso, elige el micrófono.
4. En [Calibración para este micrófono](ui:mcal.title), pulsa [Subir un archivo…](ui:mcal.upload). Las extensiones admitidas
   son .cal, .txt, .frd y .csv.
5. Si el programa muestra un número de serie, compáralo con el que lleva el micrófono.

Solo tienes que cargar el archivo una vez. La próxima vez el programa lo usará solo para este micrófono, incluso si lo
controlas desde un teléfono.

Para el micrófono propio del teléfono también puedes asociar una calibración en la app móvil. Sin embargo, medir con teléfono
es experimental y no se crea corrección; consulta: Tu teléfono como micrófono.

## ¿Qué vas a oír?
Nada directamente. La corrección se vuelve más precisa, sobre todo en los agudos y en los graves más profundos.

## Errores frecuentes
- **Un archivo de 0° para un micrófono que apunta hacia arriba.** Da un resultado erróneo en los agudos.
- **El archivo de otra unidad.** Incluso dos micrófonos del mismo modelo difieren, por eso importa el número de serie.
- **Cambiaste de micrófono.** Cada micrófono necesita su propio archivo. También puedes elegir uno anterior de la lista
  [Calibración del almacén](ui:mcal.pick).
- **Cambiar la calibración a mitad de una medición.** La media de puntos antiguos y nuevos no será fiable. Empieza una serie
  nueva.

## Límites
- Un archivo puede ocupar hasta 256 KB y el almacén guarda hasta 64.
- También puedes medir sin archivo. En ese caso pulsa [Objetivo que conserva el sonido (recomendado)](ui:rw.preserveRecBtn)
  en el resultado, porque no impone el tono.
