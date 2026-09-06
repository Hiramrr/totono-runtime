# Port de Totono a macOS ARM64

## Decisión basada en la instalación local

Fecha de análisis: 2026-09-05. La carpeta inicial no tenía repositorio Git ni código del port. Contiene una edición Windows de Totono con Mware y NPK3, además de un parche español identificado por `setting.ini`. No es la edición N2System/NPA que presupone el planteamiento inicial. Se preservan los originales en su ubicación. El repositorio usa una lista de rutas permitidas y excluye recursos propietarios y resultados locales.

La elección inicial es D, una aplicación nativa pequeña con la VM abierta Squirrel y una capa de compatibilidad Mware específica. A y B se estudiaron primero. NitroSharp interpreta NsScript, mientras que estos scripts son closures serializadas Squirrel dentro de SCRP. Adaptar su VM no resolvería este cambio de lenguaje. Su arquitectura de entidades y temporización puede orientar decisiones posteriores, pero no se incorpora código de NitroSharp por ahora.

## Experimentos reproducidos

- NitroSharp `e3869842bb5bdd5ed95344027297620cd54454a6`, rama `rebuild`, sin cambios: `dotnet build NitroSharp.slnx` termina con 0 errores y 184 advertencias en .NET 10.0.107 ARM64. El README todavía menciona .NET 7 y un nombre antiguo de solución.
- Arranque sin cambios: `FileLoadException`, arquitectura del assembly incompatible. `Game.csproj` fija `PlatformTarget=x64` y parámetros AOT `avx2,aes`.
- Rebuild con `-p:PlatformTarget=ARM64`, sin editar fuentes: 0 errores y 25 advertencias. El arranque siguiente se investiga desde su directorio de salida.
- Los paquetes nativos incluidos tienen FFmpeg sólo para Windows x64 y FreeType/OpenAL para macOS x64. Hay resolución de bibliotecas macOS y ventana SDL3/Cocoa en las fuentes; eso no demuestra ejecución ARM64. Faltan validar Metal, shaders y ABI multimedia.
- nipa `248ba4b1706ca033e9b60be15273b7eaad478398` soporta Totono NPA. Usa Win32 y zlib. No lee NPK3 ni interpreta scripts. Su identificador Totono no significa compatibilidad con esta edición.
- MwareStuff `043e345f1534cbf9e152fb2f863063d994425089` documenta NPK2/3 y ofrece herramientas de traducción NUT. Se reutiliza el conocimiento del formato y las claves públicas de compatibilidad. No se ejecutan sus hooks ni inyectores Windows.
- Reconocimiento preliminar: 1,457 closures SCRP analizadas estructuralmente, tres casos pendientes entre scripts base y parche. Se detectaron 57 valores distintos de opcode. El inventario final debe incluir los casos pendientes y distinguir instrucciones VM de funciones del juego.

Los logs completos permanecen en `.local/`, fuera de Git. No se ejecutó ni descompiló código del EXE original.

## Arquitectura original y formatos

`totono_en.exe` y `Mware.dll` son PE32 i386. Imports de Mware incluyen D3D11, X3DAudio, XAPOFX, XInput, Media Foundation, WinMM, Win32 y libvorbisfile. `dxgi.dll` es una DLL .NET auxiliar. Nada de ello debe cargarse en macOS.

| Paquete | Entradas | Contenido observado |
| --- | ---: | --- |
| cg-001.npk | 5,194 | 5,191 PNG, 2 JPG y una entrada sin extensión |
| dx.npk | 14 | WMV, codecs aún por inspeccionar |
| font.npk | 5 | 3 OTF y 2 TTF |
| script.npk | 1,459 | NUT |
| sound.npk | 379 | Ogg |
| system.npk | 342 | configuración INI y 341 shaders DXBC |
| voice.npk | 7,765 | Ogg |
| patch/_base.npk | 2,131 | 704 PNG, 1,426 Ogg, 1 NUT |

NPK3 tiene cabecera de 32 bytes, IV de 16 bytes, cantidad de entradas y longitud del índice cifrado. AES-256-CBC con padding PKCS7 protege índice y segmentos independientes. Cada entrada tiene ruta UTF-8, tamaño, SHA-256 y segmentos con offset de 64 bits, tamaño cifrado, tamaño comprimido y tamaño descomprimido. Zstandard comprime los segmentos cuando el tamaño almacenado es menor. Leer bajo demanda, validar límites y hash, sin extracción masiva.

SCRP contiene bytecode Squirrel, con tag FAFA y cabecera SQIR. El perfil observado usa enteros serializados de 32 bits. No confundir ancho de datos con arquitectura del ejecutable macOS. Hay tablas de literales, funciones, instrucciones, líneas y un bloque adicional que requiere estudio. La revisión exacta y la carga en una VM abierta deben confirmarse experimentalmente.

Configuración local: 1024×576, UTF8, sonido XAudio2 y guardado en `<APPDATA>/Nitroplus/totono/1.00`. No se han encontrado saves dentro de esta instalación. No se han inspeccionado carpetas personales ajenas al proyecto.

## Qué aporta NitroSharp y qué falta

