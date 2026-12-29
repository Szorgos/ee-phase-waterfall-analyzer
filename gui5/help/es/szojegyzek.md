---
id: szojegyzek
title: "Glosario breve"
lang: es
group: szojegyzek
order: 1
platforms: [linux, pi, windows, macos]
keywords: [palabras, términos, significado, abreviatura]
phrases: [qué significa esta palabra, qué es, términos técnicos, no entiendo el término]
related: [elso-inditas]
checked: 15b7bf5
source: 6e37f2c7e6c8
---

**En resumen:** los términos técnicos usados en el programa, cada uno en una o dos frases.

- **Archivo de calibración** – descripción de los errores propios del micrófono de medición. El programa lo usa para corregir
  la medición.
- **ASIO** – ruta directa a la tarjeta de sonido en Windows, mediante el controlador del fabricante de la tarjeta.
- **Banda** – un cambio individual hecho por el EQ: un punto, una cantidad y una anchura.
- **Bit-perfecto** – la tarjeta de sonido recibe exactamente los mismos datos que hay en el archivo. Cuando actúa el EQ u
  otro módulo, el sonido deja de ser bit-perfecto, y eso es normal.
- **Búfer** – sonido preparado por adelantado. Un búfer mayor implica menos cortes pero más retardo.
- **Clipping (recorte)** – la señal es mayor de lo que admite la salida, por lo que distorsiona.
- **Crossfeed** – para auriculares: deja pasar un poco del lado izquierdo al derecho y al revés, como con altavoces.
- **Crossover (divisor de frecuencias)** – divide el sonido: los graves van al woofer y los agudos al tweeter.
- **Curva objetivo** – el sonido al que apunta una corrección. Auriculares y salas necesitan curvas distintas.
- **DAC** – la pieza o caja externa que convierte los datos del ordenador en una señal que puedes oír.
- **dB (decibelio)** – mide una diferencia de volumen. 1 dB apenas se nota, 3 dB se nota fácilmente, 10 dB suena más o menos
  el doble de fuerte.
- **dBFS** – nivel del sonido digital. 0 es el valor máximo posible, por eso los números son negativos.
- **Decramp** – hace el EQ más preciso en las notas más agudas.
- **Dither** – ruido muy suave e intencionado que oculta errores de redondeo.
- **DoP** – una forma de enviar sonido DSD por una ruta pensada para otro formato.
- **DSD** – formato especial de música de alta resolución.
- **DSP** – modificar el sonido mediante cálculo. Los módulos de Aqulify forman juntos la cadena DSP.
- **EQ (ecualizador)** – sube o baja el volumen de zonas elegidas del sonido.
- **Fase** – indica cuándo llegan notas de distinta altura unas respecto a otras.
- **FIR e IIR** – dos formas de calcular el EQ. IIR es rápido; FIR puede añadir retardo, pero mantiene el tiempo relativo de
  las notas.
- **Frecuencia (Hz)** – altura de un sonido. 50 Hz es grave profundo, 1.000 Hz (1 kHz) el centro de la voz, 10.000 Hz brillo.
- **Frecuencia de muestreo (kHz)** – cuántas miles de veces por segundo mide el ordenador el sonido. En CD es 44,1 kHz.
- **Latencia (ms)** – cuánto más tarde se oye el sonido. 1.000 ms es un segundo.
- **Limitador** – frena picos demasiado grandes para que el sonido no distorsione.
- **Modo de sala** – nota grave que el tamaño de la sala refuerza o debilita.
- **Modo exclusivo** – el reproductor usa la tarjeta de sonido solo y se omite el mezclador del sistema.
- **Módulo** – parte del programa que se puede activar y desactivar, como el EQ o el Limitador.
- **Motor** – parte del programa que corre en segundo plano y procesa el sonido.
- **PCM** – sonido digital habitual, por ejemplo en un CD o en archivos FLAC.
- **Perfil** – ajuste de sonido guardado con un nombre.
- **Preamp** – nivel general del EQ. Cuando realzas algo, debe bajar para que el sonido no distorsione.
- **Profundidad de bits** – cuántos dígitos usa el ordenador para el volumen de un instante. 16 bits es habitual en CD y 24
  bits en grabaciones de estudio.
- **Q** – anchura de una banda de EQ. Un número pequeño es ancho; uno grande, estrecho.
- **ReplayGain** – iguala el volumen de las pistas para no tener que tocar el volumen todo el tiempo.
- **Respuesta al impulso (IR)** – la «huella dactilar» de una sala, altavoz o filtro en un archivo de sonido. La carga el
  módulo Convolucionador.
- **Reverberación** – cuánto tiempo permanece el sonido en la sala tras detenerse la música.
- **Subsonic (corte subsónico)** – elimina sonidos muy graves, apenas audibles, para que el altavoz no trabaje en vano.
