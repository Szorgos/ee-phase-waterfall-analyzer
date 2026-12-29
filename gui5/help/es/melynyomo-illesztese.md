---
id: melynyomo-illesztese
title: "Ajuste de subwoofer (2.1)"
lang: es
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [sub, subwoofer, crossover, fase, retumbe, corte, 2.1, pendiente, ajuste]
phrases: [cómo configurar mi subwoofer, graves retumbones, dónde poner el corte, fase 0 o 180 grados, ajustar sub con altavoces]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: f5511150
source: 6a25106c9f20
---

**En resumen:** en cinco pasos mides tus altavoces y tu subwoofer por separado, luego el programa te dice dónde poner los
mandos del subwoofer (frecuencia de corte, volumen y pendiente si la tiene), y compara la fase de 0° y 180° con dos
mediciones cortas. **Esta función es experimental; el programa no cambia nada en tu cadena de audio ni en el subwoofer.**

## ¿Para qué sirve?
Cuando un subwoofer y los altavoces principales suenan juntos, el solapamiento puede provocar picos retumbones o
cancelaciones. La pestaña [Subwoofer](ui:meas.page.subalign) ayuda a encontrar la transición más suave evitando que el
subwoofer se vuelva localizable.

## Pasos
1. **[1. Preparación](ui:subalign.step.1):** indica si los altavoces se alimentan desde la salida paso alto del subwoofer, si
   el subwoofer tiene interruptor de pendiente y hasta qué altura puede sonar el subwoofer (por defecto: 70 Hz). Coloca el
   micrófono de medición en el punto de escucha y ejecuta [Iniciar prueba de nivel](ui:subalign.s1.levelStart).
2. **[2. Altavoces](ui:subalign.step.2):** apaga o baja el subwoofer y mide solo los altavoces. El programa estima el corte
   inferior de los altavoces.
3. **[3. Subwoofer](ui:subalign.step.3):** silencia los altavoces, vuelve a encender el subwoofer y mide. El programa
   comprueba que solo haya sonado el subwoofer; si los altavoces siguieron sonando o el sub ya sonaba en el paso 2, te indica
   exactamente qué falló y te deja repetir.
4. **[4. Propuesta](ui:subalign.step.4):** el gráfico muestra la banda verde esperada, la curva objetivo, el corte inferior
   de los altavoces y el corte sugerido. Al mover el deslizador del límite superior se recalcula de inmediato. Ajusta los
   mandos físicos de tu subwoofer en consecuencia.
5. **[5. Comprobación](ui:subalign.step.5):** vuelve a encender los altavoces y realiza dos mediciones conjuntas con fase a
   0° y 180°. El programa te indica qué ajuste funciona mejor. Después pulsa
   [Continuar a la corrección de sala](ui:subalign.goToRoom) para hacer la corrección completa de la sala.

## Conviene saber
- **Tus altavoces no están protegidos** salvo que estén conectados a través de la salida paso alto del subwoofer: siguen
  recibiendo todas las frecuencias graves. Si tu subwoofer tiene salida filtrada, conviene usarla.
- **La fase nunca se adivina por cálculo**, porque las mediciones separadas no comparten referencia de fase. Solo las dos
  mediciones conjuntas deciden entre 0° y 180°.
- **Micrófono de teléfono:** un micrófono de móvil puede recortar los graves profundos, así que se recomienda un micrófono de
  medición real.
- **Salir a mitad de medición:** cambiar de vista o cerrar detiene limpiamente un barrido en curso y conserva los pasos
  completados dentro de la sesión.
