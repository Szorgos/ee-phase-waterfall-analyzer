---
id: kompresszor
title: "Compresor: menos diferencia entre partes suaves y fuertes"
lang: es
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [compresor, dinámica, diálogos bajos, explosión fuerte, película nocturna, música de fondo, lugar ruidoso]
phrases: [no entiendo los diálogos de la película, las explosiones suenan demasiado fuerte, ver una película bajito por la noche, no oigo las partes suaves]
related: [autogain, limiter, eredeti-feldolgozott]
checked: be48442d
source: 484e97921e76
---
**En resumen:** sube las partes suaves y baja las fuertes. Está pensado para películas por la noche y música de fondo. Para
escuchar música, mejor déjalo desactivado, porque la dinámica forma parte de la música.

## ¿Para qué sirve?
Ves una película bajito por la noche: apenas se entienden los diálogos, pero la explosión suena demasiado fuerte. El módulo
sigue la media de la propia grabación, así que se comporta de forma parecida tanto en una película baja como en una grabación
fuerte.

## Tras una escena silenciosa larga
Si una parte suave dura mucho, el módulo se va adaptando a ella. Cuando vuelve el volumen anterior, el sonido se recupera
en un segundo y medio aproximadamente. Las pausas breves del diálogo no lo descolocan. Lo mismo vale para el interruptor
[Modo nocturno](ui:video.night) durante las películas.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Compresor](ui:mod.compressor).
2. Elige un modo: [Película nocturna](ui:comp.p.night), [Música de fondo](ui:comp.p.background) o
   [Lugar ruidoso](ui:comp.p.noisy). Esto también activa el módulo.
3. Ajusta el deslizador [¿Qué tan uniforme debe ser?](ui:comp.amount) o escribe el número a su lado. Un doble clic vuelve al
   valor del modo elegido.
4. Si aparece un aviso debajo de la imagen, activa el módulo [Limitador](ui:mod.limiter).

## La imagen
La sonoridad de los últimos 20 segundos. La línea tenue es el original; la gruesa es el sonido nivelado. Las zonas rayadas se
suben y las punteadas se bajan. La línea discontinua es la media de la grabación.

## Otros ajustes
- [Bandas](ui:comp.bands) – como una sola o dividido en 3–4 bandas. Con más bandas, los graves no arrastran la voz arriba y
  abajo.
- [Rapidez](ui:comp.attack) y [Recuperación](ui:comp.release) – cuán rápido baja el sonido y cuán rápido vuelve.
- [Subida máxima](ui:comp.maxUp) – las partes suaves nunca suben más que esto.
- [Límite de ruido](ui:comp.floor) – tan por debajo de la media deja de subir el sonido, para no amplificar el ruido.
- [A igual volumen](ui:harm.match) – solo afecta a la comparación: el Original suena con el mismo volumen medio.

## Problemas frecuentes
- **El sonido respira o bombea.** Baja la intensidad o pon una recuperación más larga.
- **Al principio aún está buscando el nivel.** Con una grabación nueva mide la media durante los primeros segundos.
- **El ruido de la grabación sube.** Sube el límite de ruido.

## Límites
- Con ajustes equivocados deja la música sin vida.
- Mientras está activado, la reproducción no es bit-perfecta.
- No funciona por encima de 384 kHz.
