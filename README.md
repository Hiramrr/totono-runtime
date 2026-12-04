# Totono Runtime: YOU and ME and HER nativo en Mac y iPad

[![CI](https://github.com/Hiramrr/totono-runtime/actions/workflows/ci.yml/badge.svg)](https://github.com/Hiramrr/totono-runtime/actions/workflows/ci.yml)
[![Licencia MIT](https://img.shields.io/badge/licencia-MIT-blue.svg)](LICENSE)
![macOS 26 · Apple Silicon](https://img.shields.io/badge/macOS_26-Apple_Silicon-black?logo=apple)
![iPadOS 18+](https://img.shields.io/badge/iPadOS-18%2B-black?logo=apple)

Motor reescrito desde cero para jugar **YOU and ME and HER** en un Mac con Apple Silicon o en un iPad, a partir de los archivos de tu copia de Windows. No usa Wine, Rosetta ni emuladores: sustituye el motor original (Mware) por uno nativo en Swift y C++ que lee los mismos paquetes `.npk` y ejecuta los mismos scripts.

El port ejecuta la historia con imagen, texto, audio, videos, menús, configuración, guardado y carga. Un recorrido automático arranca el juego en cada uno de los 671 guiones de historia: 664 corren sin errores y los 7 restantes dependen de variables que fijan escenas anteriores, no de funciones del motor. Los efectos visuales usan el renderizador de macOS. Falta calibrar su fidelidad frente al motor de Windows. Ver [Estado](#estado) y [efectos visuales](docs/VISUAL_EFFECTS.md).

| Menú de título | Primera escena |
| --- | --- |
| ![Menú de título dibujado por el runtime nativo](docs/capturas/01-menu-titulo.jpg) | ![Diálogo en español con los botones Omitir y Automático](docs/capturas/02-dialogo.jpg) |
| Arranque completo de los scripts originales, con el parche en español y el lienzo de 1024×576 escalado a la ventana. | Fondo, caja de diálogo y texto con las fuentes del juego, dibujados con Core Graphics y Core Text. |

<sub>Capturas del juego original. El arte pertenece a sus titulares de derechos y se muestra solo para documentar el funcionamiento del runtime.</sub>

## Inicio rápido (Mac)

Con Xcode o las Command Line Tools instaladas y los archivos del juego en alguna carpeta de tu Mac:

```bash
git clone https://github.com/Hiramrr/totono-runtime.git
cd totono-runtime
./tools/build-app.sh
open "dist/YOU and ME and HER.app"
```

La primera vez, la app te pide la carpeta del juego (la que contiene `script.npk`). Después la recuerda. Si algo no sale así, sigue el [tutorial completo](#tutorial-mac).

## Aviso legal

Proyecto **no oficial**, hecho por aficionados y sin ánimo de lucro. No está afiliado, patrocinado ni aprobado por Nitroplus, sus distribuidores (JAST USA, Steam) ni ningún otro titular de derechos de YOU and ME and HER. Los nombres y marcas pertenecen a sus dueños y se usan sólo para indicar con qué juego es compatible.

- Este repositorio **no distribuye el juego**: no contiene paquetes `.npk`, ejecutables, scripts, imágenes, audio, video ni fuentes del juego, ni versiones convertidas de ellos. La única excepción son las dos capturas de arriba, incluidas para documentar el funcionamiento.
- Para usarlo necesitas **tu propia copia comprada legalmente** del juego. El runtime la lee en su sitio y no extrae recursos al disco (salvo la conversión local de los videos para AVFoundation).
- No se aceptan issues ni pull requests con contenido del juego. Ver [CONTRIBUTING.md](CONTRIBUTING.md).
- El código se ofrece «tal cual», sin garantía, bajo la licencia de [LICENSE](LICENSE). Los componentes de terceros conservan las suyas ([dependencias](docs/DEPENDENCIES.md)).

## Contenido

- [Inicio rápido (Mac)](#inicio-rápido-mac)
- [Aviso legal](#aviso-legal)
- [Tutorial: Mac](#tutorial-mac)
- [Tutorial: iPad](#tutorial-ipad)
- [Cómo funciona](#cómo-funciona)
- [Herramienta de diagnóstico](#herramienta-de-diagnóstico)
- [Estado](#estado)
- [Estructura del código](#estructura-del-código)
- [Contribuir](#contribuir)

## Tutorial: Mac

### 1. Requisitos

| Necesitas | Para qué |
| --- | --- |
| Mac con Apple Silicon (M1 o posterior) | El binario es ARM64 nativo. |
| macOS 26 | Versión mínima declarada en `Package.swift`. |
| Xcode o Command Line Tools con Swift 6 | Compilar el runtime. Con `xcode-select --install` basta. |
| [Homebrew](https://brew.sh) y `ffmpeg` (recomendado) | Convierte los videos WMV del juego la primera vez. Sin él, el juego funciona pero los videos se ven en negro. |
| Tu copia legítima del juego para Windows | El repositorio no incluye nada del juego. |

```bash
xcode-select --install
brew install ffmpeg
```

### 2. Prepara los archivos del juego

El runtime usa los archivos de la **versión de Windows** ya instalada, no el instalador. La forma más sencilla de conseguirlos es copiarlos desde un PC con Windows donde tengas el juego. En Steam: clic derecho en el juego → **Administrar** → **Ver archivos locales**. Copia la carpeta entera a tu Mac, por ejemplo a `~/Juegos/You and Me and Her`.

La carpeta debe quedar así (el `.exe` y las `.dll` pueden estar, pero no se usan):

```text
You and Me and Her/
├─ script.npk      historia y lógica
├─ cg-001.npk      imágenes
├─ voice.npk       voces
├─ sound.npk       música y efectos
├─ font.npk        fuentes
├─ system.npk      configuración
├─ dx.npk          videos
└─ patch/_base.npk parche en español (opcional; si está, tiene prioridad)
```

### 3. Descarga y compila

Clona el repositorio en cualquier carpeta (no hace falta que sea la del juego) y compila la app:

```bash
git clone https://github.com/Hiramrr/totono-runtime.git
cd totono-runtime
./tools/build-app.sh
```

`build-app.sh` compila en modo release para arm64, empaqueta `dist/YOU and ME and HER.app` con las licencias y la firma ad hoc. La primera compilación tarda unos minutos. Puedes arrastrar la app a **Aplicaciones** si quieres.

Antes de compilar puedes ejecutar los tests, que no necesitan el juego:

```bash
TOTONO_SILENT=1 swift test
```

### 4. Primer arranque

```bash
open "dist/YOU and ME and HER.app"
```

1. La app pide la carpeta del juego: elige la que contiene `script.npk`. La recordará en los siguientes arranques. Para cambiarla, usa **Juego → Abrir carpeta del juego…** (⌘O).
2. Si tienes `ffmpeg`, la app convierte los videos una sola vez. Los logos cortos del inicio se convierten antes del primer cuadro, así que **el primer arranque tarda unos segundos más**. Los videos largos (opening y finales) se convierten en segundo plano. Si llegas a uno antes de que termine, se verá en negro esa vez. Las copias quedan en `~/Library/Application Support/Totono/Movies`. Para convertirlos todos de antemano: `./totono-tool movies "/ruta/al/juego"`.
3. El juego arranca en la pantalla de título. Las opciones de pantalla completa y tamaño de ventana del menú de configuración del juego funcionan y se recuerdan.

<details>
<summary>Alternativa: clonar dentro de la carpeta del juego</summary>

Si el repositorio vive dentro de la carpeta del juego, la app de `dist/` la encuentra sola sin preguntar. El `.gitignore` funciona como lista de permitidos: nada del juego (`.npk`, `.exe`, `.dll`, imágenes, audio) entra en Git aunque comparta carpeta.

```bash
cd "/ruta/a/You and Me and Her"
git init
git remote add origin https://github.com/Hiramrr/totono-runtime.git
git fetch origin
git checkout -t origin/master
./tools/build-app.sh
```

`git checkout` sólo escribe los archivos del repositorio; los del juego quedan ignorados.

</details>

También puedes indicar la carpeta y abrir el panel de diagnóstico desde la terminal:

```bash
"dist/YOU and ME and HER.app/Contents/MacOS/Totono" --game "/ruta/al/juego" --debug
```

### 5. Controles

Ratón: clic izquierdo avanza y elige, clic derecho oculta la caja de texto o abre el menú, y la rueda abre el historial. La ventana puede tener cualquier tamaño: el ratón se traduce a las coordenadas de 1024×576 del juego. También funcionan los mandos compatibles con GameController.

Atajos del propio juego:

| Tecla | Acción |
| --- | --- |
| Enter o clic | Avanzar |
| A | Modo automático |
| Ctrl (mantener) | Saltar texto |
| B | Historial |
| Espacio | Ocultar la caja de texto |
| S / L | Guardado rápido / carga rápida |
| D | Partidas guardadas |
| C | Ajustes |
| M | Menú |
| F1 | Abrir la carpeta de partidas |

Atajos de la app (no llegan al juego):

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

### 6. Partidas

Tus partidas se guardan en `~/Library/Application Support/Totono/Save` (F1 dentro del juego abre esa carpeta). Guardar y cargar restauran la escena completa. Las partidas son propias de este port (formato `TNF3`, con lectura de `TNF2`): no se intercambian con las de Windows. Cada partida recuerda la ruta de la carpeta del juego donde se creó, así que no muevas el juego de sitio una vez que empieces a jugar.

### 7. Comprobar la instalación (opcional)

Si algo no carga, revisa que el juego se lee bien:

```bash
./totono-tool inspect "/ruta/al/juego"
```

La salida esperada con la edición estudiada:

```text
Game detected: Totono / Mware NPK3 candidate
Archives: 8
Unique resources: 15158
Patch overrides: 2131
...
Index and boot-resource checks: valid
Inspection scope: archive indexes, boot resources and category presence; not full payload integrity or playability
Runtime supports playing YOU and ME and HER.
```

`inspect` solo revisa índices y recursos de arranque, no certifica el juego completo. Sin el parche en español verás un paquete menos y 0 sustituciones. Si falta `dx.npk`, la línea de comprobación dice `Missing resource category: media/dx/`.

### 8. Si algo falla

| Síntoma | Causa y solución |
| --- | --- |
| Pide la carpeta del juego en cada arranque | La carpeta elegida no contiene `script.npk` y `cg-001.npk`, o se movió. Elige la carpeta correcta con ⌘O. |
| Error al validar un recurso `media/dx/...` | Falta `dx.npk`. Cópialo junto a los demás `.npk`. |
| `SHA-256 mismatch: media/cg/...png` con firma `RIFF...WEBP` | Tu `cg-001.npk` trae imágenes recomprimidas a WebP sin actualizar los hashes. Activa **Juego → Usar WebP locales con hashes distintos** (activado por defecto en la app) o pasa `--allow-transformed-webp` en consola. Ver [diagrama 03](#3-leer-un-recurso). |
| Los videos se ven en negro | Falta `ffmpeg` o la conversión aún no termina. Instala `brew install ffmpeg` y ejecuta `./totono-tool movies "/ruta/al/juego"`. |
| macOS dice que no puede verificar la app | Solo pasa si copiaste la app compilada desde otro Mac: la firma es ad hoc y sin notarizar. Ábrela con clic derecho → **Abrir** la primera vez, o compílala tú. |
| El panel muestra un error de opcode o de clase nativa | Es una parte del motor aún sin implementar. El error indica script, línea y offset; ver [Herramienta de diagnóstico](#herramienta-de-diagnóstico) y abre un issue sin copiar texto del juego. |

## Tutorial: iPad

El mismo motor corre en iPadOS 18 o posterior. La app se compila en el Mac y se instala en tu iPad con tu propia cuenta de Apple. Sirve una cuenta gratuita, pero entonces la firma caduca a los 7 días y hay que volver a instalarla (las partidas se conservan).

### 1. Requisitos

- Todo lo del [tutorial de Mac](#tutorial-mac) y haber abierto el juego al menos una vez en el Mac con `ffmpeg`, para tener los videos convertidos.
- **Xcode completo** (desde la App Store, no solo las Command Line Tools) con tu Apple ID añadido en **Xcode → Settings → Accounts**.
- XcodeGen: `brew install xcodegen`.
- Un iPad con iPadOS 18 o posterior y un cable.

### 2. Prepara el iPad

1. Conecta el iPad al Mac y acepta **Confiar en este ordenador**.
2. Activa el modo desarrollador: **Ajustes → Privacidad y seguridad → Modo de desarrollador**. El iPad se reinicia.
3. Busca el identificador del iPad:

```bash
xcrun devicectl list devices
```

### 3. Busca tu Team ID

Es un código de 10 caracteres. Con tu Apple ID ya añadido en Xcode, este comando lo muestra (es el valor `OU=`):

```bash
security find-certificate -c "Apple Development" -p | openssl x509 -noout -subject
```

Si no aparece ningún certificado, abre cualquier proyecto en Xcode, elige tu equipo en **Signing & Capabilities** para que lo cree y repite el comando.

### 4. Compila e instala

```bash
TOTONO_TEAM=TU_TEAM_ID ios/build.sh ID_DEL_IPAD
```

El script genera el proyecto de Xcode, compila en release, firma con tu equipo e instala la app en el iPad. El identificador de la app es `local.totono.runtime.ipad`. Si Xcode dice que ya está en uso, cámbialo en `ios/project.yml`.

La primera vez, iPadOS no deja abrir la app hasta que confíes en ti mismo como desarrollador: **Ajustes → General → VPN y gestión de dispositivos →** tu Apple ID **→ Confiar**.

### 5. Copia el juego al iPad

La carpeta del juego en el iPad es la carpeta de la app, visible desde el Finder del Mac:

1. Con el iPad conectado, abre el Finder, elige el iPad en la barra lateral y ve a la pestaña **Archivos**.
2. Arrastra sobre **YOU and ME and HER** los `.npk` del juego y la carpeta `patch` si usas el parche. `dx.npk` no hace falta.
3. Arrastra también la carpeta de videos convertidos, `~/Library/Application Support/Totono/Movies`, para que quede como `Movies/` dentro de la app. En el Finder, ⇧⌘G abre esa ruta. El iPad no puede ejecutar ffmpeg, así que los videos se convierten en el Mac.

También puedes copiar los archivos con la app **Archivos** del iPad, en **En mi iPad → YOU and ME and HER**.

Abre la app. Si no encuentra los archivos, muestra qué falta; toca la pantalla para que vuelva a buscarlos.

### 6. Controles en el iPad

| Gesto | Equivale a |
| --- | --- |
| Tocar | Clic izquierdo |
| Mantener y arrastrar | Arrastrar con el botón izquierdo (barras de volumen) |
| Tocar con dos dedos | Clic derecho (menú, ocultar la caja de texto) |
| Deslizar con dos dedos arriba o abajo | Rueda del ratón (historial de texto) |
| Trackpad, ratón o teclado | Igual que en el Mac |

Una barra de botones ofrece los atajos del teclado: automático, saltar, historial, ocultar, guardado y carga rápidos, partidas, ajustes y menú. Si la imagen deja una franja negra debajo, la barra se coloca ahí con sus nombres. Si no, queda plegada en un botón en el borde derecho.

Si el sistema no puede decodificar Ogg Vorbis (el simulador de iOS 18.3 no puede), la música y las voces quedan en silencio y el juego sigue. Para probar en el simulador, ejecuta `ios/build.sh` sin `TOTONO_TEAM`.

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
| system.npk | 342 | `setting.ini` y 341 shaders Direct3D. El port usa equivalentes de los efectos en macOS |
| dx.npk | 14 | Videos WMV3 con audio WMAv2 |
| patch/_base.npk | 2,131 | Parche en español |

### 4. De un archivo `.nut` a la VM

Los `.nut` son closures de Squirrel 2.2.5 ya compiladas, envueltas en el formato SCRP. El port las amplía de 32 a 64 bits en memoria y las ejecuta en una VM compilada para ARM64. No se traduce código x86. Mware añadió el opcode `0x3D`, que el port implementa como `MWARE_TOSTRING`. Cualquier otro opcode desconocido detiene la VM con un error claro. La VM también ordena un booleano frente a un número como 0 o 1, porque los guiones comparan banderas que empiezan en `false` con contadores.

![Carga de un script: separar bytecode y constantes, ampliar a 64 bits, ejecutar y comprobar opcodes](docs/diagramas/svg/04-scripts.svg)

### 5. Qué pasa en cada frame

El script se suspende cuando espera un clic o un tiempo, y el motor lo despierta en el siguiente frame. La VM conserva variables, pila y subhilos entre suspensiones, así que el juego escribe «espera un clic» como una línea normal.

![Secuencia de un frame: timer, animaciones, despertar la VM, dibujar y leer la entrada](docs/diagramas/svg/05-frame.svg)

### 6. Reimplementar Mware

Los scripts solo ven las clases del centro. Mientras respondan igual, al juego le da lo mismo qué hay detrás.

![Correspondencia entre las tecnologías de Windows, las clases SQ que usa el script y los frameworks de macOS](docs/diagramas/svg/06-clases-mware.svg)

No se copió código del `.exe`. Solo se analizó su formato de guardado, por interoperabilidad, para poder leer las partidas existentes ([SNAPSHOT.md](docs/SNAPSHOT.md)). Cada clase se implementa a partir de lo que los scripts piden, sin clases vacías ni respuestas falsas de «éxito»:

![Ciclo de trabajo: ejecutar, fallar, estudiar con disassemble, implementar y probar](docs/diagramas/svg/07-metodo.svg)

### 7. Guardado

Mware guarda la VM entera, no «capítulo 3, línea 120». El port hace lo mismo con un formato propio (`TNF3`, con lectura de `TNF2`): vuelca el grafo de objetos de la VM y lo reconstruye al cargar. También lee los contenedores MWCF y recorre partidas reales de Windows, pero no las carga; [docs/SNAPSHOT.md](docs/SNAPSHOT.md) documenta ese formato y lo que faltaría para importarlas.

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
| `movies GAME` | Convierte con `ffmpeg` los 14 videos WMV a H.264/AAC para AVFoundation. La app lo hace sola en segundo plano. |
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

Variables de entorno para diagnóstico: `TOTONO_SILENT=1` carga y valida los sonidos sin reproducirlos (las esperas de audio terminan al instante), `TOTONO_TRACE=1` lista en stderr cada guion importado y `TOTONO_STUBS=1` lista al salir cuántas veces pidió el juego cada método del motor que se acepta pero aún no se dibuja.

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

**Última comprobación local:** 140 tests en modo silencioso (`TOTONO_SILENT=1`), 3 omitidos, 0 fallos. Incluyen 14 pruebas visuales. La prueba de reproducción real de audio se omite en modo silencioso; sin la carpeta del juego también se omite la prueba de arranque (4 omitidos, como en el CI). `inspect` lee 8 paquetes y 15,158 recursos, con 2,131 sustituidos por el parche. De ellos, 10,697 coinciden con su SHA-256 y 4,461 son WebP transformados que se decodifican con la opción correspondiente. Un recorrido automático sin ventana arrancó el juego en cada uno de los 671 guiones de historia (5,000 pasos cada uno, con omisión activada, elecciones al azar y cuadros dibujados periódicamente): 664 terminaron sin errores. Los otros 7 (`e1165a`, `e2005`, `e2011`, `e2022`, `e2031`, `e2032a`, `z9999`) leen variables de ruta que solo existen si se llega jugando desde las escenas previas. El recorrido prueba que cada guion arranca y avanza, no que cada rama de cada elección se haya visto.

| Funciona | Pendiente |
| --- | --- |
| Abrir y verificar los 8 paquetes NPK3 | Calibrar filtros, curvas y fragmentación frente a Windows |
| Ejecutar los scripts reales en Squirrel ARM64 |  |
| Historia, elecciones, teléfono, título y menús |  |
| Guardar y cargar, con acciones visuales en curso y lectura de TNF2 |  |
| Videos WMV convertidos con ffmpeg y reproducidos con AVFoundation | Mezclador por grupos y bucles exactos a nivel de muestra |
| Sprites con transparencia, escala, rotación, tintes, degradados y fades | Volumen con rampa en videos |
| Máscaras, esténciles y ventanas de recorte sobre sprites y texto |  |
| Desenfoque suave (shading), sepia, monocromo y negativo sobre sprites | Vibración y palancas del mando |
| Imágenes deformadas, desplazamiento de texturas y fragmentación | Enteros de 32 bits que el juego pueda esperar |
| Transiciones con imagen de regla, sacudidas de sprites | Partidas de Windows (solo se inspeccionan) |
| Superficies con sprites y texto, copias por nombre, recortes y capturas |  |
| Cámara con perspectiva y ortografía, movimiento y giro, recorte y trayectorias |  |
| Tono, saturación, brillo, niveles, ondas, lente, tramado y estelas de movimiento |  |
| Texto con las fuentes del juego, ruby, color por carácter, sombras y transiciones |  |
| Música, voces y efectos Ogg con volumen y bucles |  |
| Teclado, ratón con rueda y botones de mando |  |
| Configuración: pantalla completa, tamaño de ventana, aspecto, enlaces |  |
| Salida y reinicio pedidos por el propio guion |  |

<details>
<summary>Detalle técnico por componente</summary>

- NPK3 AES-CBC, padding, segmentos Zstandard, límites de lectura y SHA-256. Recursos de hasta 256 MiB en memoria; sin streaming multimedia.
- Rutas relativas con separadores Windows, sin distinguir mayúsculas. Se rechazan rutas absolutas, `..` y nombres duplicados. `patch/*.npk` tiene prioridad sobre la base, en orden alfabético entre parches (pendiente de confirmar con varios parches).
- Squirrel 2.2.5 ARM64: closures, variables, ramas, generadores, excepciones y scripts importados. Las 546 constantes SCRP se instalan en la tabla raíz antes de cada closure. La VM usa enteros de 64 bits.
- `SQApp` carga las fuentes de `[Font]` en `setting.ini` con Core Text; Hiragino Sans sustituye a MS PGothic. `getMilliTime` usa un reloj monotónico. `showMessageBox` presenta un diálogo modal con los botones e iconos Win32 y suspende los pasos reentrantes. `applySystemConfig` publica pantalla completa, tamaño de ventana y relación de aspecto; la app los aplica a la ventana y los recuerda entre sesiones. `SystemCall` solo abre enlaces `http(s)` en el navegador o la carpeta de guardado. `exit` y `RebootRequest` terminan la sesión para que la app salga o arranque una nueva; `setCursorPosition` mueve el puntero real solo si la ventana tiene el foco.
- `SQScene` conserva habilitación y escalas temporales. `SQAction1D` resuelve acciones inmediatas y aplica el factor de potencia. `SQProcess` conserva nombre y flags. `ScriptSession` usa el tiempo real de cada frame para fades de sprites, texto y audio.
- `SQSprite` carga imágenes, recorta y dibuja por prioridad. Aplica tintes, degradados, transiciones con regla y filtros sobre los píxeles. Una malla de triángulos deforma las imágenes, repite sus coordenadas de textura y separa los fragmentos. La cámara proyecta sus vértices y recorta los triángulos antes de dividir por la profundidad. `link` conserva las transformaciones de los padres. Las superficies componen sprites y texto y permiten copias por nombre.
- `SQText` usa Core Text para las fuentes, cursiva, escritura progresiva y anotaciones ruby. Los colores por carácter y ruby pueden cambiar con el tiempo. El texto admite sombras, transformaciones, máscaras, transiciones, sacudidas y estelas. El renderizador conserva la imagen mientras no cambian sus parámetros.
- Los efectos usan RGBA de 8 bits en la CPU. Las curvas de tempo, los filtros y la física de los fragmentos necesitan comparación con Windows. Los DXBC no se ejecutan directamente. [Efectos visuales](docs/VISUAL_EFFECTS.md) describe las llamadas y los límites.

- `SQSound` usa AVAudioPlayer con reproducción, pausa, parada, volumen y panorama. Los Ogg se decodifican al reproducirse por primera vez y las pistas largas liberan su PCM al detenerse: el juego precarga las 36 pistas de música y decodificarlas todas costaba cerca de 1 GB. Los bucles por segmentos usan un temporizador de 5 ms y pueden tener discontinuidades.
- `SQFile` lee y escribe bajo la raíz de guardado, rechaza enlaces simbólicos y codifica o decodifica el contenedor MWCF con reemplazo atómico. Si falla `SerializeRootTable`, se descarta `frames.npf`, pero `info.npf`, `val.npf` y la miniatura pueden haber cambiado.

El [plan de port](docs/PORTING_PLAN.md), las [dependencias](docs/DEPENDENCIES.md), la [tabla de opcodes](docs/OPCODE_SUPPORT.md) y el [formato de guardado](docs/SNAPSHOT.md) documentan la evidencia y los siguientes pasos.

</details>

## Estructura del código

```text
src/Archive/NPKArchive.swift      capa 1: AES, Zstandard, SHA-256, WebP
src/Filesystem/GameFiles.swift    capa 2: disco virtual, parche, setting.ini
src/Script/NutScript.swift        capa 3: SCRP → closure de 64 bits, ScriptSession
src/Runtime/MovieCache.swift      conversión única de los WMV con ffmpeg
src/Native/                       capa 4: el Mware nuevo (C++ / Objective-C++)
  Native.cpp                      SQApp, sesión, bucle de frame, input
  Sprite.cpp · Text.cpp           SQSprite y SQText con Core Graphics y Core Text
  Sound.mm                        SQSound con AVAudioPlayer
  Movie.mm                        sprites de video con AVAssetReader
  Scene.cpp                       SQScene, SQAction1D, SQProcess
  File.cpp                        SQFile y contenedor MWCF
  Snapshot.cpp · GraphSnapshot.cpp  lectura de frames.npf
  Dialog.mm · Input.mm            NSAlert y botones de GameController
  include/TotonoNative.h          puente C entre Swift y C++
src/Platform/macOS/               ventana AppKit, menús y CLI
third_party/squirrel2/            VM Squirrel 2.2.5 con el opcode 0x3D
tests/                            tests sintéticos, sin assets del juego
src/Platform/iOS/ · ios/          app de iPad (UIKit) y su proyecto XcodeGen
third_party/zstd/                 Zstandard 1.5.7 compilado desde fuente
tools/build-app.sh                compila, empaqueta y firma el .app
docs/                             plan, opcodes, dependencias, guardado y diagramas
```

## Licencias y límites

El código propio se publica bajo la licencia MIT ([LICENSE](LICENSE)). El repositorio no contiene Wine, Rosetta, emuladores, assets ni scripts del juego. Las capturas de `docs/capturas/` son la única excepción a esa regla y sirven solo para documentar el funcionamiento. Se reutilizan Squirrel 2.2.5 (zlib, `third_party/squirrel2/COPYRIGHT`), Zstandard 1.5.7 (BSD, `third_party/zstd/LICENSE`) y el conocimiento del formato de MwareStuff (Unlicense, `third_party/licenses/MwareStuff.txt`); sus licencias se copian dentro de la app. NitroSharp, nipa y libnpengine se estudiaron, pero no se incorporaron. La firma de la app es ad hoc para uso local, sin notarización.

## Contribuir

Lee [CONTRIBUTING.md](CONTRIBUTING.md): cómo ejecutar `swift build` y `TOTONO_SILENT=1 swift test`, qué tests se omiten sin el juego y la regla de no subir nada del juego. Los fallos de seguridad se informan en privado según [SECURITY.md](SECURITY.md). Cada push y pull request compila y ejecuta los tests sintéticos en GitHub Actions ([ci.yml](.github/workflows/ci.yml)).