Las fuentes contienen parser y compilador NsScript, entidades, sprites y texto, entrada SDL3, gráficos Veldrid, audio XAudio2/OpenAL y decodificación FFmpeg. Su lector NPA rechaza compresión y cifrado de datos. No hay lector NPK3 ni VM Squirrel ni bindings Mware para esta edición. Su README avisa que el guardado no es fiable y que no es un reemplazo listo para jugar.

libnpengine es otra implementación abierta, LGPL-3.0, centrada en Steins;Gate. No se encontró evidencia de soporte Mware/NPK3/Squirrel para Totono. No justifica reemplazar la VM Squirrel por otro intérprete incompatible.

## Subsistemas y orden de implementación

1. Herramienta `totono-tool inspect`, lectura NPK3 sin modificar archivos, hashes e inventario. Fixtures sintéticos para truncamiento, padding, offsets, segmentos, zstd y rutas.
2. Parser SCRP/NUT estructural, sin inventar comandos a partir de cadenas sueltas. Tabla de opcodes VM y llamadas estáticas PREPCALLK. Marcar llamadas dinámicas y funciones definidas por los scripts; no etiquetarlas automáticamente como APIs nativas.
3. Compilar Squirrel compatible para ARM64. Probar carga de `main.nut`, registrar imports y detenerse con script/línea/función ante la primera API faltante. No convertir x86 ni sustituir errores por retornos falsos.
4. Aplicación AppKit nativa con selección de carpeta, índice de recursos, imagen bajo demanda y texto. Una previsualización de recursos no cuenta como Milestone 1. Ese hito requiere que los diálogos y el fondo resulten de ejecutar el flujo real del script.
5. Bindings necesarios para arranque, importación, clases Mware y scheduler. `main.nut` referencia `media/script/system/boot.nut`. Implementar sólo el recorrido observado y probar cada API añadida.
6. Capas y alpha, coordenadas originales, click/teclado/fullscreen; luego transiciones. Los shaders DXBC requieren equivalentes propios en Metal o Core Animation, no cargar blobs Direct3D.
7. Audio Ogg: comprobar codecs, decodificador ARM64 y mezcla de voz/música/SE. Volúmenes separados, bucles y fades con tests de muestras y duración.
8. WMV: ffprobe sobre muestras locales. Probar AVFoundation y, si el codec lo requiere, FFmpeg ARM64. Conservar originales, usar streaming o caché temporal.
9. Estado y persistencia: investigar APIs y lecturas/escrituras del juego antes de decidir el esquema. Separar saves, configuración y estado persistente. No simular que un guardado funciona.
10. Menú real y nueva partida, sesiones largas, decisiones, video y guardado. Compatibilidad escena por escena con fallos explícitos.

## Filesystem y estado narrativo

Los recursos son de sólo lectura. Resolver rutas Windows con separadores, diferencias de mayúsculas y aliases explícitos. Rechazar rutas que salgan de la raíz. La precedencia del parche es una hipótesis que debe documentarse y contrastarse con referencias y archivos duplicados.

Las futuras escrituras irán a `~/Library/Application Support/Totono/`. El alias `<APPDATA>/Nitroplus/totono/1.00` apuntará a un subdirectorio controlado. Reemplazos atómicos, versionado del formato y separación entre reinicio de VM, nueva partida y borrado del estado persistente. No borrar estado al reiniciar sin evidencia del comportamiento original.

Las particularidades con spoilers se documentarán en `SPOILER_TECHNICAL_NOTES.md`. Tests necesarios: reapertura del proceso, reinicio narrativo, carga de save anterior con estado persistente posterior, cambios de menú, rutas Windows y recuperación tras escritura interrumpida. Son requisitos de investigación, todavía no comportamiento demostrado.

## Riesgos concretos

- Edición y parche distintos del perfil NPA japonés. No inferir la edición comercial sólo por el nombre del EXE o una clave compatible.
- Versión y ABI de Squirrel. La carga de bytecode requiere compatibilidad exacta de opcodes, tipos y closures, además de la cabecera.
- Gran API nativa Mware, con clases y scheduler que no vienen en Squirrel.
- Estado meta sin ejecución de referencia. Registrar incertidumbre; no prometer equivalencia de saves.
- 341 shaders propietarios DXBC, multimedia Windows y escenas con efectos especiales.
- NuGet emite avisos de vulnerabilidades sobre dependencias de NitroSharp. Quedan registrados, no se silencian ni incorporan esas dependencias al nuevo runtime.

## Fuentes y licencias

- [NitroSharp](https://github.com/CommitteeOfZero/nitrosharp), MIT. Inspección y build local, sin código incorporado por ahora.
- [nipa](https://github.com/Wilhansen/nipa), permiso de uso con atribución en nipa.c. Referencia NPA, no dependencia.
- [MwareStuff](https://github.com/marcussacana/MwareStuff), Unlicense. Referencia de formato NPK3 y perfiles de compatibilidad.
- [Squirrel](https://www.squirrel-lang.org/), consultar licencia de la versión que se incorpore. La VM 3.x actual no debe asumirse compatible con el perfil local.
- [libnpengine](https://github.com/FGRE/libnpengine), LGPL-3.0. Evaluación de alcance, sin integración.

No se descargan recursos del juego. Todo recurso analizado procede de esta instalación local. La implementación se basa en formatos, código abierto y llamadas observadas en scripts. No es un proceso clean-room formal con equipos separados.
