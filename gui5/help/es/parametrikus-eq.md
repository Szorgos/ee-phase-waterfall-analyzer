---
id: parametrikus-eq
title: "EQ paramétrico"
lang: es
group: hangzas
order: 1
platforms: [linux, pi, windows, macos]
keywords: [EQ, ecualizador, banda, graves, agudos, Q]
phrases: [cambiar el tono, ecualizador, sonido demasiado chillón, demasiados agudos, agudos ásperos, sonido apagado, realzar voces]
related: [preamp-tulvezerles, kesz-profil-fejhallgatohoz, eq-szuromodok, grafikon-kezelese]
checked: 15b7bf5
source: 7f93dd159f18
---

**En resumen:** el EQ (ecualizador) te permite subir o bajar una parte concreta del sonido.

## ¿Para qué sirve?
Si los graves retumban, los agudos pinchan o las voces suenan apagadas, aquí puedes corregirlo. «Paramétrico» significa que
tú eliges dónde cambia el sonido, cuánto cambia y cuán ancho es el cambio. Cada cambio así se llama **banda**.

## Cuándo usarlo
- Para hacer pequeños retoques al sonido de tus auriculares o altavoces.
- Cuando cargaste un perfil pero quieres un poco más de graves o un poco menos de agudos.

Para auriculares conviene empezar con un perfil listo. Para altavoces en una sala, mide primero y ajusta después a mano.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige el módulo [Ecualizador](ui:mod.eq).
2. Haz doble clic en la curva donde quieras un cambio. Aparece una nueva banda y el EQ se activa.
3. Arrastra el punto arriba (más fuerte) o abajo (más suave). Arrástralo a los lados para elegir otra zona del sonido.
4. **Q** fija la anchura. Un número pequeño es un cambio ancho; un número grande, uno estrecho. Haz doble clic en uno de los
   deslizadores de la banda para volver a su valor inicial, como 0 dB.
5. Escucha y luego alterna entre [Procesado](ui:ab.processed) y [Original](ui:ab.original).

2–3 dB puede ser un buen comienzo; decide con tus oídos. dB es la unidad de diferencia de volumen. El botón
[Eliminar](ui:band.delete) borra una banda que no quieras; puedes deshacerlo durante unos segundos. La
[Tabla de bandas](ui:eq.table) debajo del gráfico también muestra las bandas en números; se abre sola con la primera banda.

## Qué hace cada tipo de banda
Elige en la lista [Tipo:](ui:band.type) dentro de los ajustes de la banda. Casi siempre necesitarás estos:
- **Bell** – sube o baja una zona. Es la opción habitual.
- **Lo-shelf** – todos los graves juntos, por debajo del punto elegido.
- **Hi-shelf** – todos los agudos juntos, por encima del punto elegido.
- **Hi-pass** – recorta todo por debajo del punto. **Lo-pass** recorta todo por encima.

## ¿Qué vas a oír?
Cambia el tono. Alrededor de 100 Hz está el cuerpo de los graves, de 1 a 4 kHz la claridad de las voces y el habla, y por
encima de 8 kHz el brillo. (Hz indica la altura del sonido: números pequeños son graves, grandes son agudos.) Estos valores
son aproximados.

## Errores frecuentes
- **Subirlo todo.** Más fuerte parece mejor al principio. Prueba en cambio a bajar lo que te molesta.
- **La música suena más baja.** Es a propósito. Si un realce fuera a distorsionar, el programa baja el nivel general.
- **Temes estropear el perfil.** Si modificas un perfil descargado o importado, el programa crea uno nuevo cuyo nombre acaba
  en «– custom». En un perfil propio, en cambio, guarda el cambio automáticamente. Guarda con otro nombre antes de
  experimentar.
- **Solo cambia un lado.** Activaste [Separar I / D](ui:eq.splitBtn) en el menú [Más ajustes](ui:eq.moreMenu), así que
  izquierda y derecha tienen sus propias bandas. El botón [Enlazar…](ui:eq.mergeBtnDots) aplica las bandas del lado izquierdo
  a ambos.

## Límites
- Puedes tener hasta 32 bandas.
- El EQ no puede quitar el eco de una sala ni añadir graves que un altavoz no es capaz de reproducir.
- Por encima de 384 kHz el EQ no actúa y la señal pasa sin cambios. Esos archivos son muy poco comunes.
