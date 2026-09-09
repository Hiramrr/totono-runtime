# Dependencias y procedencia

## Código incorporado

| Componente | Versión | Licencia | Uso |
| --- | --- | --- | --- |
| Squirrel | 2.2.5 | zlib, texto en `third_party/squirrel2/COPYRIGHT` | Compilar NUT fuente y ejecutar closures Squirrel |
| Zstandard | 1.5.7 | BSD, texto en `third_party/licenses/Zstandard.txt` | Descompresión NPK3, enlace estático |
| MwareStuff | commit 043e345f1534cbf9e152fb2f863063d994425089 | Unlicense | Referencia del formato y dos claves públicas de compatibilidad |
| Foundation, AppKit, CommonCrypto, Core Text | SDK de macOS | Apple SDK | Ventana, archivos, AES-CBC, SHA-256 y objetos de fuente |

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

Swift 6.2.4, Clang del SDK de macOS 26.2 y Zstandard de Homebrew en `/opt/homebrew/opt/zstd`. El `libzstd.a` instalado se compiló para macOS 26; por eso esta primera aplicación requiere macOS 26.0. No se anuncia compatibilidad con sistemas anteriores. Para reducir ese requisito habrá que recompilar Zstandard para el deployment target elegido.

Python con cryptography, zstandard y pefile sólo se usó en los experimentos excluidos de Git. FFprobe identificó los codecs de los archivos locales. La aplicación final de diagnóstico no requiere Python, .NET, Homebrew en tiempo de ejecución, Wine ni FFmpeg.

NitroSharp, nipa y libnpengine son referencias estudiadas, no dependencias del ejecutable. Los logs de sus experimentos están en `.local/` y los checkouts en `.research/`, ambos fuera de Git.

El registro inicial de fuentes usa [CTFontCreateWithName](https://developer.apple.com/documentation/coretext/ctfontcreatewithname(_:_:_:)). Como Core Text puede sustituir nombres, se comprueba que el nombre PostScript resultante sea HiraginoSans-W3. Esta sustitución de MS PGothic es provisional y no promete igualdad de métricas. No se descargan fuentes.

`src/Native/Scene.cpp` contiene código de compatibilidad propio ejecutado por Squirrel. Se escribió a partir de llamadas observadas en los scripts locales. Implementa estado de escena y acciones inmediatas, sin código propietario ni bibliotecas nuevas.
