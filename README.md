# Totono para macOS ARM64

Runtime nativo para abrir una instalación local de **YOU and ME and HER** en un Mac con Apple Silicon. No usa Wine, Rosetta ni emuladores: reemplaza el motor de Windows (Mware) por uno escrito desde cero que lee los mismos paquetes `.npk` y ejecuta los mismos scripts.

El port arranca hasta el menú de título y avanza por las primeras escenas con imagen, texto y audio. **Todavía no es jugable de principio a fin:** faltan guardar y cargar partidas, videos y transiciones (ver [Estado](#estado)).

| Menú de título | Primera escena |
| --- | --- |
| ![Menú de título dibujado por el runtime nativo](docs/capturas/01-menu-titulo.jpg) | ![Diálogo en español con los botones Omitir y Automático](docs/capturas/02-dialogo.jpg) |
| Arranque completo de los scripts originales, con el parche en español y el lienzo de 1024×576 escalado a la ventana. | Fondo, caja de diálogo y texto con las fuentes del juego, dibujados con Core Graphics y Core Text. |

## Contenido

- [Tutorial: de cero a la primera escena](#tutorial-de-cero-a-la-primera-escena)
- [Cómo funciona](#cómo-funciona)
- [Herramienta de diagnóstico](#herramienta-de-diagnóstico)
- [Estado](#estado)
- [Estructura del código](#estructura-del-código)

## Tutorial: de cero a la primera escena

### 1. Requisitos

| Necesitas | Para qué |
| --- | --- |
| Mac con Apple Silicon (M1 o posterior) | El binario es ARM64 nativo. |
| macOS 26 | Versión mínima declarada en `Package.swift`. |
| Xcode o Command Line Tools con Swift 6 | Compilar el runtime y la VM. |
| Zstandard de Homebrew | Se enlaza de forma estática; la app final no lo necesita. |
| Tu instalación legítima del juego | El repositorio no incluye assets ni scripts. |

```bash
xcode-select --install
```

```bash
brew install zstd
```

### 2. Colocar el código junto al juego

El runtime busca `script.npk` y `cg-001.npk` en la carpeta superior a `dist/`. La forma más sencilla es que el repositorio viva dentro de la carpeta del juego, al lado de los `.npk`:

```text
You and Me and Her/
├─ script.npk, cg-001.npk, voice.npk, sound.npk, font.npk, system.npk, dx.npk
├─ patch/_base.npk          ← parche en español (tiene prioridad sobre la base)
├─ Package.swift, src/, tools/, tests/, docs/   ← este repositorio
└─ dist/YOU and ME and HER.app                   ← se crea en el paso 4
```

El `.gitignore` funciona como lista de permitidos: nada del juego (`.npk`, `.exe`, `.dll`, imágenes, audio) entra en Git aunque compartan carpeta.

### 3. Comprobar que el juego se lee bien (opcional)

```bash
./totono-tool inspect .
```

La salida esperada con la edición estudiada:

```text
Game detected: Totono / Mware NPK3 candidate
Archives: 8
Unique resources: 15158
Patch overrides: 2131
...
Index and boot-resource checks: valid
Playability: not yet implemented
```

`Playability: not yet implemented` es normal: la herramienta no certifica el juego completo mientras falten guardado y video.

### 4. Compilar y abrir la app

```bash
swift test
```

```bash
./tools/build-app.sh
```

```bash
open "dist/YOU and ME and HER.app"
```

`build-app.sh` compila en modo release para arm64, empaqueta el `.app` con su icono y licencias, y lo firma ad hoc. Si la app está dentro de `dist/`, encuentra el juego sola y arranca sin preguntar. Si no lo encuentra, muestra un selector de carpeta.

También puedes indicar otra instalación y abrir el panel de diagnóstico desde el principio:

```bash
"dist/YOU and ME and HER.app/Contents/MacOS/Totono" --game "/ruta/al/juego" --debug
```

### 5. Jugar con teclado, ratón o mando

El juego recibe los códigos de tecla de DirectInput que esperaba en Windows. El ratón se convierte a coordenadas de 1024×576 aunque la ventana tenga otro tamaño. Los mandos compatibles con GameController también funcionan.

Estos atajos son de la app y no llegan al juego:

| Menú | Acción | Atajo |
| --- | --- | --- |
| Juego | Abrir carpeta del juego | ⌘O |
| Juego | Reiniciar | ⌘R |
| Juego | Pausar / Reanudar | ⌘P |
| Juego | Usar WebP locales con hashes distintos | — |
| Ver | Panel de diagnóstico | ⌘D |
| Ver | Pantalla completa | ⌃⌘F |
| Totono | Salir | ⌘Q |

El panel de diagnóstico está oculto por defecto. Aparece con `--debug`, con ⌘D o cuando hay un error. Dentro, **Ejecutar** crea una sesión a 60 Hz, **Pausar** detiene el reloj y **Reanudar script** avanza un paso manual.

### 6. Si algo falla

| Síntoma | Causa y solución |
| --- | --- |
| `SHA-256 mismatch: media/cg/...png` con firma `RIFF...WEBP` | Tu `cg-001.npk` trae imágenes recomprimidas a WebP sin actualizar los hashes. Activa **Juego → Usar WebP locales con hashes distintos** (activado por defecto en la app) o pasa `--allow-transformed-webp` en consola. Ver [diagrama 03](#3-leer-un-recurso). |
| macOS dice que no puede verificar la app | La firma es ad hoc y sin notarizar. Abre la app con clic derecho → Abrir la primera vez. |
| Error de compilación por `zstd.h` o `libzstd.a` | Falta `brew install zstd`; el paquete espera `/opt/homebrew/opt/zstd`. |
| Pide la carpeta del juego al abrir | La app no está en `dist/` dentro de la instalación. Usa ⌘O o `--game`. |
| El panel muestra un error de opcode o de clase nativa | Es una parte del motor aún sin implementar. El error indica script, línea y offset; ver [Herramienta de diagnóstico](#herramienta-de-diagnóstico). |

Tus partidas se guardan en `~/Library/Application Support/Totono/Save`. Hoy se crean los archivos, pero cargar una partida todavía no restaura la escena. No sobrescribas una ranura valiosa.

## Cómo funciona

Los diagramas están en [docs/diagramas](docs/diagramas). Cada SVG tiene su fuente Mermaid editable en `docs/diagramas/fuentes/`.

### 1. Un juego es datos más un motor

El contenido (historia, imágenes, voces) está escrito como scripts de Squirrel, un lenguaje abierto, dentro de paquetes NPK3. Los scripts no dependen de Windows: le piden cosas al motor por nombre, como «crea un sprite» o «reproduce este sonido». El port responde a esas mismas peticiones con tecnologías de Apple. Es la misma estrategia de ScummVM.

![Contenido del juego leído por el motor Mware en Windows y por Totono Runtime en macOS](docs/diagramas/svg/01-datos-y-motor.svg)

### 2. Las capas, del archivo a la pantalla

Swift se ocupa de los archivos y de la ventana. C++ contiene la VM y las clases del motor. Ambas partes se comunican por una API en C, [TotonoNative.h](src/Native/include/TotonoNative.h).

![Capas: lector NPK3, sistema de archivos virtual, lector de scripts, VM Squirrel, capa Mware nativa, frameworks de Apple y ventana](docs/diagramas/svg/02-capas.svg)

### 3. Leer un recurso

Cada recurso se descifra en memoria cuando el juego lo pide; nada se extrae al disco. La verificación SHA-256 no se desactiva: solo existe una excepción acotada para los WebP camuflados de `cg-001.npk`.

![Flujo de lectura: normalizar ruta, elegir parche o base, descifrar, descomprimir y verificar el hash](docs/diagramas/svg/03-leer-recurso.svg)

| Paquete | Entradas | Contenido |
| --- | ---: | --- |
| script.npk | 1,459 | Historia y lógica (scripts NUT) |
| cg-001.npk | 5,194 | Fondos, personajes, interfaz |
| voice.npk | 7,765 | Voces Ogg Vorbis |
| sound.npk | 379 | Música y efectos Ogg |
| font.npk | 5 | 3 OTF y 2 TTF |
| system.npk | 342 | `setting.ini` y 341 shaders Direct3D (no se usan) |
| dx.npk | 14 | Videos WMV3 con audio WMAv2 |
| patch/_base.npk | 2,131 | Parche en español |

### 4. De un archivo `.nut` a la VM

Los `.nut` son closures de Squirrel 2.2.5 ya compiladas, envueltas en el formato SCRP. El port las amplía de 32 a 64 bits en memoria y las ejecuta en una VM compilada para ARM64. No se traduce código x86. Mware añadió el opcode `0x3D`, que el port implementa como `MWARE_TOSTRING`. Cualquier otro opcode desconocido detiene la VM con un error claro.

![Carga de un script: separar bytecode y constantes, ampliar a 64 bits, ejecutar y comprobar opcodes](docs/diagramas/svg/04-scripts.svg)

### 5. Qué pasa en cada frame

El script se suspende cuando espera un clic o un tiempo, y el motor lo despierta en el siguiente frame. La VM conserva variables, pila y subhilos entre suspensiones, así que el juego escribe «espera un clic» como una línea normal.

![Secuencia de un frame: timer, animaciones, despertar la VM, dibujar y leer la entrada](docs/diagramas/svg/05-frame.svg)

### 6. Reimplementar Mware

Los scripts solo ven las clases del centro. Mientras respondan igual, al juego le da lo mismo qué hay detrás.

![Correspondencia entre las tecnologías de Windows, las clases SQ que usa el script y los frameworks de macOS](docs/diagramas/svg/06-clases-mware.svg)

El `.exe` no se descompiló. Cada clase se implementa a partir de lo que los scripts piden, sin clases vacías ni respuestas falsas de «éxito»:

![Ciclo de trabajo: ejecutar, fallar, estudiar con disassemble, implementar y probar](docs/diagramas/svg/07-metodo.svg)

### 7. Guardado

Mware guarda la VM entera, no «capítulo 3, línea 120». El port ya lee y escribe los contenedores MWCF y recorre partidas reales de Windows. Falta reconstruir la VM viva a partir del volcado (detalles en [docs/SNAPSHOT.md](docs/SNAPSHOT.md)).

![Estructura de una ranura de guardado: info, val, thum y frames.npf con su grafo de objetos](docs/diagramas/svg/08-guardado.svg)

### Regenerar los diagramas

Tras editar un `.mmd`, vuelve a generar su SVG con el estilo común:

```bash
npx -y @mermaid-js/mermaid-cli@11 -c docs/diagramas/mermaid-config.json -b white -i docs/diagramas/fuentes/02-capas.mmd -o docs/diagramas/svg/02-capas.svg
```

## Herramienta de diagnóstico

`totono-tool` compila el runtime en release y lo ejecuta sin abrir ventana. Todo lo que contenga texto o datos del juego debe guardarse en `.local/`, que Git ignora.

| Comando | Qué hace |
| --- | --- |
| `inspect GAME [--json]` | Índices, recursos de arranque y conteo por formato. No certifica toda la instalación. |
| `list GAME [FILTRO]` | Rutas virtuales, por ejemplo `media/cg/bg/`. |
| `verify GAME [FILTRO]` | Comprueba SHA-256 de todos los recursos efectivos; devuelve 1 si alguno falla. `transformedWebP` enumera aparte los WebP aceptados. |
| `read GAME RUTA` | Entrega un recurso verificado por stdout. |
| `scripts GAME` | Estadísticas estructurales de los 1,459 scripts. |
| `disassemble GAME RUTA` | Funciones, líneas, offsets y cadenas de un `.nut`. No reconstruye código fuente. |
| `--probe-script GAME` | Carga `main.nut` en la VM sin ejecutarlo. |
| `--boot GAME` | Un intento de arranque; muestra la pila de scripts si falta una función. |
| `--boot-steps GAME N` | Avanza hasta N suspensiones (1 a 1000). Son pasos, no frames temporizados. |
| `--dump-scene GAME N` | Vuelca la escena tras N pasos. |
| `--validate-game GAME` | Índices, un fondo y el arranque; falla en la primera incompatibilidad. |

Ejemplos:

```bash
./totono-tool verify . > .local/verify-game.json
```

```bash
./totono-tool disassemble . media/script/framework/app/capp.nut > .local/capp-disassembly.txt
```

```bash
./totono-tool --boot-steps . 10
```

`./tools/check-local.sh GAME` repite tests, build, inventario, análisis de scripts, lectura de recursos y arranque. Devuelve error mientras haya recursos rechazados o APIs pendientes.

## Estado

**Última comprobación local:** 108 tests sintéticos, 2 omitidos, 0 fallos. `inspect` lee 8 paquetes y 15,158 recursos, con 2,131 sustituidos por el parche. De ellos, 10,697 coinciden con su SHA-256 y 4,461 son WebP transformados que se decodifican con la opción correspondiente.

| Funciona | Pendiente |
| --- | --- |
| Abrir y verificar los 8 paquetes NPK3 | Guardar y cargar partidas (reconstruir la VM) |
| Ejecutar los scripts reales en Squirrel ARM64 | Videos WMV3 |
| Arranque hasta el menú de título y primeras escenas | Transiciones y efectos (341 shaders DXBC) |
| Sprites con transparencia, escala, fades y mezcla | Rotación, gradientes y tintes de sprites |
| Texto con las fuentes del juego | Ruby y escritura progresiva del texto |
| Música, voces y efectos Ogg con volumen y bucles | Mezclador por grupos y bucles exactos a nivel de muestra |
| Teclado, ratón y mandos | Errores sueltos de escenas |
| Contenedores de guardado MWCF | Enteros de 32 bits que el juego pueda esperar |

<details>
<summary>Detalle técnico por componente</summary>

- NPK3 AES-CBC, padding, segmentos Zstandard, límites de lectura y SHA-256. Recursos de hasta 256 MiB en memoria; sin streaming multimedia.
- Rutas relativas con separadores Windows, sin distinguir mayúsculas. Se rechazan rutas absolutas, `..` y nombres duplicados. `patch/*.npk` tiene prioridad sobre la base, en orden alfabético entre parches (pendiente de confirmar con varios parches).
- Squirrel 2.2.5 ARM64: closures, variables, ramas, generadores, excepciones y scripts importados. Las 546 constantes SCRP se instalan en la tabla raíz antes de cada closure. La VM usa enteros de 64 bits.
- `SQApp` carga las fuentes de `[Font]` en `setting.ini` con Core Text; Hiragino Sans sustituye a MS PGothic. `getMilliTime` usa un reloj monotónico. `showMessageBox` presenta un diálogo modal con los botones e iconos Win32 y suspende los pasos reentrantes.
- `SQScene` conserva habilitación y escalas temporales. `SQAction1D` resuelve acciones inmediatas y aplica el factor de potencia. `SQProcess` conserva nombre y flags. `ScriptSession` usa el tiempo real de cada frame para fades de sprites, texto y audio.
- `SQSprite` carga imágenes, recorta, ordena por prioridad y dibuja color, escala y fade. `link` sigue al padre a un nivel; `setPivot` se almacena. `SQText` dibuja texto básico.
- `SQSound` usa AVAudioPlayer con reproducción, pausa, parada, volumen y panorama. Los bucles por segmentos usan un temporizador de 5 ms y pueden tener discontinuidades.
- `SQFile` lee y escribe bajo la raíz de guardado, rechaza enlaces simbólicos y codifica o decodifica el contenedor MWCF con reemplazo atómico. Si falla `SerializeRootTable`, se descarta `frames.npf`, pero `info.npf`, `val.npf` y la miniatura pueden haber cambiado.

El [plan de port](docs/PORTING_PLAN.md), las [dependencias](docs/DEPENDENCIES.md), la [tabla de opcodes](docs/OPCODE_SUPPORT.md) y el [formato de guardado](docs/SNAPSHOT.md) documentan la evidencia y los siguientes pasos.

</details>

## Estructura del código

```text
src/Archive/NPKArchive.swift      capa 1: AES, Zstandard, SHA-256, WebP
src/Filesystem/GameFiles.swift    capa 2: disco virtual, parche, setting.ini
src/Script/NutScript.swift        capa 3: SCRP → closure de 64 bits, ScriptSession
src/Native/                       capa 4: el Mware nuevo (C++ / Objective-C++)
  Native.cpp                      SQApp, sesión, bucle de frame, input
  Sprite.cpp · Text.cpp           SQSprite y SQText con Core Graphics y Core Text
  Sound.mm                        SQSound con AVAudioPlayer
  Scene.cpp                       SQScene, SQAction1D, SQProcess
  File.cpp                        SQFile y contenedor MWCF
  Snapshot.cpp · GraphSnapshot.cpp  lectura de frames.npf
  Dialog.mm · Input.mm            NSAlert y GameController
  include/TotonoNative.h          puente C entre Swift y C++
src/Platform/macOS/               ventana AppKit, menús y CLI
third_party/squirrel2/            VM Squirrel 2.2.5 con el opcode 0x3D
tests/                            tests sintéticos, sin assets del juego
tools/build-app.sh                compila, empaqueta y firma el .app
docs/                             plan, opcodes, dependencias, guardado y diagramas
```

## Licencias y límites

El repositorio no contiene Wine, Rosetta, emuladores, assets ni scripts del juego. Las capturas de `docs/capturas/` son la única excepción a esa regla y sirven solo para documentar el funcionamiento. Se reutilizan Squirrel 2.2.5 (zlib), Zstandard (BSD) y el conocimiento del formato de MwareStuff (Unlicense); sus licencias se copian dentro de la app. NitroSharp, nipa y libnpengine se estudiaron, pero no se incorporaron. La firma de la app es ad hoc para uso local, sin notarización.
