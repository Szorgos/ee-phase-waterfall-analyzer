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
source: 49feb7375ac9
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
3. Haz clic derecho en una carpeta, un álbum, una pista o una película, elige [Añadir a lista de reproducción](ui:lib.addTo) y allí la lista.
4. Haz clic en la lista: se abre a la derecha. Con [Añadir…](ui:lib.addItems) también puedes elegir aquí desde tus carpetas.

## Editar una lista
- **Orden:** agarra los puntos al principio de una fila y arrástrala a su sitio. Con el teclado: Alt y la flecha arriba o
  abajo.
- **Quitar:** con la tecla Supr o con [Eliminar de la lista de reproducción](ui:lib.removeFromList) en el menú de la fila. El archivo se conserva.
- **Deshacer:** después de quitar, con [Deshacer](ui:ui5.undo) en el mensaje, o en cualquier momento con Ctrl+Z.
- **Varios a la vez:** Ctrl o Mayús + clic, y luego los arrastras o los quitas juntos.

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
- **Dice que no se encuentra el archivo.** El archivo se movió o su unidad no está conectada. Se omite al reproducir, pero
  sigue en la lista. Si ya no lo necesitas, [Quitar los que faltan](ui:lib.missingRemove) lo quita.
- **La lista inteligente está vacía.** Las condiciones son demasiado estrictas o a los archivos les falta ese dato, como el
  género.
- **Hay pocas pistas.** Una lista nueva tiene un límite de 50. Escribe un número mayor o 0.

## Límites
- Las reglas miran los datos guardados en los archivos. Si esos datos están mal, la lista también lo estará.
- Las listas se crean con pistas y películas de la biblioteca, no con emisoras de radio.
- Deshacer funciona hasta que se reinicia el programa.
