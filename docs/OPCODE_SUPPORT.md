# Cobertura de opcodes

> **Nota (octubre de 2026):** este inventario es de la primera etapa del port. El opcode `0x3D` ya está implementado como `MWARE_TOSTRING` y la tabla de APIs de la capa Mware quedó atrás: el estado vigente de cada clase está en la sección «Estado» del [README](../README.md).

Inventario estructural de la instalación local. Incluye el NUT fuente compilado con Squirrel 2.2.5. Conteos de instrucciones, no de ejecuciones.

| Opcode VM | Apariciones | Implementación |
| --- | ---: | --- |
| `AND` | 1008 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `APPENDARRAY` | 1961 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `ARITH` | 14325 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `BITW` | 12 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `BWNOT` | 1 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `CALL` | 121869 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `CLASS` | 130 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `CLONE` | 38 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `CLOSURE` | 6402 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `CMP` | 1246 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `COMPARITH` | 274 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `COMPARITHL` | 86 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `DLOAD` | 12716 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `DMOVE` | 3698 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `EQ` | 4433 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `EXISTS` | 423 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `FOREACH` | 514 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `GET` | 5681 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `GETK` | 56395 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `GETVARGV` | 417 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `INC` | 8 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `INCL` | 262 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `INSTANCEOF` | 232 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `JMP` | 5204 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `JNZ` | 7 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `JZ` | 9698 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LINE` | 712 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOAD` | 100446 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADBOOL` | 18350 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADFLOAT` | 1141 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADFREEVAR` | 583 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADINT` | 126027 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADNULLS` | 12276 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `LOADROOTTABLE` | 441 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `MOVE` | 12898 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NE` | 975 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NEG` | 2439 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NEWARRAY` | 966 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NEWSLOT` | 26050 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NEWSLOTA` | 8566 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NEWTABLE` | 4446 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `NOT` | 702 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `OR` | 976 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `PINC` | 146 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `PINCL` | 113 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `POPTRAP` | 6 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `POSTFOREACH` | 514 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `PREPCALL` | 781 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `PREPCALLK` | 121689 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `PUSHTRAP` | 6 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `RESUME` | 1 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `RETURN` | 10126 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `SET` | 7815 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `TAILCALL` | 834 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `THROW` | 12 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `TYPEOF` | 78 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |
| `UNKNOWN_0x3D` | 17082 | Sí: `MWARE_TOSTRING`, extensión de Mware. |
| `VARGC` | 63 | VM Squirrel 2.2.5. Equivalencia completa pendiente. |

## APIs de la capa Mware

| Llamada | Estado |
| --- | --- |
| `Import` | Parcial. Acepta rutas completas y rutas relativas a `media/script`, con ejecución en tabla raíz. Sin caché ni variantes de entorno. |
| `GetScreenWidth` | Lee SCREEN_WIDTH de setting.ini. |
| `GetScreenHeight` | Lee SCREEN_HEIGHT de setting.ini. |
| `SQApp` | Fuentes Core Text, reloj, título, entrada básica, audio por tipo y grupo, `RandomI` y limpieza de caché compatible. Otros métodos pendientes. |
| `SQScene` | Habilitación, escalas temporales y desenfoque radial sobre la imagen final. |
| `SQAction1D` | Acciones de duración cero y tempo cero. Las acciones temporizadas fallan explícitamente. |
| `IncludeFile` | Una ruta verificada, ejecución en tabla raíz. |
| `SQApp.defineSoundGroup` | Registro acotado de nombres por instancia, sin duplicados. Sin reproducción ni volumen. |
| `SQProcess` | Nombre, setLock y setDisused con flags enteros 0/1. El gestor del juego controla los subhilos. |
| `SQFile` | Lectura plana confinada, enteros/floats de 32 bits, seek y tamaño. Pendientes escritura, cadenas y formato codificado. |
| `SQSound` | AVAudioPlayer, carga verificada, controles básicos y bucles por temporizador. Pendientes mezcla por grupos, fades y bucles precisos. |
| `SQSprite` | Imágenes, tintes, degradados, transformaciones, transiciones, filtros, deformación por malla, textura repetida, fragmentación y cámara. Ver [efectos visuales](VISUAL_EFFECTS.md). |
| `SQText` | Core Text, escritura progresiva, cursiva, ruby, colores por carácter, sombras, transformaciones, máscaras, transiciones y filtros. |
| `SQApp.getMilliTime` | Milisegundos monotónicos desde la creación de la instancia. |
| `SQApp.getProductName`, `setWindowTitle` | Nombre de la edición local y título por sesión, aplicado por AppKit después de cada paso. |
| `GetSavePathRoot` | Ruta propia configurable en ScriptSession. No implica soporte de lectura ni escritura de partidas. |
| `Print` | El texto básico llega al renderizador. Falta reproducir el diálogo completo. |
| `BG` | Los comandos crean sprites, pero la primera escena aún queda negra. |
| `MusicStart` | Carga y reproduce audio con AVAudioPlayer. Mezcla y sincronía completas pendientes. |
| `SceneEnd` | El primer cierre de escena se ejecuta; quedan rutas sin probar. |

La VM reconoce 61 valores del Squirrel original. La instalación utiliza los valores listados arriba, incluido `0x3D`, fuera de esa tabla. Reconocer una instrucción no garantiza la semántica de Mware ni sus APIs.

El informe local contiene 2017 nombres distintos en PREPCALLK. No se incluyen los nombres completos aquí para evitar información narrativa innecesaria. Se generan con `./totono-tool scripts GAME`. Las llamadas PREPCALL dinámicas requieren ejecución o análisis adicional.

Los tests cubren parsing, fuente compilada, importación, variables, ramas, closures, generadores, excepciones y fallos explícitos. No existe todavía un test de equivalencia por cada opcode ni por cada método del juego.

El lector valida también los dos índices de literales de DLOAD. Los 546 valores del bloque de constantes SCRP se leen por separado y no alteran los conteos de opcodes originales.

La VM detiene con una excepción la ejecución de opcodes desconocidos. Permite cargar funciones que los contienen si aún no se ejecutan. Esto no implementa 0x3D, ni lo sustituye por MOVE u otra instrucción. Los errores incluyen fuente y función en la pila, offset relativo a la función y operandos.

ScriptSession permite suspensión y reanudación explícita de la VM. Los subhilos heredan el contexto de callbacks de la sesión y conservan su ubicación en los errores. La sesión queda terminal después de un error o terminación. No es todavía un scheduler de frames ni una implementación del estado narrativo persistente.
