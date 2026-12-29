---
id: fejhallgatok-osszevetese
title: "Comparar auriculares"
lang: es
group: eszkozok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [comparación, auriculares, intraurales, medición, compra]
phrases: [qué auriculares comprar, comparar dos auriculares, diferencia entre dos cascos]
related: [kesz-profil-fejhallgatohoz, celgorbe-illesztes]
checked: 15b7bf5
source: 4f05e8fabc81
---

**En resumen:** dibuja una encima de otra las curvas medidas de hasta tres auriculares para que veas en qué se diferencian.

## ¿Para qué sirve?
Es difícil imaginar por una descripción qué significa sonido «cálido» o «punzante». Las curvas muestran cuál da más graves y
cuál tiene agudos que sobresalen.

## Cuándo usarlo
Antes de comprar, o si quieres entender por qué tus dos auriculares suenan distinto.

## Pasos
1. En la página [Herramientas](ui:nav.tools), bajo [Comparación de auriculares](ui:hpc.cardTitle), pulsa
   [Abrir comparación](ui:hpc.cardOpen).
2. En la sección [Catálogo de modelos](ui:hpc.catalogTitle), busca el primer modelo y haz clic en él.
3. Añade el segundo y, si quieres, un tercero.
4. Mira las curvas. Los graves están a la izquierda y los agudos a la derecha. La banda muestra el objetivo, un sonido
   equilibrado.
5. Con [Calcular corrección](ui:hpc.computeFit) puedes ver hasta dónde podría mejorar cada modelo con un EQ.

El botón [EQ activo](ui:hpc.activeEqBtn) dibuja tu ajuste actual de EQ sobre la curva. Solo aparece para los auriculares
para los que creaste un perfil con [Ajustar a mi objetivo](ui:hpc.fitBtn).

## ¿Qué vas a oír?
Nada, es solo un dibujo. Tu sonido actual no cambia.

## Errores frecuentes
- **Comparas curvas de distintos bancos de medición.** Un banco es un oído artificial. Con otro oído, incluso los mismos
  auriculares dan una curva distinta. Debajo de cada modelo la lista indica quién lo midió y a menudo con qué banco. Elige
  mediciones compatibles; también puedes escribir el nombre de quien midió en el buscador.
- **Sacas conclusiones de pequeños dientes.** Por encima de 8 kHz la curva cambia mucho solo por cómo apoyan los auriculares.
- **Comparas auriculares de diadema con intraurales.** Tienen objetivos distintos, así que las dos curvas no pueden
  compararse directamente.

## Límites
- La curva muestra el tono. No muestra comodidad, sensación de espacio ni volumen.
- Las mediciones fueron hechas por otras personas, cada una en una unidad. El programa las descarga, así que necesitas
  internet.
- Puedes cargar tu propia medición con [Archivo propio…](ui:hpc.uploadOwn), desde un archivo .txt o .csv.
