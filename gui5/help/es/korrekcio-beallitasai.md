---
id: korrekcio-beallitasai
title: "Ajustes de la corrección"
lang: es
group: meres
order: 3
platforms: [linux, pi, windows, macos]
keywords: [corrección, curva objetivo, graves, agudos, headroom, A/B]
phrases: [demasiada o poca corrección, ajustes de corrección de sala, cuántos graves conservar]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, profil-mentese, preamp-tulvezerles]
checked: 8362dfa
source: b9dd38186db1
---

**En resumen:** después de medir, aquí decides cómo debe ser la corrección antes de aplicarla.

## ¿Para qué sirve?
La medición muestra qué hace la sala. Con los ajustes indicas cómo quieres que suene y el programa calcula los filtros de
corrección (bandas de EQ o ecualizador). Es la sección [Corrección de sala (EQ)](ui:meas.eqTitle) del panel lateral.

## Cuándo usarlo
Después de una medición, si la sugerencia suena demasiado gruesa, demasiado fina o no te convence.

## Pasos
1. Si mediste ambos canales, pon [Modo de corrección:](ui:rw.modeLabel) en [Por canal (recomendado)](ui:rw.modeSplit) o
   [Corrección compartida](ui:rw.modeCommon).
2. Da forma a la curva objetivo (el sonido que deseas) con los deslizadores [Graves](ui:rw.bass) y [Agudos](ui:rw.treble).
3. [Margen de seguridad (Headroom)](ui:rw.headroom) es el margen que deja el programa para los realces.
4. En la lista [Filtros sugeridos](ui:rw.filtersTitle) puedes activar y desactivar bandas una por una.
5. Pulsa [Aplicar corrección](ui:room.applyBtn); también está disponible en la tarjeta [Escuchar](ui:res.listen.title).
6. Compara en la página [Resultado](ui:meas.page.result) con los botones [Original](ui:res.listen.original) y
   [Corregido](ui:res.listen.corrected). Si no te gusta: [Deshacer](ui:room.undoBtn).
7. Si queda bien: [Guardar como perfil](ui:room.saveProfileBtn).

En [Detalles avanzados ▼](ui:rw.advancedToggle) también puedes elegir otra curva objetivo, suavizado y frecuencia de codo
(la frontera entre graves y agudos).

## ¿Qué vas a oír?
Menos retumbe y graves más uniformes. En [Escuchar](ui:res.listen.title) puedes oír la diferencia.

## Errores frecuentes
- **Desaparecen tus propias bandas de EQ.** Aplicarlas las sustituye, así que guárdalas antes en un perfil.
- **Los interruptores no hacen nada al instante.** Solo surten efecto al pulsar Aplicar corrección.
- **Un altavoz suena más fuerte.** El programa te avisa pero no lo corrige; usa el balance de volumen.

## Límites
- No se crea corrección a partir de una serie medida con micrófono de teléfono.
- El programa recorta sobre todo picos por debajo de 500 Hz. Realza como máximo 3 dB en total.
- Con el objetivo [Conservar el sonido (solo problemas de sala) – también con micrófono sencillo](ui:rw.targetPreserve), no se pueden cambiar graves, agudos
  ni codo.
- Si la corrección necesita reducir el preamp (bajar el sonido general), el programa también activa el limitador para evitar
  distorsión.
- La sugerencia de [Corte subsónico](ui:subrec.title) nunca se activa sola.
