---
id: bal-jobb-bekotes
title: "Conexión izquierda–derecha: ¿un cable invertido?"
lang: es
group: meres
order: 7
platforms: [linux, pi, windows, macos]
keywords: [cableado, polaridad, cable, graves débiles, invertido]
phrases: [cables cambiados, altavoz conectado al revés, cable rojo y negro, altavoces fuera de fase]
related: [elso-szobameres, ellenorzo-meres, basszus-osszhang]
checked: 15b7bf5
source: 79c05a75900e
---

**En resumen:** a partir de la medición, el programa te dice si probablemente un altavoz está conectado al revés.

## ¿Para qué sirve?
Si los cables rojo y negro están cambiados en un altavoz, ambos altavoces trabajan uno contra el otro. Los graves quedan
débiles y la voz no viene del centro.

## Cuándo usarlo
No hace falta iniciarlo: tras una medición de dos canales, la sección [Conexión izquierda–derecha](ui:lrpol.title) aparece
sola.

## ¿Qué significa el resultado?
- [Sin indicios de conexión invertida](ui:lrpol.none.title) – no hay nada que hacer.
- [Los graves se cancelan parcialmente](ui:lrpol.bass_only.title) – más bien se debe a la sala o a la colocación. Echa un
  vistazo al cable igualmente.
- [Señal mixta, pero los graves suman bien](ui:lrpol.broadband_only.title) – también puede deberse a una reflexión o a dos
  altavoces distintos.
- [Probablemente un altavoz está conectado al revés](ui:lrpol.both.title) – empieza por los cables.

## Pasos
1. Apaga el amplificador.
2. En ambos altavoces, comprueba que el cable vaya del borne rojo al rojo. Compruébalo también en el amplificador.
3. Si encuentras un error, corrige el cableado y mide de nuevo.
4. Si ahora no puedes cambiar el cable, pulsa [Invertir canal derecho](ui:lrpol.invertBtn). Esto invierte un lado por
   software.
5. Usa [Medición de verificación…](ui:verify.openBtn) para ver si ayudó.

## ¿Qué vas a oír?
Si el cable estaba realmente invertido, los graves ganan cuerpo y la voz vuelve al centro.

## Errores frecuentes
- **Corregiste el cable pero dejaste activada la inversión por software.** Ahora vuelve a estar al revés. Pulsa
  [Deshacer inversión](ui:lrpol.undoBtn).
- **La inversión desapareció tras la corrección de sala.** Aplicar la corrección la restablece. Vuelve a activarla.

## Límites
- Es una probabilidad, no una prueba. La sala puede dar una imagen parecida.
- En una medición cargada desde archivo, aquí no se puede invertir el canal.
