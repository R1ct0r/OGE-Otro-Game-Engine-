# OGE: manual de uso

Todo lo que ves en pantalla, todos los atajos y para qué sirve cada función. Si quieres saber cómo está hecho OGE, lee la segunda parte: [Cómo funciona por dentro](2_Como_funciona_por_dentro.md).

**En este manual**

1. [Antes de empezar](#1-antes-de-empezar)
2. [Tu primer juego en 10 minutos](#2-tu-primer-juego-en-10-minutos)
3. [La pantalla](#3-la-pantalla)
4. [Todos los atajos](#4-todos-los-atajos)
5. [Llevar tus modelos de Blender a OGE](#5-llevar-tus-modelos-de-blender-a-oge)
6. [El menú del espacio 3D](#6-el-menú-del-espacio-3d)
7. [PEGO: físicas](#7-pego-físicas)
8. [Zonas (triggers)](#8-zonas-triggers)
9. [Audio](#9-audio)
10. [Personaje](#10-personaje)
11. [NPCs: compañero](#11-npcs-compañero)
12. [Entorno: lluvia y pasto](#12-entorno-lluvia-y-pasto)
13. [FEGO: fluidos](#13-fego-fluidos)
14. [BOGE: destrucción](#14-boge-destrucción)
15. [ZEGO: telas](#15-zego-telas)
16. [Motores de render: NOGRE, OGRE y NOGE](#16-motores-de-render-nogre-ogre-y-noge)
17. [Materiales](#17-materiales)
18. [Generador de terreno](#18-generador-de-terreno)
19. [Generador de ciudad](#19-generador-de-ciudad)
20. [Extras Animados: armas, magia y pisadas](#20-extras-animados-armas-magia-y-pisadas)
21. [Bases de Blender: tus propios modelos en los generadores](#21-bases-de-blender-tus-propios-modelos-en-los-generadores)
22. [Cinemáticas](#22-cinemáticas)
23. [Addons](#23-addons)
24. [Guardar y exportar tu juego](#24-guardar-y-exportar-tu-juego)
25. [Si algo no funciona](#25-si-algo-no-funciona)

---

## 1. Antes de empezar

- **Windows 10 u 11 de 64 bits**, con una tarjeta gráfica compatible con OpenGL 3.3.
- **Blender 5.0 o posterior**, gratis en [blender.org/download](https://www.blender.org/download/). Se ha probado con las versiones 5.2 y 5.3. OGE lo usa por detrás, sin que tengas que abrirlo.

OGE se abre sin Blender, y puedes generar terrenos y ciudades, jugar y exportar. Necesitas Blender para importar escenas `.blend`, personajes y animaciones `.fbx`, y para usar tus propios modelos en los generadores.

OGE mide en metros: 1 unidad es 1 metro. La altura es el eje Z, igual que en Blender.

## 2. Tu primer juego en 10 minutos

1. Abre `OGE.exe`.
2. En el panel **Generadores Procedurales** (abajo a la izquierda), pulsa **Generar Terreno**.
3. Arriba a la derecha, pulsa el interruptor para pasar de **NOGRE** a **OGRE** (aspecto PS2) o, con otro clic, a **NOGE** (aspecto moderno).
4. Haz clic en un punto vacío, pulsa `Shift + A` y elige **Añadir Luz**. En el panel de la luz, cambia el tipo a **Sol (Sun)**.
5. Pulsa `P` para entrar en el juego. Muévete con `W A S D`, sube con `E` y baja con `Q`. `Esc` vuelve al editor.
6. Para jugar con un personaje, consigue uno y sus animaciones en [Mixamo](https://www.mixamo.com) (formato FBX) y sigue el apartado [Personaje](#10-personaje).
7. Pulsa `Ctrl + S` para guardar el proyecto.
8. Haz clic en un punto vacío, pulsa `Shift + A` y elige **Exportar Juego**. Obtienes un `.exe` que funciona en otros PC con Windows sin instalar nada.

## 3. La pantalla

![La pantalla de OGE al abrirlo](imagenes/interfaz.png)

| Zona | Qué es |
|---|---|
| **Barra de arriba a la izquierda** | Nombre de la escena, fotogramas por segundo, objeto seleccionado y modo en el que estás. |
| **Outliner** | Lista de todos los objetos. Haz clic en uno para seleccionarlo, o escribe en **Filtrar** para buscarlo. **Vincular .blend** conecta la escena con un archivo de Blender. |
| **Generadores Procedurales** | Crea terrenos y ciudades completos. |
| **Ejes X, Y, Z** | Haz clic en un eje para ver la escena desde ese lado, o arrastra para girar la vista. |
| **Interruptor NOGRE / OGRE / NOGE** | Cada clic pasa al siguiente motor de render. NOGRE es la vista de trabajo. OGRE es el aspecto PS2, con luces, sombras y efectos. NOGE es el aspecto moderno. |
| **Panel de pestañas (derecha)** | PEGO, Audio, Personaje, Entorno, FEGO, BOGE, ZEGO, OGRE, NPCs y Cinemáticas. No caben todas a la vez: pon el ratón encima y usa `Alt + rueda` para recorrerlas. |
| **Línea de tiempo (abajo)** | Reproduce las animaciones de la escena. Los rombos son fotogramas clave. |

La mayoría de los controles muestran una explicación si dejas el ratón encima.

**Letras del Outliner:** `[O]` objeto, `[M]` malla, `[P]` personaje, `[C]` compañero o curva, `[L]` luz, `[S]` sonido, `[T]` zona, `[N]` zona de nado, `[F]` fluido, `[A]` agua, `[G]` rayos de luz, `[E]` vacío. Una `[B]` detrás del nombre indica que el objeto se puede romper.

## 4. Todos los atajos

Mientras escribes en un campo de texto los atajos no actúan, salvo `Ctrl + S`.

### Mover la vista

| Atajo | Acción |
|---|---|
| Botón central + arrastrar | Girar alrededor de la escena |
| `Shift` + botón central + arrastrar | Desplazar la vista |
| Rueda | Acercar y alejar |
| `1` del teclado numérico | Vista frontal (`Ctrl`: posterior) |
| `3` del teclado numérico | Vista derecha (`Ctrl`: izquierda) |
| `7` del teclado numérico | Vista superior (`Ctrl`: inferior) |
| `5` del teclado numérico | Cambiar entre perspectiva y vista plana |

### Objetos

| Atajo | Acción |
|---|---|
| Clic izquierdo | Seleccionar. Repite en el mismo punto para elegir lo que hay detrás |
| `Shift` + clic izquierdo | Añadir a la selección, o quitar el objeto activo (también en el Outliner) |
| Arrastrar desde un punto vacío | Seleccionar con un recuadro (`Shift`: añadir, `Ctrl`: quitar) |
| `A` / `Alt + A` | Seleccionar todo / nada |
| `G` | Mover todo lo seleccionado |
| `R` | Rotar todo lo seleccionado, alrededor de su centro |
| `S` | Escalar todo lo seleccionado (las luces, sonidos y personajes no cambian de tamaño) |
| `X`, `Y` o `Z` mientras mueves, rotas o escalas | Usar solo ese eje |
| Clic izquierdo o `Enter` | Aceptar el cambio |
| Clic derecho o `Esc` | Cancelar el cambio |
| `Supr` | Eliminar la zona, agua, fluido, sonido, rayo de luz o compañero seleccionado |
| `Shift + S` | Llevar la última zona (trigger) usada al centro del objeto seleccionado |
| `I` con una luz seleccionada | Guardar un fotograma clave de la luz |
| `H` | Ver solo las líneas de los modelos, o volver a la vista normal |
| `Ctrl + Z` | Deshacer (hasta 30 pasos) |

Se mueve todo: lo creado en OGE y **los modelos que vienen de Blender**. Lo que mueves en OGE se guarda en el proyecto y se mantiene cuando Blender vuelve a sincronizar: si después mueves el mismo modelo en Blender, los dos cambios se suman. Los objetos animados siguen su animación desde el nuevo sitio, y los hijos siguen a su padre. Para borrar un modelo de Blender, bórralo en Blender.

### General

| Atajo | Acción |
|---|---|
| `Shift + A` o clic derecho | Abrir el menú |
| `Ctrl + S` | Guardar el proyecto |
| `Espacio` | Reproducir o pausar la línea de tiempo |
| `P` | Modo Prueba: jugar dentro del editor |
| `Esc` en Modo Prueba | Volver al editor, con todo como estaba antes de jugar |
| `C` | Crear o continuar una cinemática |
| `Alt + rueda` sobre el panel derecho | Cambiar de pestaña |

### Texturas y materiales

| Atajo | Acción |
|---|---|
| `Tab` | Entrar o salir del ajuste de textura (UV) del objeto seleccionado |
| `G`, `R`, `S` en ese modo | Mover, rotar y escalar la textura |
| `U` en ese modo | Proyección cúbica: recoloca la textura como en Blender |
| `Q` | Entrar o salir del asignador de materiales por caras |
| Clic o arrastrar un recuadro en ese modo | Elegir caras (`Shift` añade, `Ctrl` quita) |
| `A` en ese modo | Elegir todas las caras, o ninguna |
| `1` a `9` en ese modo | Poner ese material en las caras elegidas |

### Editor de materiales (con el ratón encima)

| Atajo | Acción |
|---|---|
| `Shift + A` | Añadir un nodo |
| `G` | Mover el nodo seleccionado |
| `Supr` | Eliminar el nodo seleccionado |
| `Ctrl + T` con un nodo Base o Emisivo | Cargar texturas o videos |
| Rueda | Zoom |
| Botón central + arrastrar | Desplazarse |

### Pintar pasto

| Atajo | Acción |
|---|---|
| Clic izquierdo | Pintar |
| Clic derecho o `Shift` + clic | Borrar |
| `Enter` o `Esc` | Terminar |

### Cinemáticas

| Atajo | Acción |
|---|---|
| `I` | Guardar un fotograma clave |
| `Ctrl + B` | Cámara estática: queda quieta hasta el siguiente fotograma clave de cámara |
| `Shift + S` | Poner la cámara donde está la cámara del juego |
| `G`, `R` | Mover y girar |
| Clic en un hueso (modo Manual) | Seleccionarlo para girarlo con `R` |
| Flechas izquierda y derecha | Ir al fotograma anterior o siguiente |
| Mantener `Shift` + flecha derecha (modo Semi-Automático) | Elegir cuánto dura la acción |
| `Espacio` | Reproducir o pausar |
| `Supr` | Eliminar el fotograma clave seleccionado |
| `Ctrl + Z` | Deshacer |
| `C` | Terminar |

### Durante el juego, con personaje

| Atajo | Acción |
|---|---|
| `W A S D` | Caminar |
| `R` + moverse | Correr |
| `Espacio` | Saltar |
| `Ctrl` | Agacharse |
| `F` | Interactuar |
| Ratón | Mover la cámara |
| Rueda | Acercar y alejar la cámara |
| `Esc` | Salir |

Los ataques dependen de las animaciones que importes. Las teclas habituales son clic izquierdo, clic derecho y `Shift` + clic izquierdo, y las puedes cambiar en la pestaña **Personaje**.

### Durante el juego, sin personaje

| Atajo | Acción |
|---|---|
| `W A S D` o flechas | Mover la cámara |
| `E`, `Q` | Subir y bajar |
| `Shift` | Ir más rápido |
| Botón central o derecho + arrastrar | Mirar alrededor |
| `Espacio` | Reproducir o pausar las animaciones |

## 5. Llevar tus modelos de Blender a OGE

OGE no modela objetos: los haces en Blender y OGE los convierte en juego.

1. Guarda tu escena en Blender como `.blend`.
2. En OGE, haz clic en un punto vacío, pulsa `Shift + A` y elige **Importar escena 3D**. **La escena nueva sustituye a la que tengas abierta**, así que guarda antes.
3. La escena llega con sus modelos, modificadores, animaciones y relaciones entre objetos.

Para seguir editando en Blender, pulsa **Vincular .blend** en el Outliner y elige el archivo. Cada vez que guardes en Blender, OGE actualiza la escena. El botón **Sync** lo hace al momento. También puedes colocar los modelos en OGE con `G`, `R` y `S`: esa colocación no se pierde al sincronizar.

## 6. El menú del espacio 3D

Se abre con `Shift + A` o clic derecho, y cambia según lo que tengas seleccionado.

**Sin nada seleccionado:**

| Opción | Para qué sirve |
|---|---|
| Abrir Proyecto | Abre un proyecto `.oge` |
| Importar escena 3D | Trae una escena de Blender |
| Vincular archivo .blend | Mantiene la escena al día con Blender |
| Añadir Luz | Crea una luz de tipo Punto, Sol, Foco o Área |
| Añadir Trigger (Zona) | Crea una zona que reacciona cuando algo entra |
| Añadir Trigger de Interacción (F) | Crea una zona que se activa con la tecla `F` |
| Añadir Volumen de Agua | Crea agua en la que los objetos flotan |
| Editar Material | Abre el editor de materiales (en OGRE y en NOGE) |
| Exportar Juego | Crea el `.exe` de tu juego |

**Con un objeto seleccionado:** Crear Pasto, Asignar Trigger de Pared, Interactúa con Fluidos y Editar Material. Cada opción aparece o se activa cuando el objeto la admite.

## 7. PEGO: físicas

Arriba se ajusta el mundo: la **gravedad** (con botones para Tierra, Luna y Cero) y la **precisión**. Sube la precisión si los objetos rápidos atraviesan paredes.

Selecciona un objeto y elige su **Física**:

| Tipo | Úsalo para |
|---|---|
| Sin Físicas | Adornos que no chocan con nada |
| Rígido Estático | Suelos, muros y escenarios |
| Rígido Dinámico | Cajas, pelotas y todo lo que se empuja o cae |
| Rígido Cinemático | Plataformas que se mueven solas |
| Cuerpo Blando | Gelatinas e inflables |
| Articulado / Motor | Puertas, molinos, pistones y péndulos |
| Volumen de Agua | Zonas donde las cosas flotan |

Con **Preset** rellenas todos los valores de golpe (madera, metal, goma, hielo...). **Colisión** decide la forma con la que choca el objeto: deja **Automático** si tienes dudas.

## 8. Zonas (triggers)

Una zona es una caja invisible que hace algo cuando entra el personaje o un objeto. Créala con el menú, colócala con `G`, `R` y `S`, y elige su **Acción** en la pestaña PEGO:

| Acción | Qué hace |
|---|---|
| Solo Detectar | Cuenta lo que hay dentro |
| Impulsar Arriba | Lanza por el aire lo que entra |
| Zona Gravedad Cero | Lo que entra flota |
| Teletransportar al Inicio | Devuelve al punto de partida |
| Activar Sonido | Reproduce un sonido, al entrar o con `F` |
| Box de Nado | El personaje nada |
| Trigger Pared (Manos) | El personaje apoya las manos en la pared |
| Trigger de Interacción (F) | Con `F` reproduce la animación o el video de un objeto: puertas, palancas, televisores |
| Iniciador de Animación | Al entrar, reproduce una animación: ascensores, puertas automáticas |
| Reproducir Cinemática | Al entrar, empieza una cinemática |

**Fijar a Objeto** deja la zona pegada a un objeto, para que lo siga si se mueve.

## 9. Audio

- **Sonido General** se oye igual en todas partes: música y ambiente.
- **Sonido Localizado** sale de un punto. Se oye más bajo al alejarte y más apagado detrás de una pared.

Crea el sonido, pulsa **Cargar Audio** (`.wav`, `.mp3`, `.ogg` o `.flac`) y muévelo con `G`.

Para que suene al entrar en una zona, marca **Dependiente de Box Trigger** y elige la zona en la lista. También puedes pulsar **Cuentagotas** y hacer clic en ella.

## 10. Personaje

Necesitas Blender, un personaje con huesos de Mixamo (`.fbx`) y una carpeta con sus animaciones (`.fbx`).

1. **Importar Personaje (.fbx)**.
2. **Importar Animaciones (.fbx)** y elige la carpeta.
3. **Aplicar Físicas de Personaje**.
4. **Crear Cámara 3ra Persona**.
5. Pulsa `P` y juega.

OGE reconoce cada animación por el nombre del archivo, en inglés, como los pone Mixamo:

| El nombre contiene | Se usa para |
|---|---|
| idle | Estar quieto |
| walk | Caminar (con *back*, hacia atrás; con *crouch*, agachado) |
| run, sprint, jog | Correr |
| crouch | Agacharse |
| jump | Saltar |
| swim, treading | Nadar |
| sword, slash | Ataque con clic izquierdo |
| melee, punch, attack | Ataque con clic derecho |
| shoot, arrow, aim | Apuntar y disparar con `Shift` + clic izquierdo |
| block | Bloquear con `F` |

En la lista **Animaciones** puedes cambiar la tecla de cada una. Debajo se ajustan las velocidades, el salto, la cámara y dos ayudas: **Foot IK** adapta los pies al suelo, y **Hand IK** apoya las manos en las paredes.

**Crear Box de Nado** y **Crear Trigger Pared** añaden esas zonas directamente.

## 11. NPCs: compañero

Un compañero que te sigue, salta obstáculos bajos, nada y hace sus propias animaciones. Se prepara igual que el personaje:

1. **Importar Compañero (.fbx)**.
2. **Importar Animaciones Compañero (.fbx)**.
3. **Aplicar Físicas de Compañero**.

Pasa el 60 % del tiempo siguiéndote y el 40 % haciendo las animaciones extra que le pongas. Puedes ajustar a qué distancia te sigue y sus velocidades.

## 12. Entorno: lluvia y pasto

**Lluvia:** actívala y ajusta intensidad, viento, niebla y salpicaduras. Bajo techo no llueve ni se moja el suelo.

**Pasto:**

1. Selecciona una malla y usa clic derecho, **Crear Pasto**.
2. En la pestaña Entorno, pulsa **Pintar Zonas de Pasto** y pinta donde lo quieras.
3. Pulsa `Enter` para terminar.

El pasto se aparta al paso del personaje, los NPC y los objetos.

## 13. FEGO: fluidos

Agua, lava, lodo o ácido que fluyen de verdad.

1. **Agregar Contenedor FEGO**: la caja donde vive el fluido.
2. **Agregar Emisor**: de dónde sale. **Drenaje** es por donde se va.
3. Elige un **Preset PS2**.

Para que un objeto afecte al fluido y flote en él, selecciónalo y usa clic derecho, **Interactúa con Fluidos**.

**Hornear Fluido** guarda el movimiento actual para que se repita sin fin gastando mucho menos: ideal para cascadas y ríos.

## 14. BOGE: destrucción

Selecciona un objeto y pulsa **Convertir en Destructible**. Se rompe en trozos al golpearlo con fuerza o con las acciones del personaje que añadas en **Acciones que Destruyen**.

- **Complejidad** y **Fragmentos:** cuántos trozos.
- **Resistencia:** cuánto aguanta.
- **Anclar Base:** la parte de abajo queda sujeta al suelo.
- **Precalcular y Desvanecer Trozos:** los trozos desaparecen al quedar quietos, y el juego va más ligero.

## 15. ZEGO: telas

Cortinas, banderas, manteles y ropa.

1. Selecciona una malla traída de Blender y pulsa **Convertir en Tela ZEGO**. También puedes pulsar **Crear Tela Nueva**: aparece en el centro de la vista y no se puede mover después, así que apunta antes la cámara.
2. Elige el **Material** (seda, mezclilla, cuero...) y la **Sujeción**: por dónde está colgada.
3. Pulsa `P`. La tela cae, se mueve con el viento y se aparta cuando pasas.

**Hornear con ZOZO** calcula un movimiento de mucha más calidad. Es opcional y necesita un programa aparte:

1. Descarga la versión de Windows de [ppf-contact-solver](https://github.com/st-tech/ppf-contact-solver/releases). Ocupa cerca de 1 GB.
2. Descomprímela junto a `OGE.exe`, en una carpeta llamada `zego_solver`. Dentro deben verse directamente las carpetas `python` y `frontend`.
3. En la pestaña ZEGO debe aparecer **Motor ZOZO: listo**.

Funciona mucho más rápido con una tarjeta gráfica NVIDIA.

## 16. Motores de render: NOGRE, OGRE y NOGE

Como en Blender (Workbench, EEVEE y Cycles), OGE tiene tres motores de render. El interruptor de arriba a la derecha pasa de uno al siguiente con cada clic: **NOGRE → OGRE → NOGE → NOGRE**.

| Motor | Para qué |
|---|---|
| **NOGRE** | La vista de trabajo, sencilla y rápida. Es la que se abre al empezar. |
| **OGRE** | El aspecto de PlayStation 2. |
| **NOGE** | El aspecto moderno, inspirado en el remake de *Zelda: Ocarina of Time* para Switch 2. |

La pestaña del panel derecho que está en el sitio de OGRE cambia sola: muestra los parámetros de OGRE en NOGRE y OGRE, y los de NOGE cuando NOGE está activo. El motor elegido se guarda con el proyecto y con el juego exportado.

### OGRE

![Una escena con luces y sombras en vista OGRE](imagenes/ogre.png)

OGRE da el aspecto final, inspirado en los juegos de PlayStation 2. Elige un perfil (Shadow of the Colossus, God of War II, Gran Turismo 4, Metal Gear Solid 3...) y retoca lo que quieras:

| Sección | Qué ajusta |
|---|---|
| Graphics Synthesizer & CRT | Resolución y efecto de televisor antiguo |
| Bloom & Motion Blur | Brillos y desenfoque |
| Texturas | Nitidez y grano |
| Iluminación, Niebla & Baking | Contraste, niebla, luz ambiente, luz horneada y sombras |
| GodRays | Rayos de luz visibles que entran por ventanas |

**Luces:** créalas con el menú. Al seleccionar una aparece su panel, con tipo, color, intensidad, alcance y sombras. La primera luz Sol o Foco con **Proyectar sombras** genera las sombras en tiempo real.

**Hornear Toda la Escena** calcula luces y sombras por adelantado. Se ve mejor y el juego va más rápido.

### NOGE

NOGE usa los mismos materiales, luces y objetos que OGRE, sin los límites de la PS2 y con luz moderna: cada píxel se ilumina según su material (rugosidad, metal), las sombras tienen bordes suaves, los rincones se oscurecen solos (oclusión ambiental), lo lejano se funde con el aire y hay una niebla baja que se aparta cuando un personaje o un objeto la cruza. Los personajes y NPCs reciben una luz suave que los envuelve, como figuras pintadas.

Para ir siempre fluido, NOGE mide lo que tarda cada imagen. Si tarda demasiado, dibuja el 3D algo más pequeño y lo amplía con nitidez a tu pantalla. La pestaña NOGE muestra el tamaño en uso y el tiempo de la tarjeta gráfica.

Elige un aspecto (**Bosque**, **Mazmorra**, **Atardecer**, **Noche**) y retoca:

| Sección | Qué ajusta |
|---|---|
| Imagen y rendimiento | Resolución automática, resolución mínima y máxima, nitidez y suavizado de bordes |
| Luz y sombras | Exposición, sol, luz del cielo, brillos, oclusión ambiental, sombras y el sombreado de muñeco de los personajes |
| Atmósfera | Aire en la lejanía, niebla baja (cantidad, altura, cuánto reacciona y color) |
| Color | Bloom, saturación, contraste, calidez y viñeta |

**Qué cambia al pasar de OGRE a NOGE** (como los nodos que se adaptan entre EEVEE y Cycles):

| Elemento | En NOGE |
|---|---|
| Materiales Base y Metal | Luz física por píxel, con la rugosidad y el metal del nodo |
| Vidrio, Agua, Emisivo, Volumen, Pelaje | Igual que en OGRE |
| Luz horneada | Se usa la horneada, igual que en OGRE |
| Luces | Las mismas; la fuerza del sol se ajusta en la pestaña NOGE |
| Sombras | La misma luz principal, con bordes suaves y la calidad de la pestaña NOGE |
| Niebla de OGRE | Se sustituye por el aire y la niebla baja de NOGE (en el terreno se mantiene la suya) |
| Bloom, motion blur, efecto CRT, dither, colores de 16 bits, vértices temblorosos | No se usan |
| Terreno, ciudad, pasto, lluvia, fluidos, telas, Extras Animados, GodRays | Funcionan igual, con la luz y el color de NOGE |

Los generadores de terreno y ciudad no cambian lo que generan: NOGE solo cambia cómo se ven.

## 17. Materiales

En vista OGRE o NOGE, selecciona un objeto y usa clic derecho, **Editar Material**. La pantalla se divide: a la izquierda, los nodos del material; a la derecha, tu escena.

| Nodo | Para |
|---|---|
| Base | Casi todo: color, textura, rugosidad y relieve |
| Metal, Vidrio, Agua, Pelaje, Volumen | Esos materiales |
| Emisivo | Cosas que brillan: letreros, pantallas, lava |
| Video | Un video como textura, en un nodo Base o Emisivo |
| Horneador de Luces | Guarda la luz en el propio objeto |

Para conectar dos nodos, arrastra del punto de salida de uno al de entrada del otro. Un objeto puede tener hasta 9 materiales: añade huecos con **+** y repártelos por caras con la tecla `Q`.

El interruptor **Objeto / Entorno** cambia al cielo: **Cargar EXR / HDR / Img** pone una imagen como cielo e ilumina la escena con ella.

## 18. Generador de terreno

![Terreno generado por OGE](imagenes/terreno.jpg)

En **Generadores Procedurales**, pestaña **Terreno**, pulsa **Generar Terreno**. Crea un mundo con colinas, ríos, caminos y vegetación que sigue creciendo mientras caminas.

- **Semilla:** el número que identifica el mundo. La misma semilla siempre da el mismo mundo. **Otro mundo** prueba una nueva.
- **Relieve:** colinas, montañas, acantilados y la zona llana de inicio, donde están tus objetos.
- **Biomas:** pradera, bosque, pantano, sabana, desierto, taiga, tundra y tierras altas.
- **Agua:** ríos, cascadas, lagos, estanques y mar. Las zonas de nado se crean solas. **Ancho mínimo** decide qué agua es lo bastante ancha para nadar.
- **Caminos:** conectados entre sí, con carteles y ruinas.
- **Vegetación y rocas:** cantidad de cada cosa.
- **Estación y clima:** fijos, o que cambien solos durante el juego.
- **Rendimiento:** hasta dónde se ve. Bájalo si el juego va lento.

Si cambias algo que exige rehacer el mundo, aparece **Hay cambios sin generar**: pulsa el botón otra vez. Puedes tener terreno y ciudad a la vez.

## 19. Generador de ciudad

![Ciudad generada por OGE](imagenes/ciudad.jpg)

En la pestaña **Ciudad**, pulsa **Generar Ciudad**. Los autos que circulan y los peatones aparecen al jugar (`P`).

- **Tipo:** suburbio tranquilo, pueblo, ciudad mediana, gran ciudad moderna, ciudad de neón, puerto industrial o a medida.
- **Tamaño** y **Ciudad sin fin**.
- **Barrios:** cuánto hay de cada uno.
- **Calles y edificios:** manzanas, avenidas, curvas, cuestas, calles peatonales, altura, parques y mobiliario.
- **Tráfico y peatones:** cantidad, velocidad y semáforos.
- **Día y noche:** la hora, y si el tiempo pasa durante el juego.
- **Estación y clima**, y **Rendimiento**, como en el terreno.

## 20. Extras Animados: armas, magia y pisadas

En la pestaña **Extras Animados**, cada animación de tu personaje puede tener su propia arma, estela, símbolos, pisadas decoradas y más. Sirve con cualquier personaje que tenga animaciones (también con los NPC), y no hace falta modelar ni animar nada.

1. Selecciona tu personaje.
2. Elige un estilo: Magia Fantasía, Ciencia Ficción, Combate Medieval, Espías... Hay 14.
3. Elige una animación de la lista. Las que ya tienen extras salen en verde.
4. Elige una de las seis variantes. El personaje la muestra en la escena al momento.
5. Cambia lo que quieras en los parámetros de abajo.

**Poner en todas** da la variante a todas las animaciones de una vez, y cada una recibe lo que le corresponde: arma al atacar, escudo al defenderse, huellas al caminar, una onda al saltar. **Otra versión** inventa una combinación nueva de la misma variante y reemplaza tus cambios en esa animación (`Ctrl + Z` los recupera).

- **Color y tamaño:** los colores, el brillo y la luz que da a lo que tiene cerca.
- **Arma:** 23 armas, su material y cómo aparecen. Si no queda bien en la mano de tu personaje, usa **Inclinar** y **Girar**.
- **Estela:** el rastro del movimiento.
- **Símbolos en el aire**, **Pisadas**, **Círculo del suelo**, **Aura** y **Adorno del cuerpo** (alas, corona, cuernos...).
- **Golpe:** el momento exacto del golpe, lo que lanza y el **Empuje**, que mueve los objetos PEGO de tipo dinámico. Con 0 % es solo decoración.
- **Duración:** cuándo aparece y cuánto se queda.

Los extras se ven también en las cinemáticas y en el juego exportado.

### Tus propias armas y adornos en Blender

Al final de la pestaña está **Base de Blender**. Al guardar el proyecto aparece junto a él `MiProyecto - Base Extras.blend`, con **solo las armas y adornos que diste a alguna animación**: una colección para cada uno (Espada, Escudo, Alas...).

1. Pulsa **Abrir en Blender**.
2. Cambia el modelo de una colección, o bórralo y pon el tuyo. Si dejas varios, cada versión (semilla) de la animación usa uno.
3. Guarda en Blender. Tu modelo aparece en todas las animaciones que usan esa arma o ese adorno.

Las armas se sostienen por el origen del objeto, con la hoja hacia arriba (+Z). Con los materiales `OGE ...` el modelo sigue los colores del panel; con tus materiales usa sus colores, y un material con emisión brilla. La nota del archivo lo explica todo.

- Si das un arma nueva después, el panel la avisa: **Añadir los nuevos al archivo** la suma sin tocar lo tuyo. Cierra antes el archivo en Blender. La versión anterior queda como `.blend1`.
- **Usar la de otro proyecto** copia la base de otro proyecto a este, para reutilizar tus armas. La base actual se conserva en la carpeta.
- **Modelos generados** vuelve a las armas de OGE sin borrar tu archivo (`Ctrl + Z` lo deshace).

Tus modelos se guardan dentro del proyecto, así que el juego exportado no necesita Blender. Demo: `demo_scenes/extras_2_base_blender.oge` (solo en tu equipo, porque usa a ChICO).

## 21. Bases de Blender: tus propios modelos en los generadores

Puedes cambiar cada árbol, roca, edificio, auto o textura de los generadores por los tuyos.

1. Genera un terreno o una ciudad y guarda el proyecto con `Ctrl + S`.
2. Junto al proyecto aparece un archivo de Blender: `MiProyecto - Base Terreno.blend` o `MiProyecto - Base Ciudad.blend`. Tarda un poco en crearse.
3. En el panel del generador, abre **Base de Blender** y pulsa **Abrir en Blender**.
4. Cada colección es una cosa del generador. Edita sus modelos, añade los tuyos o reemplázalos.
5. Guarda en Blender. OGE se actualiza solo.

OGE se encarga del resto: versiones sencillas para ver de lejos, choques, viento, ruedas que giran y animación al caminar. Si una colección queda vacía, usa el modelo original.

**Dentro del archivo de Blender hay una nota con las instrucciones completas**, incluidos los nombres de material que OGE reconoce (por ejemplo, `vidrio`, `hoja` o `rueda`).

**Estilo original** vuelve al aspecto de OGE sin borrar tu archivo. Tus modelos se guardan dentro del proyecto, así que los juegos exportados no necesitan Blender.

## 22. Cinemáticas

Pulsa `C` y elige un modo.

### Manual

Mueves la cámara y el personaje tú mismo. Encuadra y pulsa `I`, avanza en la línea de tiempo, mueve la cámara y pulsa `I` otra vez. Para animar el cuerpo, haz clic en un hueso, gíralo con `R` y pulsa `I`.

### Semi-Automático

Colocas al personaje en cada acción y OGE resuelve cómo llega de una a otra, con escaleras, saltos y nado incluidos.

1. Junto a `OGE.exe`, crea la carpeta `cinematics` y dentro otra llamada `1`.
2. Pon ahí tus animaciones de Mixamo. Las acciones llevan su número delante: `1_Sentarse.fbx`, `2_Saludar.fbx`. Las de desplazamiento van sin número: `Walking.fbx`, `Running.fbx`.
3. En OGE, pulsa `C` y elige **Carpeta 1**.
4. Coloca cada acción con `G` y `R`.
5. Pulsa `Espacio` para verla.

### Sonidos, animaciones y final

Marca una animación o un sonido y arrastra su barra en la línea de tiempo para elegir cuándo empieza. **Única Reproducción** suena solo en la cinemática; **In Game** sigue sonando después.

Pulsa `C` para terminar y guardar la cinemática, y después `Ctrl + S` para guardar el proyecto.

En la pestaña **Cinemáticas** puedes:

- Marcar la que inicia el juego.
- Crear una zona que la reproduzca, con **Crear Box de Cinemática**.
- Editarla o eliminarla.

## 23. Addons

Para instalar un addon, arrastra su archivo `.zip` sobre la ventana de OGE. Queda activo para siempre.

OGE incluye uno, `addons/polyhaven_library.zip`: miles de texturas y cielos gratuitos de [Poly Haven](https://polyhaven.com). Tras instalarlo, abre el editor de materiales y arrastra una miniatura al lienzo. Necesita internet la primera vez que usas cada textura.

## 24. Guardar y exportar tu juego

**Guardar:** `Ctrl + S`. El archivo `.oge` contiene la escena, los materiales, las texturas y los sonidos. Para abrirlo, usa **Abrir Proyecto** o arrastra el archivo sobre `OGE.exe`.

**Exportar:** haz clic en un punto vacío, pulsa `Shift + A` y elige **Exportar Juego**. El resultado es un único `.exe`. Quien lo reciba no necesita OGE ni Blender.

Al ser un programa nuevo y sin firma digital, Windows puede mostrar un aviso la primera vez. Se abre con **Más información** y **Ejecutar de todas formas**.

## 25. Si algo no funciona

| Problema | Solución |
|---|---|
| «No se encontró Blender» | Instala Blender con el instalador de [blender.org](https://www.blender.org/download/) en la carpeta que propone. La versión de Steam no se detecta sola. |
| No puedo mover o borrar un modelo | Los modelos de Blender se cambian en Blender. Pulsa **Vincular .blend** en el Outliner para que OGE se actualice al guardar. |
| No puedo borrar una luz | `Supr` no borra luces. Deshaz con `Ctrl + Z` si la acabas de crear, o baja su intensidad al mínimo. |
| El menú no muestra «Abrir Proyecto» o «Exportar Juego» | Tienes un objeto seleccionado. Haz clic en un punto vacío y abre el menú otra vez. |
| No aparece «Editar Material» | Cambia el interruptor de arriba a **OGRE** o **NOGE**. |
| Los atajos no responden | Estás escribiendo en un campo: pulsa `Enter` o haz clic en la escena. Con una cinemática abierta o pintando pasto también cambian las teclas. |
| El juego va lento | Baja **Vista**, **Vista árboles** y **Vista pasto** en los generadores, y la resolución de las sombras en OGRE. |
| Un objeto atraviesa el suelo | Ponle al suelo física **Rígido Estático** y sube la **Precisión** en PEGO. |
| El personaje no se mueve al jugar | Pulsa **Aplicar Físicas de Personaje**. |
| El objeto importado sale muy grande o muy pequeño | En Blender, 1 unidad debe ser 1 metro. Aplica la escala con `Ctrl + A` antes de guardar. |
