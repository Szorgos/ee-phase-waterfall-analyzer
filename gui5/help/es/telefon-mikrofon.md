---
id: telefon-mikrofon
title: "Tu teléfono como micrófono"
lang: es
group: meres
order: 9
platforms: [linux, pi, windows, macos]
keywords: [teléfono, micrófono, medición, prueba de ruta, calibración, Android]
phrases: [medir con mi teléfono, usar el móvil como micrófono, no tengo micrófono de medición]
related: [elso-szobameres, mikrofon-kalibracio, vezerles-telefonrol]
checked: 8362dfa
source: f0a677a03111
---

**En resumen:** medir con un teléfono es **experimental**. Solo puedes ver el resultado: no se crea ninguna corrección a
partir de él. La app móvil para esto aún no se ha publicado.

## ¿Para qué sirve?
Sin cables largos: colocas el teléfono en el punto de escucha y la grabación llega al equipo por Wi-Fi.

El teléfono puede recortar graves y agudos, y la prueba no puede revelarlo. Por eso el programa no sugiere filtros desde una
medición con teléfono, y por eso aparece [Experimental](ui:rmic.experimental) junto a
[Micrófono de medición del teléfono](ui:rmic.title) en el ordenador.

## Cuándo usarlo
Si solo quieres hacerte una idea de cómo es la curva. Para corregir, mide con un micrófono conectado al ordenador.

## ¿Qué necesitas?
- Un teléfono con Android 10 o posterior, emparejado con tu ordenador.
- Permiso de administrador para el teléfono (se configura en el ordenador en [Mando desde el teléfono](ui:remote.title)).
- Conexión Wi-Fi y permiso de micrófono en el teléfono.
- Un archivo de calibración, si tienes uno.

## Pasos
1. En la app del teléfono abre [Micrófono de medición y calibración](ui:ph.mic.open).
2. Elige el micrófono; si tienes archivo de calibración, añádelo con [Calibración…](ui:ph.mic.chooseCal).
3. Pulsa [Activar durante 10 minutos](ui:ph.mic.arm).
4. En el ordenador, en el paso 1 de la medición de sala, bajo [Micrófono de medición del teléfono](ui:rmic.title), pulsa
   [Probar ahora](ui:rmic.testNow) (unos 25 segundos, suena ruido por la salida). No muevas el teléfono.
5. Si la ruta queda verificada, coloca el teléfono en el punto de escucha e inicia la medición en el ordenador o en el
   teléfono con [Iniciar medición](ui:ph.mic.measureStart).

Puedes ver el resultado en la vista de Medición del ordenador. No hay curva corregida ni filtros sugeridos, y
[Aplicar corrección](ui:room.applyBtn) no se puede pulsar.

## ¿Qué vas a oír?
Durante la medición el ordenador reproduce una señal de prueba por los altavoces.

## Errores frecuentes
- **Saltarse la prueba de ruta.** Solo puedes medir con teléfono en una ruta verificada.
- **Un micrófono Bluetooth.** No se puede usar porque comprime el sonido.
- **La prueba bloquea el teléfono.** Significa que el teléfono altera la grabación o que estorbaron el ruido, el nivel o la
  deriva de reloj. Inténtalo de nuevo.

## Límites
- De una medición con teléfono no se crea corrección, refinamiento, propuesta de graves ni sugerencia de corte subsónico, y
  tampoco se puede activar el suavizado de fase.
- Si la serie tiene además puntos medidos con un micrófono conectado al ordenador, borra los puntos del teléfono: la
  corrección vuelve a estar disponible.
- La marca «Recomendado» solo ayuda a elegir entre los micrófonos del teléfono.
- Un micrófono integrado no suele tener archivo de calibración, así que el resultado es menos preciso.
- La grabación viaja al ordenador sin cifrar por la red local.
- La prueba no puede detectar todos los tipos de procesamiento de sonido.
- La grabación no se guarda en un archivo.
