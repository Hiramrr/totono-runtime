# Totono para macOS ARM64

Runtime nativo en desarrollo para usar una instalación local de YOU and ME and HER. Esta versión lee NPK3, analiza NUT/SCRP, carga Squirrel y abre una ventana de diagnóstico con un recurso gráfico del juego. **Todavía no permite jugar.**

La instalación estudiada usa Mware, no el N2System/NPA que espera NitroSharp. El arranque llega hasta `CApp.nut` y se detiene porque falta la clase nativa `SQApp`. El Milestone 1 sigue pendiente: aún no hay diálogos ejecutados ni avance de la historia mediante clic.

## Compilar y abrir

Requiere Apple Silicon, macOS 26, Swift 6 y Zstandard de Homebrew. El ejecutable resultante enlaza Zstandard de forma estática.

```sh
swift test
./tools/build-app.sh
open "dist/YOU and ME and HER.app"
```

Selecciona la carpeta que contiene `script.npk`. También puedes indicar la ruta al arrancar:

```sh
"dist/YOU and ME and HER.app/Contents/MacOS/Totono" --game "/ruta/al/juego" --debug
```

La aplicación lee los recursos locales sin copiarlos. La imagen es una previsualización de diagnóstico, no la escena inicial reconstruida. En esta instalación el primer fondo falla la comprobación SHA-256, por lo que muestra un recurso verificado del parche y conserva el aviso.

## Diagnóstico

```sh
./totono-tool inspect "/ruta/al/juego"
./totono-tool inspect "/ruta/al/juego" --json
./totono-tool list "/ruta/al/juego" media/cg/bg/
./totono-tool verify "/ruta/al/juego" > .local/verify-game.json
./totono-tool scripts "/ruta/al/juego" > .local/script-report.json
./totono-tool --probe-script "/ruta/al/juego"
./totono-tool --boot "/ruta/al/juego"
./totono-tool --validate-game "/ruta/al/juego"
```

`verify` sin filtro comprueba todos los recursos efectivos después de aplicar los parches y devuelve código 1 si alguno falla. `inspect` sólo comprueba índices, recursos de arranque y categorías; no certifica toda la instalación. `--validate-game` comprueba además un fondo y el arranque, y falla ante la primera incompatibilidad.

`--probe-script` carga `main.nut` en la VM sin ejecutarlo. `--boot` intenta el arranque y devuelve un error con la pila de scripts cuando falta una función. `scripts` genera estadísticas estructurales y compila el archivo NUT que viene en texto fuente. Las consultas estáticas de métodos no equivalen a una lista de APIs nativas: muchas son funciones del propio juego.

`read GAME VIRTUAL_PATH` entrega un único recurso por stdout después de comprobar su SHA-256. Es útil para conectar un analizador, pero cualquier salida con contenido del juego debe permanecer fuera de Git.

## Estado y límites

- NPK3 AES-CBC, padding, segmentos Zstandard, límites de lectura y SHA-256.
- Rutas relativas con separadores Windows y comparación sin distinguir mayúsculas. Se rechazan rutas absolutas, `..` y nombres duplicados dentro de un paquete.
- Prioridad de `patch/*.npk` sobre archivos base. Orden alfabético entre parches, pendiente de confirmar en instalaciones con varios parches.
- Squirrel 2.2.5 ARM64, closures, variables, ramas, generadores, excepciones y carga de scripts importados. Los tests cubren casos sintéticos, no equivalencia completa del motor.
- Falta implementar el opcode Mware `0x3D`, la clase `SQApp` y las demás APIs nativas que aparezcan durante el arranque.
- Audio, video, saves y menús aún no están implementados. Se confirmaron Ogg Vorbis y videos WMV3 con audio WMAv2.
- Recursos de hasta 256 MiB en memoria por lectura. No hay streaming multimedia todavía.
- La VM usa enteros de 64 bits; queda estudiar desbordamientos y conversiones que el juego espere de 32 bits.

No contiene Wine, Rosetta, emuladores, assets ni scripts del juego. La firma de la aplicación es ad hoc para uso local, sin notarización.

El [plan](docs/PORTING_PLAN.md), las [dependencias](docs/DEPENDENCIES.md) y la [tabla de opcodes](docs/OPCODE_SUPPORT.md) detallan la evidencia y los siguientes pasos. Los informes derivados de recursos locales quedan en `.local/`, que Git ignora.

## Resultado de las pruebas locales

20 tests sintéticos pasan. La verificación completa lee 15,158 recursos efectivos: 10,697 pasan SHA-256 y 4,461 fallan. Los fallidos contienen WebP con nombres PNG y hashes distintos de los registrados en cg-001.npk. Esto apunta a un paquete transformado con índices de hash sin actualizar, no a una prueba de corrupción aleatoria. No se cambió ningún original ni se desactivó la verificación.

Para avanzar hacia la escena inicial hace falta resolver tanto la capa SQApp como esta discrepancia de los gráficos. Una copia intacta del paquete de la instalación legítima permitiría distinguir el contenido original del transformado. No se descargan recursos del juego.

`./tools/check-local.sh GAME` repite tests, build, inventario, análisis de scripts, lectura de recursos y arranque. Devuelve error mientras haya recursos rechazados o APIs pendientes. Los informes permanecen en `.local/`.
