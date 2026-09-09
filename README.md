# Totono para macOS ARM64

Runtime nativo en desarrollo para usar una instalación local de YOU and ME and HER. Esta versión lee NPK3, analiza NUT/SCRP, carga Squirrel y abre una ventana de diagnóstico con un recurso gráfico del juego. **Todavía no permite jugar.**

La instalación estudiada usa Mware, no el N2System/NPA que espera NitroSharp. El arranque completa la inicialización del framework y se suspende. Al reanudar la misma VM completa `InitGlobalVars` y se detiene en `CheckGlobalVars` porque falta `SQFile`. El Milestone 1 sigue pendiente: aún no hay diálogos ejecutados ni avance de la historia mediante clic.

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
./totono-tool disassemble "/ruta/al/juego" media/script/framework/app/capp.nut > .local/capp-disassembly.txt
./totono-tool --probe-script "/ruta/al/juego"
./totono-tool --boot "/ruta/al/juego"
./totono-tool --boot-steps "/ruta/al/juego" 10
./totono-tool --validate-game "/ruta/al/juego"
```

`verify` sin filtro comprueba todos los recursos efectivos después de aplicar los parches y devuelve código 1 si alguno falla. `inspect` sólo comprueba índices, recursos de arranque y categorías; no certifica toda la instalación. `--validate-game` comprueba además un fondo y el arranque, y falla ante la primera incompatibilidad.

`--probe-script` carga `main.nut` en la VM sin ejecutarlo. La carga puede contener instrucciones desconocidas en funciones aún no llamadas; la VM lanza un error si llega a ejecutarlas. `--boot` intenta el arranque y devuelve un error con la pila de scripts cuando falta una función. `scripts` genera estadísticas estructurales y compila el archivo NUT que viene en texto fuente. Las consultas estáticas de métodos no equivalen a una lista de APIs nativas: muchas son funciones del propio juego.

`read GAME VIRTUAL_PATH` entrega un único recurso por stdout después de comprobar su SHA-256. Es útil para conectar un analizador, pero cualquier salida con contenido del juego debe permanecer fuera de Git.

## Estado y límites

- NPK3 AES-CBC, padding, segmentos Zstandard, límites de lectura y SHA-256.
- Rutas relativas con separadores Windows y comparación sin distinguir mayúsculas. Se rechazan rutas absolutas, `..` y nombres duplicados dentro de un paquete.
- Prioridad de `patch/*.npk` sobre archivos base. Orden alfabético entre parches, pendiente de confirmar en instalaciones con varios parches.
- Squirrel 2.2.5 ARM64, closures, variables, ramas, generadores, excepciones y carga de scripts importados. Los tests cubren casos sintéticos, no equivalencia completa del motor.
- Lectura de las 546 constantes SCRP encontradas en los scripts, con enteros, floats y cadenas UTF-8. Se instalan en la tabla raíz antes de ejecutar cada closure.
- `SQApp` implementa el constructor y el registro de fuentes del arranque con Core Text. Usa Hiragino Sans como sustituto explícito de MS PGothic. No reproduce sus métricas ni renderiza diálogos todavía.
- `SQScene` conserva habilitación y escalas temporales. `SQAction1D` resuelve acciones inmediatas; rechaza duraciones distintas de cero y tempo distinto de cero. No hay renderizado de escena ni reloj de actualización todavía.
- `IncludeFile` comparte la lectura verificada y ejecución en tabla raíz de `Import`. No se ha demostrado equivalencia de otras variantes de entorno o caché.
- `SQApp.defineSoundGroup` registra nombres por instancia y evita duplicados. Todavía no reproduce audio ni aplica volumen.
- `ScriptSession` conserva variables, closures y subhilos entre suspensiones. La ventana permite reanudar manualmente; no hay reloj de frames todavía.
- Falta implementar el opcode Mware `0x3D`, `SQFile`, las acciones temporizadas y los demás métodos de `SQApp`.
- `SQProcess` conserva nombre y flags de bloqueo y desuso. `SQAction1D` aplica el factor de potencia al valor inmediato. El gestor del juego sigue controlando los subhilos.
- `SQApp.getMilliTime` usa un reloj monotónico. El nombre de producto corresponde a VERSIONINFO de la edición local. El título solicitado se conserva por sesión y la ventana lo aplica al terminar cada paso, incluso si falla.
- `GetSavePathRoot` devuelve una ruta propia en Application Support/Totono/Save. Todavía no crea archivos ni importa partidas de Windows.
- Audio, video, saves y menús aún no están implementados. Se confirmaron Ogg Vorbis y videos WMV3 con audio WMAv2.
- Recursos de hasta 256 MiB en memoria por lectura. No hay streaming multimedia todavía.
- La VM usa enteros de 64 bits; queda estudiar desbordamientos y conversiones que el juego espere de 32 bits.

No contiene Wine, Rosetta, emuladores, assets ni scripts del juego. La firma de la aplicación es ad hoc para uso local, sin notarización.

El [plan](docs/PORTING_PLAN.md), las [dependencias](docs/DEPENDENCIES.md) y la [tabla de opcodes](docs/OPCODE_SUPPORT.md) detallan la evidencia y los siguientes pasos. Los informes derivados de recursos locales quedan en `.local/`, que Git ignora.

## Resultado de las pruebas locales

34 tests sintéticos pasan. El inventario de 1,459 scripts termina sin errores e incluye 546 constantes SCRP. La verificación completa lee 15,158 recursos efectivos: 10,697 pasan SHA-256 y 4,461 fallan. Los fallidos contienen WebP con nombres PNG y hashes distintos de los registrados en cg-001.npk. Esto apunta a un paquete transformado con índices de hash sin actualizar, no a una prueba de corrupción aleatoria. No se cambió ningún original ni se desactivó la verificación.

Para avanzar hacia la escena inicial hace falta implementar escenas y temporización, además de resolver esta discrepancia de los gráficos. Una copia intacta del paquete de la instalación legítima permitiría distinguir el contenido original del transformado. No se descargan recursos del juego.

`./tools/check-local.sh GAME` repite tests, build, inventario, análisis de scripts, lectura de recursos y arranque. Devuelve error mientras haya recursos rechazados o APIs pendientes. Los informes permanecen en `.local/`.

`disassemble` muestra funciones, líneas, offsets, operandos y cadenas usadas por LOAD, DLOAD, GETK y PREPCALLK. No reconstruye código fuente. Su salida puede contener texto del juego y debe guardarse en `.local/`.

El error de opcode incluye un offset en bytes relativo a la función ejecutada. `disassemble` muestra el offset dentro del recurso original. Una VM suspendida tampoco se anuncia como ejecución completa. `--boot` hace una sola prueba; `--boot-steps` conserva la sesión y avanza hasta COUNT suspensiones, con límite de 1 a 1000. Devuelve error si agota ese límite sin terminar. Son pasos de ejecución, no frames temporizados.

En la ventana, "Probar script inicial" crea una sesión nueva. "Reanudar script" continúa esa sesión y se deshabilita al terminar o fallar. Seleccionar otra carpeta descarta la sesión anterior.
