# Dependencias y procedencia

## Código incorporado

| Componente | Versión | Licencia | Uso |
| --- | --- | --- | --- |
| Squirrel | 2.2.5 | zlib, texto en `third_party/squirrel2/COPYRIGHT` | Compilar NUT fuente y ejecutar closures Squirrel |
| Zstandard | 1.5.7 | BSD (zstd se distribuye con licencia dual BSD o GPLv2; este proyecto la usa bajo BSD). Texto en `third_party/zstd/LICENSE` y copia en `third_party/licenses/Zstandard.txt` | Descompresión NPK3. Fuentes en `third_party/zstd/`, compiladas por SwiftPM para macOS e iOS |
| MwareStuff | commit 043e345f1534cbf9e152fb2f863063d994425089 | Unlicense | Referencia del formato y dos claves públicas de compatibilidad |
| Foundation, AppKit, UIKit, CommonCrypto, Core Graphics, Core Text, AVFoundation, CoreMedia, CoreVideo, GameController | SDK de macOS e iOS | Apple SDK | Ventana, archivos, AES-CBC, SHA-256, dibujo, fuentes, audio, video y mandos |

Squirrel se obtuvo del [paquete oficial 2.2.5](https://sourceforge.net/projects/squirrel/files/squirrel2/squirrel%202.2.5%20stable/). SHA-256 del tar original: `8667e181ac2e0428d60d74a4fae6b5c15b8ed0f0933253cc7cf1aaa847d0ee25`. Sólo se incorporaron las fuentes y cabeceras de la VM, junto con su licencia. No se compila la biblioteca estándar con acceso al sistema de archivos o comandos del sistema.

Las fuentes modificadas tienen un comentario al principio. Cambios sobre Squirrel 2.2.5:

- Declarar las funciones de memoria antes de usarlas en templates para Clang.
- Incluir `math.h` antes de definir la macro interna `type`, que entra en conflicto con libc++ moderna.
- Sustituir formatos `sprintf` y `vsprintf` por versiones acotadas. Dimensionar el buffer de errores antes de formatear.
- Corregir los formatos de enteros y punteros para LP64.
- Heredar el contexto del runtime en los subhilos y emitir sus errores antes de perder la pila en thread.call.
- Añadir un caso de error a la ejecución de opcodes desconocidos, con operandos y offset relativo a la función. El switch original no tenía caso por defecto.
- Corregir el condicional duplicado de `sq_rawdeleteslot`, según el comportamiento de la implementación oficial posterior.

Los opcodes originales no se han modificado. El lector Swift transforma los campos serializados de 32 bits al formato de datos de la VM de 64 bits en memoria. Esto no convierte código x86. La semántica de desbordamiento de enteros de 32 bits aún requiere compatibilidad explícita; ampliar el almacenamiento no demuestra equivalencia total de ejecución.

La implementación de NPK3 es nueva y consulta la estructura publicada por [MwareStuff](https://github.com/marcussacana/MwareStuff/blob/master/NPK3Tool/NPK.cs). Las claves públicas de los perfiles proceden de su `Program.cs`. No se copió código descompilado de Totono. No es un proceso clean-room formal.

## Herramientas de desarrollo

Swift 6 con Clang del SDK de Apple. Zstandard ya no se toma de Homebrew: sus fuentes 1.5.7 están en `third_party/zstd/` (sólo `lib/common`, `lib/compress`, `lib/decompress` y las cabeceras públicas; no llevan comentarios de modificación del port) y SwiftPM las compila con `ZSTD_DISABLE_ASM` y el espacio de nombres `ZSTD_` para XXH. Así el mismo código enlaza para macOS e iOS. `Package.swift` declara macOS 26.0 e iOS 18.0 como mínimos.

La app de iPad (`ios/`) se genera con [XcodeGen](https://github.com/yonaskolb/XcodeGen) desde `ios/project.yml` y enlaza el producto `TotonoCore` del paquete. XcodeGen y Xcode sólo se usan para compilar; no forman parte de la app. El equipo de firma se pasa con la variable `TOTONO_TEAM` y no se guarda en el repositorio.

[FFmpeg](https://ffmpeg.org/) es opcional y externo: la app de Mac ejecuta el `ffmpeg` que el usuario tenga instalado para convertir los WMV del juego a H.264/AAC. No se enlaza ni se distribuye. iPadOS no ejecuta ffmpeg; usa los videos ya convertidos en el Mac.

El icono de la app (`tools/icon/AppIcon.jpg`) es arte del juego y no está en Git. Sin él, `tools/build-app.sh` e `ios/build.sh` generan la app con el icono por defecto.

Python con cryptography, zstandard y pefile sólo se usó en los experimentos excluidos de Git. FFprobe identificó los codecs de los archivos locales. La aplicación final de diagnóstico no requiere Python, .NET, Homebrew en tiempo de ejecución, Wine ni FFmpeg.

NitroSharp, nipa y libnpengine son referencias estudiadas, no dependencias del ejecutable. Los logs de sus experimentos están en `.local/` y los checkouts en `.research/`, ambos fuera de Git.

El registro inicial de fuentes usa [CTFontCreateWithName](https://developer.apple.com/documentation/coretext/ctfontcreatewithname(_:_:_:)). Como Core Text puede sustituir nombres, se comprueba que el nombre PostScript resultante sea HiraginoSans-W3. Esta sustitución de MS PGothic es provisional y no promete igualdad de métricas. No se descargan fuentes.

`src/Native/Scene.cpp` contiene código de compatibilidad propio ejecutado por Squirrel. Se escribió a partir de llamadas observadas en los scripts locales. Implementa estado de escena y acciones inmediatas, sin código propietario ni bibliotecas nuevas.
