# OGE: cómo funciona por dentro

Qué ocurre detrás de cada función del [manual de uso](1_Manual_de_uso.md). Cada apartado empieza con una explicación sencilla y termina con los archivos donde está el código, por si quieres modificarlo.

**En este documento**

1. [La idea general](#1-la-idea-general)
2. [Las piezas](#2-las-piezas)
3. [Qué pasa en cada fotograma](#3-qué-pasa-en-cada-fotograma)
4. [La escena y el archivo .oge](#4-la-escena-y-el-archivo-oge)
5. [La conexión con Blender](#5-la-conexión-con-blender)
6. [Cómo se dibuja la imagen](#6-cómo-se-dibuja-la-imagen)
7. [PEGO, BOGE, FEGO y ZEGO](#7-pego-boge-fego-y-zego)
8. [Personaje y compañero](#8-personaje-y-compañero)
9. [Cinemáticas](#9-cinemáticas)
10. [Sonido](#10-sonido)
11. [Generadores de terreno y ciudad](#11-generadores-de-terreno-y-ciudad)
12. [Bases de Blender](#12-bases-de-blender)
13. [Addons](#13-addons)
14. [Cómo se exporta un juego](#14-cómo-se-exporta-un-juego)
15. [Compilar OGE](#15-compilar-oge)
16. [Pruebas automáticas](#16-pruebas-automáticas)
17. [Publicar una versión nueva](#17-publicar-una-versión-nueva)

---

## 1. La idea general

OGE son dos programas que comparten el mismo motor:

- **`OGE.exe`**, el editor.
- **`OGE_GameRuntime.exe`**, un reproductor sin editor. Cuando exportas, OGE le mete dentro tu juego y el resultado es tu `.exe`.

Como el motor es el mismo, el Modo Prueba (`P`) y el juego exportado se comportan igual.

```text
Blender  --(modelos y animaciones)-->  OGE.exe  --(Exportar Juego)-->  Tu juego .exe
                                         |
                                      Ctrl + S
                                         |
                                   Proyecto .oge
```

OGE está escrito en C++20 y dibuja con OpenGL 3.3.

## 2. Las piezas

El código propio está en `src/`:

| Carpeta | Se ocupa de |
|---|---|
| `core` | Rutas de archivos, ventanas para abrir y guardar, arranque de OpenGL |
| `scene` | La escena, la cámara y el formato `.oge` |
| `editor` | Teclado, ratón, menús y deshacer |
| `ui` | Los paneles que ves en pantalla |
| `render` | El dibujo de la imagen |
| `material` | Materiales, texturas, videos y luz horneada |
| `physics` | Físicas, destrucción, fluidos y telas |
| `character` | Importación y animación de personajes |
| `cinematics` | Cinemáticas |
| `animation` | Línea de tiempo y fotogramas clave |
| `audio` | Sonido |
| `environment` | Lluvia y pasto |
| `extras` | Extras Animados: armas, magia y pisadas |
| `procgen` | Generadores de terreno y ciudad |
| `import`, `export` | Entrada desde Blender y salida a `.exe` |
| `addons` | Addons y librería de Poly Haven |
| `runtime` | El juego en marcha, dentro y fuera del editor |
| `tests` | Pruebas automáticas |

En `third_party/` están las bibliotecas externas:

| Biblioteca | Para qué |
|---|---|
| Jolt Physics | Físicas y colisiones |
| NVIDIA Blast | Romper objetos en trozos |
| GLFW | Ventana, teclado y ratón |
| Dear ImGui | Los paneles del editor |
| GLM | Matemáticas 3D |
| miniaudio | Sonido |
| stb, TinyEXR | Leer imágenes |

## 3. Qué pasa en cada fotograma

En cada imagen del juego, OGE sigue este orden:

1. Lee el teclado y el ratón.
2. Mueve al personaje o a la cámara, o avanza la cinemática.
3. Avanza la línea de tiempo y coloca los objetos animados.
4. Calcula las físicas (PEGO).
5. Rompe lo que haya recibido un golpe fuerte (BOGE).
6. Mueve los fluidos (FEGO) y hace flotar los objetos.
7. Mueve las telas (ZEGO), cuando los cuerpos ya están en su sitio.
8. Actualiza los sonidos.
9. Dibuja la imagen.

Si un fotograma tarda demasiado, OGE cuenta como máximo 0,1 segundos. Así un tirón no hace que el personaje atraviese el suelo.

Al pulsar `P`, el editor guarda una copia de los objetos. Al pulsar `Esc`, la recupera: por eso nada de lo que pase jugando estropea tu escena.

*Código: `src/main.cpp`, `src/runtime/game_runner.cpp` (`StepPlaySimulation`), `src/editor/app_state.hpp`.*

## 4. La escena y el archivo .oge

Una escena es una lista de objetos. Cada uno tiene su posición, forma, material y los datos de los sistemas que use. Los objetos con padre se mueven con él.

El archivo `.oge` guarda todo junto: escena, materiales, texturas, sonidos, luz horneada y telas horneadas. Es un formato binario propio con tres partes:

- Una **cabecera** con el número de versión, que hoy es la 30.
- El **contenido**.
- Una **suma de comprobación** (CRC32), que detecta archivos dañados.

Las versiones nuevas de OGE abren los proyectos antiguos: al leer, se saltan los datos que aún no existían.

*Código: `src/scene/scene.hpp`, `src/scene/oge_format.cpp`, `src/runtime/game_pack.cpp`.*

## 5. La conexión con Blender

OGE no lee los archivos `.blend` ni `.fbx` por su cuenta. Abre Blender sin ventana, le pide que ejecute un pequeño programa en Python y recoge el resultado.

| Archivo en `scripts/` | Convierte |
|---|---|
| `oge_blend_bridge.py` | Escenas `.blend` |
| `oge_fbx_bridge.py` | Personajes y animaciones `.fbx` |
| `oge_base_bridge.py` | Bases de Blender de los generadores |

OGE busca Blender en las carpetas de instalación habituales y usa la versión más alta que encuentre.

Con un `.blend` vinculado, OGE vigila la fecha del archivo. Cuando cambia, lo vuelve a convertir en segundo plano.

Si mueves un modelo de Blender en OGE, OGE guarda ese movimiento aparte (desplazamiento, giro alrededor de su origen y escala) y lo vuelve a sumar después de cada sincronización. En los objetos simples queda dentro de su posición. En los animados o con padre se suma cada fotograma, al evaluar la escena (`ApplyOgeMove`).

*Código: `src/import/blend_importer.cpp`, `src/character/fbx_importer.cpp`, `src/editor/editor_transform.cpp` (mover y seleccionar).*

## 6. Cómo se dibuja la imagen

**NOGRE (vista de trabajo):** dibuja la escena directamente, con una iluminación sencilla.

**Vista OGRE:** imita el camino de la imagen en una PlayStation 2, en varios pasos:

1. Calcula las sombras desde el punto de vista de la luz principal.
2. Dibuja la escena a la resolución elegida, por ejemplo 640 × 448.
3. Extrae las zonas brillantes y las difumina (bloom).
4. Añade desenfoque y mezcla un poco de la imagen anterior (motion blur).
5. Amplía el resultado a tu pantalla y añade los efectos de televisor.

**NOGE (motor moderno):** dibuja la escena con los mismos materiales y luces que OGRE, pero sin los efectos PS2 (vértices temblorosos, dither, colores de 16 bits) y con luz calculada en cada píxel:

1. Calcula las sombras de la luz principal, con la calidad de la pestaña NOGE.
2. Dibuja la escena en una imagen propia, al tamaño que decida la resolución automática. Cada píxel recibe luz física (el modelo GGX de los motores actuales), luz del cielo, reflejos y sombras suaves de 12 muestras.
3. Calcula la oclusión ambiental a media resolución a partir de la profundidad, y la suaviza sin cruzar bordes.
4. Añade el cielo, el aire en la lejanía y la niebla baja. La niebla es un pequeño fluido de 64 × 64 celdas alrededor del personaje: lo que se mueve la empuja y la vacía, y vuelve poco a poco.
5. Bloom en cinco tamaños, color (contraste, saturación, calidez, viñeta) y suavizado de bordes.
6. Amplía la imagen a tu pantalla con un filtro nítido sin halos y la afila, como hace FSR 1.
7. Mide lo que tardó la tarjeta gráfica (sin esperarla) y ajusta el tamaño de la siguiente imagen para mantener 60 fps.

Mientras NOGE dibuja, el resto del motor (terreno, ciudad, extras, sombras) lee unos ajustes OGRE adaptados en vez de los de la escena, así todo se adapta sin cambiar su código. Los ajustes de NOGE se guardan en el archivo .oge (bloque v34).

*Código NOGE: `src/render/renderer_noge.cpp`, `src/render/noge_shaders.hpp`, la parte `uNoge` de `kOgreLitFragmentShader`.*

**Materiales:** cada material es un grafo de nodos. OGE lo resume en unos pocos valores (color, rugosidad, brillo...) que la tarjeta gráfica entiende.

**Luz horneada:** para cada vértice, OGE lanza rayos que comprueban qué luz le llega y guarda el resultado. Si hay animación, lo guarda para cada fotograma.

**Rayos de luz (GodRays):** se recorre el interior de la caja a pequeños pasos, sumando luz donde no hay sombra.

En portátiles con dos tarjetas gráficas, OGE pide usar la más potente.

*Código: `src/render/renderer_frame.cpp`, `src/render/renderer_shaders.hpp`, `src/material/`.*

## 7. PEGO, BOGE, FEGO y ZEGO

### PEGO: físicas

PEGO prepara los objetos para Jolt Physics y, en cada paso, trae de vuelta sus posiciones. Las zonas (triggers) son sensores: avisan de lo que entra y sale, sin chocar con nada.

*Código: `src/physics/physics_world.cpp`.*

### BOGE: destrucción

Antes de jugar, NVIDIA Blast divide el objeto en trozos con un patrón de Voronoi, parecido al de un cristal roto. Cuando un golpe supera la resistencia, los trozos afectados se separan y pasan a ser objetos físicos.

Con **Precalcular y Desvanecer Trozos**, OGE calcula toda la caída en el momento de la rotura y después solo la reproduce.

*Código: `src/physics/boge_world.cpp`.*

### FEGO: fluidos

El fluido es una cuadrícula vista desde arriba. Cada celda guarda cuánta agua tiene y hacia dónde va, y la pasa a sus vecinas más bajas. Es mucho más rápido que simular gotas. A cambio, el agua no puede formar cuevas ni chorros en el aire.

*Código: `src/physics/fego_fluid.cpp`.*

### ZEGO: telas

Hay dos cálculos distintos:

- **Horneado con ZOZO:** un programa externo simula la tela con mucha precisión, y OGE guarda el resultado.
- **En vivo:** mientras juegas, OGE calcula solo las telas que tienen a alguien cerca. Se apartan y luego vuelven a su movimiento horneado. Las demás no consumen nada.

*Código: `src/physics/zego_cloth.cpp`, `src/physics/zego_live.cpp`, `src/editor/zego_bake_runner.cpp`.*

### Cómo se combinan

| Combinación | Qué ocurre |
|---|---|
| Objetos y fluidos | Los objetos marcados flotan y levantan olas |
| Golpes y destrucción | Los objetos físicos rompen los destructibles |
| Personajes y telas | El cuerpo se aproxima con cápsulas que empujan la tela |
| Terreno y todo lo demás | El suelo generado es sólido para físicas, fluidos, telas y cinemáticas |

Un objeto convertido en tela deja de usar los otros sistemas, para que no se lo disputen.

## 8. Personaje y compañero

- **Movimiento:** el personaje es una cápsula invisible en Jolt. Puede saltar hasta un instante después de dejar una plataforma, y el salto cuenta aunque pulses un poco antes de tocar el suelo.
- **Animación:** OGE mezcla las animaciones al cambiar de una a otra y hace coincidir el paso al pasar de caminar a correr.
- **Pies y manos:** después de animar, coloca los pies sobre el desnivel real del suelo y las manos sobre la pared (cinemática inversa, IK).
- **Cámara:** va unida a un brazo invisible que se acorta si hay una pared en medio.
- **Compañero:** reparte su tiempo entre seguirte y sus animaciones extra. Si un escalón bajo lo frena, comprueba si puede subir y salta.

**Extras Animados** lee cada fotograma la postura de los huesos y crea por código las armas, estelas, símbolos y pisadas. Para saber qué necesita cada animación, mide el movimiento de manos y pies: así encuentra el momento del golpe y la mano que manda. El empuje usa PEGO y no toca lo que mueven BOGE ni ZEGO.

Su **Base de Blender** usa el mismo programa de Python que las bases de los generadores (`scripts/oge_base_bridge.py`), con una colección por tipo de arma o adorno (`weapon/1`, `ornament/1`...). Al leerla, cada triángulo recuerda su material: los `OGE ...` dicen qué parte del arma son (hoja, mango, detalles, brillo) y siguen los colores del panel; los del usuario dan su propio color y brillo. El modo `merge` del programa añade colecciones nuevas a un archivo que ya existe. El modelo propio reemplaza al generado en `MakeExtraShape`; la estela y los disparos se estiran a su largo.

*Código: `src/character/als_animator.cpp`, `src/runtime/game_runner.cpp`, `src/runtime/npc_navigation.cpp`, `src/extras/`, `src/editor/extras_blender_base.cpp`.*

## 9. Cinemáticas

En modo Manual, OGE une los fotogramas clave que guardas.

En modo Semi-Automático, construye un mapa de los lugares por donde se puede pasar: suelo, escaleras, bordes, huecos, techos bajos y agua. Busca el mejor camino entre tus acciones y elige la animación de cada tramo por el nombre de su archivo. La velocidad se toma de la propia animación, para que los pies no resbalen.

*Código: `src/cinematics/`, `src/editor/cinematic_editor.cpp`.*

## 10. Sonido

OGE mezcla todas las fuentes y, para cada sonido localizado, lanza rayos hasta la cámara. Cada obstáculo baja el volumen y quita los agudos, como una pared de verdad. Los cambios de volumen son graduales, para evitar chasquidos.

*Código: `src/audio/audio_engine.cpp`.*

## 11. Generadores de terreno y ciudad

**La semilla lo decide todo.** Cada punto del mundo se calcula a partir de la semilla y su posición, sin depender de los demás. Por eso el mundo puede crecer sin fin y ser siempre el mismo, vengas por donde vengas.

**Solo existe lo que está cerca.** El mundo se divide en piezas. Varios hilos del procesador construyen las que hacen falta, con menos detalle a lo lejos, mientras el juego sigue. El suelo bajo cada personaje está siempre listo.

**La ciudad** parte de una red de calles ligeramente torcida. Cada manzana recibe un barrio, y el barrio decide sus edificios.

**El tráfico** existe solo alrededor del jugador. Los autos mantienen la distancia con un modelo usado en estudios de tráfico real (Intelligent Driver Model). Solo entran en un cruce si hay sitio al otro lado, y así no lo bloquean.

*Código: `src/procgen/`, `src/render/renderer_terrain.cpp`, `src/render/renderer_city.cpp`, `src/physics/terrain_physics.cpp`.*

## 12. Bases de Blender

1. Al guardar, OGE crea un `.blend` con los modelos originales, uno por colección.
2. Cuando ese archivo cambia, lo lee y se queda **solo con lo que has modificado o añadido**.
3. A cada modelo nuevo le crea versiones sencillas para lejos, choques y animación.
4. Guarda el resultado dentro del `.oge`.

OGE nunca sobrescribe un `.blend` tuyo. **Estilo original** conserva el anterior con otro nombre.

*Código: `src/procgen/asset_base.cpp`, `src/procgen/asset_kit.cpp`, `src/editor/blender_bases.cpp`.*

## 13. Addons

Un addon es un `.zip` con un archivo `oge_addon.json`. Contiene datos, no programas: solo activa funciones que OGE ya sabe hacer. Por ahora hay un tipo, la librería de Poly Haven.

Se instala en `addons/`, y sus descargas quedan en la carpeta `cache` del propio addon.

*Código: `src/addons/`. Ejemplo: `scripts/addons/polyhaven_library/`.*

## 14. Cómo se exporta un juego

1. OGE empaqueta la escena, los materiales, las texturas y los sonidos.
2. Copia `OGE_GameRuntime.exe` con el nombre de tu juego.
3. Mete el paquete dentro de la copia.

Al abrirlo, el programa busca el paquete en su interior y empieza. En un PC preparado para compilar OGE, crea el `.exe` con el compilador de Visual Studio; el resultado es equivalente.

*Código: `src/export/game_exporter.cpp`, `src/runtime/runtime_main.cpp`.*

## 15. Compilar OGE

Solo hace falta si quieres cambiar el código. Necesitas [Visual Studio](https://visualstudio.microsoft.com/es/) con **Desarrollo para el escritorio con C++**, que incluye CMake.

```
git clone https://github.com/R1ct0r/OGE-Otro-Game-Engine-.git
cd OGE-Otro-Game-Engine-
cmake -B build -A x64
cmake --build build --config Release
```

El resultado queda en `build/bin/Release/`. `Ejecutar_OGE.bat` lo abre.

## 16. Pruebas automáticas

`OGE_Tests.exe` comprueba que todo sigue funcionando:

```
build\bin\Release\OGE_Tests.exe --all
```

También puedes probar una sola parte, por ejemplo `--verify-terrain`, `--verify-city`, `--verify-bases`, `--verify-audio`, `--verify-noge` o `--verify-cinematics`. Con `--scene-shot` puedes comparar el mismo proyecto en NOGRE, OGRE y NOGE (modos 0, 1 y 2) y ver cuánto tarda cada uno. La lista completa está en `src/tests/tests_main.cpp`.

Algunas pruebas usan modelos, Blender o el motor ZOZO. Si falta alguno, esas pruebas pueden fallar u omitirse.

## 17. Publicar una versión nueva

GitHub compila OGE y publica el `.zip` cuando recibe una etiqueta que empieza por `v`:

```
git tag v0.2.0
git push origin v0.2.0
```

El proceso está en `.github/workflows/release.yml`, y el contenido del `.zip` se decide en `scripts/release/package.ps1`.

Si cambias esta documentación, ejecuta `python scripts/release/build_docs.py` para actualizar las versiones HTML. Necesita `pip install markdown`.
