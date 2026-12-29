---
id: hangminoseg-fokozatok
title: "Niveles de calidad de sonido"
lang: es
group: hangzas
order: 17
platforms: [linux, pi, windows, macos]
keywords: [calidad, nivel, latencia, carga del procesador, vídeo, límite en vivo]
phrases: [mejor calidad, qué nivel de calidad elegir, mejor sonido o menos retardo]
related: [video-kesik, terhelesjelzo, parametrikus-eq]
checked: cad1727
source: 2ecb46aa9222
---

**En resumen:** un botón decide qué importa más: poco retardo o cálculo más preciso.

## ¿Para qué sirve?
El EQ, el limitador y algunos otros módulos pueden calcular con distinta precisión. El nivel los ajusta juntos. No cambia
niveles, curvas ni qué módulos están activados (salvo Mejor, ver abajo).

## Cuándo usarlo
- [Carga baja](ui:sq.tierLow): para vídeo, llamadas y equipos lentos.
- [Equilibrado](ui:sq.tierBalanced): para el uso diario, con filtros más largos.
- [Mejor](ui:sq.tierBest): para escuchar música, si tu equipo puede con ello.

## Pasos
1. En la pestaña [Herramientas](ui:nav.tools), pulsa [Abrir](ui:sq.openBtn) junto a [Calidad de sonido](ui:sq.title).
2. En la fila [Nivel](ui:sq.tierLabel), elige el que te convenga.
3. Mira la sección [Latencia](ui:sq.latencySection).
4. Si no te convence: [Volver al nivel anterior](ui:sq.undoBtn).

Aquí también se ajusta [Límite de latencia en vivo](ui:sq.cap.title). Limita el retardo para el sonido de otros programas.
En modo [Automático](ui:sq.cap.mode.auto) es corto para reproductores de vídeo conocidos y largo para música. En Windows y
macOS también es corto para navegadores. En Linux el navegador no se reconoce: para vídeo allí elige
[Siempre corto](ui:sq.cap.mode.short). Con latencia baja trabajan filtros más cortos en lugar de los de fase lineal, así que
el sonido puede cambiar ligeramente.

## ¿Qué vas a oír?
En la mayoría de los equipos y con casi toda la música la diferencia es pequeña. El retardo del nivel más alto se nota en
vídeo: los labios y el sonido pueden desfasarse.

## Errores frecuentes
- **Nivel Mejor con vídeo.** Elige un nivel más bajo o Siempre corto.
- **La etiqueta [Personalizado](ui:sq.badgeCustom).** Significa que también cambiaste algún módulo a mano. Elegir un nivel la
  sobrescribe.

## Límites
- Mejor activa el módulo Canales solo si allí no hay ningún nivel, polaridad ni retardo fijados. Entonces añade dither con
  modelado de ruido a la salida (ruido muy suave que suaviza errores de redondeo).
- En el sobremuestreo, el nivel solo fija la calidad del filtro, no la frecuencia objetivo.
- En Windows y macOS el programa no sabe si el navegador está reproduciendo música o vídeo. Allí puedes marcarlo para
  música.
