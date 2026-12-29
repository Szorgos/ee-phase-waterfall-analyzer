---
id: listak-okos-listak
title: "Listas de reproducción y listas inteligentes"
lang: es
group: zene
order: 2
platforms: [linux, pi, windows, macos]
keywords: [lista de reproducción, playlist, lista inteligente, regla, favoritos, aleatorio]
phrases: [reunir mis favoritos, crear una lista de reproducción, lista automática, canciones que hace mucho que no escucho]
related: [zenetar, zenelejatszas]
checked: 15b7bf5
source: 2a7c8b4bfa0c
---

**En resumen:** una lista normal la llenas tú; una lista inteligente la llena el programa según tus reglas.

## ¿Para qué sirve?
Una lista normal es como una cinta recopilatoria. Una **lista inteligente** es en cambio una regla: por ejemplo «jazz que no
he escuchado en medio año». Cuando llega música nueva a la biblioteca que cumple la regla, se añade sola.

## Cuándo usarlo
Listas normales para ocasiones, como una cena. Listas inteligentes para una colección grande, cuando quieres que el programa
elija por ti.

## Una lista normal
1. Abre la página [Biblioteca](ui:view.library) y luego la pestaña [Listas de reproducción](ui:lib.lists).
2. Abajo, pulsa [Nueva lista de reproducción](ui:lib.newList) y dale un nombre.
3. En un álbum, elige [Añadir a lista de reproducción...](ui:lib.addToList) y selecciona la lista.
4. Haz clic en la lista: se abre a la derecha. Cuando señalas una pista con el ratón (o te mueves con el teclado), aparecen
   los botones [Subir](ui:lib.moveUp), [Bajar](ui:lib.moveDown) y
   [Eliminar de la lista de reproducción](ui:lib.removeFromList).

## Una lista inteligente
1. Abajo, pulsa [Nueva lista de reproducción inteligente](ui:lib.newSmart) y dale un nombre.
2. Usa [+ Condición](ui:lib.addCondition) para añadir una regla. Puedes elegir artista, género, año o veces reproducida, por
   ejemplo.
3. Decide cómo funcionan las condiciones: [deben coincidir todas](ui:lib.matchAll) o
   [puede coincidir cualquiera](ui:lib.matchAny).
4. Fija el orden y el número máximo de pistas. 0 significa todas.
5. Pulsa [Guardar](ui:lib.save).

## Algunas ideas
- **Mi música nueva:** [Añadido](ui:lib.f_added) – [en los últimos … días](ui:lib.o_inLast), 30 días.
- **Pistas olvidadas:** [Última reproducción](ui:lib.f_lastPlayed) – [no en los últimos … días](ui:lib.o_notInLast), 180
  días.
- **Sorpresa:** un género, ordenado por [Aleatorio](ui:lib.s_random).

## Errores frecuentes
- **No puedes añadir una pista a una lista inteligente.** Solo las reglas la llenan. Puedes cambiarlas con
  [Reglas](ui:lib.editRules).
- **La lista inteligente está vacía.** Las condiciones son demasiado estrictas o a los archivos les falta ese dato, como el
  género.
- **Hay pocas pistas.** Una lista nueva tiene un límite de 50. Escribe un número mayor o 0.

## Límites
- Las reglas miran los datos guardados en los archivos. Si esos datos están mal, la lista también lo estará.
- Las listas se crean solo con pistas de la biblioteca, no con emisoras de radio.
