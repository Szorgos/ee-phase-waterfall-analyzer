---
id: latvany-nezet
title: "Juego de luces: cinco visuales 3D para tu música"
lang: es
group: hangzas
order: 21
platforms: [linux, pi, windows, macos]
keywords: [juego de luces, visual, 3D, tubo temporal, túnel, embudo, perlas, tubo de perlas, estéreo, paleta]
phrases: [visualizador de música 3D, qué significan los ejes, movimiento tranquilo del túnel, movimiento reducido]
related: [vizeses, analog-nezet, grafikon-kezelese]
checked: be48442d
source: caf4f6aeaa56
---

**En resumen:** cinco visuales 3D dibujados a partir del espectro real de audio; no alteran el sonido.

## ¿Qué significan las direcciones?
- **Altura del tono:** en [Tubo temporal](ui:vis.kind.tube), [Perlas](ui:vis.kind.pearls) y
  [Tubo de perlas](ui:vis.kind.pearltube), el tono va de izquierda (graves) a derecha (agudos). En
  [Túnel](ui:vis.kind.tunnel) y [Embudo](ui:vis.kind.funnel), los graves están abajo y los agudos arriba.
- **Volumen:** la distancia desde el eje central (o la altura en Perlas) refleja lo fuerte que es cada frecuencia.
- **Números:** los tubos muestran la frecuencia debajo; Perlas muestra frecuencia, nivel (dB, relativo al pico actual de la
  música) y tiempo transcurrido (s).
- **Tiempo:** Tubo temporal y Tubo de perlas envuelven los últimos segundos alrededor del cilindro; Túnel y Embudo apilan
  anillos en el tiempo; Perlas se desplaza hacia atrás a medida que envejece.
- **Canales izquierdo y derecho:** en [Túnel](ui:vis.kind.tunnel) y [Embudo](ui:vis.kind.funnel), la mitad izquierda es el
  canal izquierdo y la derecha el derecho. Si un motor antiguo no envía espectros estéreo separados, ambos lados dibujan el
  espectro común y aparece una pequeña nota en pantalla.

## Pasos
1. Abre la página [Sonido](ui:view.sound) y elige [Juego de luces](ui:vis.tab) arriba.
2. Elige uno de los cinco visuales y una paleta de colores (cada visual recuerda su propia paleta).
   [Arcoíris](ui:vis.pal.szivarvany) colorea por tono y las demás paletas por volumen; las perlas van siempre coloreadas por
   tono.
3. **Girarlo:** arrastra con el ratón y usa la rueda para hacer zoom. Con el teclado usa las flechas, + y −; Inicio
   restablece la vista. Ningún visual gira solo.
4. En [Ajustes](ui:nav.settings) los tubos tienen [Diámetro](ui:vis.diameter) y [Rotación](ui:vis.turnMode): el tubo gira al
   ritmo o en el tiempo que elijas. Los demás visuales tienen velocidad, y Túnel tiene dirección
   ([Se acerca](ui:vis.tunnel.toward) / [Se aleja](ui:vis.tunnel.away)) y movimiento ([Tranquilo](ui:vis.tunnel.calm) /
   [Vivo](ui:vis.tunnel.lively)).
   Ahí mismo está el [Nivel de calidad](ui:vis.level): un nivel más alto se ve mejor pero carga más la tarjeta gráfica. El
   ajuste es común con la cascada 3D. Si dibujar resulta demasiado para el equipo, pasa solo a un modo más ligero.
5. Haz clic en [Pantalla completa](ui:analog.fullscreen.enter) o doble clic en el lienzo para ampliar.

## Comodidad y movimiento reducido
- Deja Túnel en [Tranquilo](ui:vis.tunnel.calm) si el movimiento te molesta: no balancea y el centro queda quieto.
- Cuando tu sistema tiene activado el movimiento reducido, ningún visual gira ni se balancea: solo la forma sigue a la
  música.

## ¿Qué vas a oír?
Nada. La vista solo dibuja la señal de audio saliente.
