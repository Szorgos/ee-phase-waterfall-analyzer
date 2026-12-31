---
id: kesz-profil-fejhallgatohoz
title: "Un perfil listo para tus auriculares"
lang: es
group: kezdo
order: 2
platforms: [linux, pi, windows, macos]
keywords: [auriculares, cascos, AutoEq, OPRA, EQ, importar]
phrases: [configurar mis auriculares, mejor sonido en mis auriculares, ajustes listos para cascos, encontrar mi modelo de auriculares]
related: [profil-mentese, video-kesik, torz-vagy-recseg]
checked: be48442d
source: b223542f1c7c
---

**En resumen:** busca tu modelo de auriculares y carga un ajuste de sonido ya preparado para él.

## ¿Para qué sirve?
Cada auricular suena un poco distinto: uno tiene muchos graves, otro tiene agudos punzantes. Otras personas ya han medido la
mayoría de modelos conocidos y han calculado una corrección a partir de la medición. Llamamos **perfil** a esa corrección.
Ajusta el ecualizador (el **EQ**) por ti.

## Cuándo usarlo
Para auriculares e intraurales. No está pensado para altavoces, donde también cuenta la sala: para esos hace falta una
medición de sala.

## Pasos
1. Abre la pestaña [Herramientas](ui:nav.tools) y, en [Importador de perfiles y AutoEq](ui:imp.title), pulsa
   [Buscar e importar](ui:tools.btnAutoEq).
2. Quédate en la pestaña [Búsqueda de auriculares en AutoEq (+8.850 modelos)](ui:imp.tabOnline).
3. Escribe el modelo, por ejemplo solo el número o parte del nombre.
4. Un modelo puede tener varios resultados porque varias personas lo han medido. Debajo de cada fila ves quién lo hizo. Si no
   sabes cuál elegir, empieza por el primero.
5. Pulsa [Cargar](ui:imp.load) a su lado. El perfil actúa de inmediato y se añade a tu lista. La medición y la curva objetivo
   se descargan con él si están disponibles; las verás en el gráfico de la página Sonido.
6. Cierra la ventana y abre la pestaña [Sonido](ui:view.sound). Mientras suena música, alterna entre
   [Procesado](ui:ab.processed) y [Original](ui:ab.original).

Si tu modelo no está ahí, prueba la pestaña [Base de datos OPRA EQ](ui:imp.tabOpra). Esta base de datos se descarga una vez,
unos 12,6 MB.
Un ajuste cargado desde aquí también muestra la curva medida si se ha medido un auricular del mismo nombre; si no, el
programa lo indica.
La lista de variantes muestra además para qué objetivo se hizo cada una, si la base de datos lo indica.

Los perfiles cargados aparecen también en una lista en la página [Herramientas](ui:nav.tools). Fíltrala con
[Encontrar un perfil…](ui:preset.searchPh) y vuelve a uno anterior con [Aplicar](ui:bj.apply).

## ¿Qué vas a oír?
Un sonido más equilibrado: las zonas demasiado fuertes dan un paso atrás y las débiles salen adelante. Al principio puede
resultar extraño. Escucha media hora antes de decidir. Al comparar, el programa iguala ambos volúmenes para que lo más fuerte
no parezca mejor sin más.

## Errores frecuentes
- **La música suena más baja.** Es a propósito. El perfil baja el nivel general para que los sonidos realzados no
  distorsionen. Sube el volumen.
- **Cargaste el perfil equivocado.** Modelos con nombres parecidos pueden sonar muy distintos. Comprueba el nombre exacto en
  los auriculares.
- **Dos correcciones a la vez.** Apaga el ecualizador en la propia app de los auriculares o en tu reproductor de música.

## Límites
- La búsqueda funciona solo con el programa; descargar un perfil requiere además internet.
- Un perfil se creó para un par concreto medido. El tuyo puede variar un poco, igual que unas almohadillas gastadas o cómo
  te los colocas.
