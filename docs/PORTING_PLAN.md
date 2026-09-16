# Port de Totono a macOS ARM64

## Decisión basada en la instalación local

Análisis iniciado el 2026-09-05, actualizado el 2026-09-08. La carpeta inicial no tenía repositorio Git ni código del port. Contiene una edición Windows de Totono con Mware y NPK3, además de un parche español identificado por `setting.ini`. No es la edición N2System/NPA que presupone el planteamiento inicial. Se preservan los originales en su ubicación. El repositorio usa una lista de rutas permitidas y excluye recursos propietarios y resultados locales.

La elección inicial es D, una aplicación nativa pequeña con la VM abierta Squirrel y una capa de compatibilidad Mware específica. A y B se estudiaron primero. NitroSharp interpreta NsScript, mientras que estos scripts son closures serializadas Squirrel dentro de SCRP. Adaptar su VM no resolvería este cambio de lenguaje. Su arquitectura de entidades y temporización puede orientar decisiones posteriores, pero no se incorpora código de NitroSharp por ahora.

## Experimentos reproducidos

- NitroSharp `e3869842bb5bdd5ed95344027297620cd54454a6`, rama `rebuild`, sin cambios: `dotnet build NitroSharp.slnx` termina con 0 errores y 184 advertencias en .NET 10.0.107 ARM64. El README todavía menciona .NET 7 y un nombre antiguo de solución.
- Arranque sin cambios: `FileLoadException`, arquitectura del assembly incompatible. `Game.csproj` fija `PlatformTarget=x64` y parámetros AOT `avx2,aes`.
- Rebuild con `-p:PlatformTarget=ARM64`, sin editar fuentes: 0 errores y 25 advertencias. El arranque desde su directorio de salida falla al intentar cargar `d3d11.dll`, porque el backend configurado es Direct3D11. Log: `.local/nitrosharp-arm64-run3.log`.
- Los paquetes nativos incluidos tienen FFmpeg sólo para Windows x64 y FreeType/OpenAL para macOS x64. Hay resolución de bibliotecas macOS y ventana SDL3/Cocoa en las fuentes; eso no demuestra ejecución ARM64. Faltan validar Metal, shaders y ABI multimedia.
- nipa `248ba4b1706ca033e9b60be15273b7eaad478398` soporta Totono NPA. Usa Win32 y zlib. No lee NPK3 ni interpreta scripts. Su identificador Totono no significa compatibilidad con esta edición.
- MwareStuff `043e345f1534cbf9e152fb2f863063d994425089` documenta NPK2/3 y ofrece herramientas de traducción NUT. Se reutiliza el conocimiento del formato y las claves públicas de compatibilidad. No se ejecutan sus hooks ni inyectores Windows.
- Reconocimiento final del índice efectivo: 1,458 closures SCRP y un NUT fuente. El parser recorre todos sin errores y compila el NUT fuente para incluirlo en el inventario. Hay 57 valores de opcode distintos. Uno es `0x3D`, ausente en Squirrel 2.2.5. Las llamadas estáticas no deben confundirse con APIs nativas.

Los logs completos permanecen en `.local/`, fuera de Git. No se ejecutó ni descompiló código del EXE original.

## Arquitectura original y formatos

`totono_en.exe` y `Mware.dll` son PE32 i386. Imports de Mware incluyen D3D11, X3DAudio, XAPOFX, XInput, Media Foundation, WinMM, Win32 y libvorbisfile. `dxgi.dll` es una DLL .NET auxiliar. Nada de ello debe cargarse en macOS.

| Paquete | Entradas | Contenido observado |
| --- | ---: | --- |
| cg-001.npk | 5,194 | 5,191 PNG, 2 JPG y una entrada sin extensión |
| dx.npk | 14 | WMV3 y audio WMAv2, verificados en los 14 archivos |
| font.npk | 5 | 3 OTF y 2 TTF |
| script.npk | 1,459 | NUT |
| sound.npk | 379 | Ogg |
| system.npk | 342 | configuración INI y 341 shaders DXBC |
| voice.npk | 7,765 | Ogg |
| patch/_base.npk | 2,131 | 704 PNG, 1,426 Ogg, 1 NUT |

NPK3 tiene cabecera de 32 bytes, IV de 16 bytes, cantidad de entradas y longitud del índice cifrado. AES-256-CBC con padding PKCS7 protege índice y segmentos independientes. Cada entrada tiene ruta UTF-8, tamaño, SHA-256 y segmentos con offset de 64 bits, tamaño cifrado, tamaño comprimido y tamaño descomprimido. Zstandard comprime los segmentos cuando el tamaño almacenado es menor. Leer bajo demanda, validar límites y hash, sin extracción masiva.

SCRP contiene bytecode Squirrel, con tag FAFA y cabecera SQIR. El perfil observado usa enteros serializados de 32 bits. No confundir ancho de datos con arquitectura del ejecutable macOS. Hay tablas de literales, funciones, instrucciones, líneas y un bloque adicional que requiere estudio. La carga de main.nut se confirmó con Squirrel 2.2.5 ARM64 después de ampliar campos serializados a 64 bits. `0x3D` y la semántica de enteros Mware siguen pendientes. El bloque SCRP posterior al bytecode contiene constantes y ya se interpreta. La continuación del 8 de septiembre describe el formato y la comprobación.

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
- [Squirrel](https://www.squirrel-lang.org/), 2.2.5 bajo licencia zlib. La VM 3.x actual no es compatible con este perfil.
- [libnpengine](https://github.com/FGRE/libnpengine), LGPL-3.0. Evaluación de alcance, sin integración.

No se descargan recursos del juego. Todo recurso analizado procede de esta instalación local. La implementación se basa en formatos, código abierto y llamadas observadas en scripts. No es un proceso clean-room formal con equipos separados.

## Resultado ejecutable de esta etapa

La aplicación `dist/YOU and ME and HER.app` contiene un ejecutable ARM64 nativo. Lee paquetes sin extracción masiva, carga `main.nut` en Squirrel y muestra un recurso de interfaz verificado del parche mediante AppKit. La imagen es una previsualización de diagnóstico. No se ha alcanzado el Milestone 1.

La prueba de la etapa anterior ejecutó `main.nut`, importó N2Framework y llegó a `CApp.nut`. Falla en `SQApp`, línea 21 del constructor, invocado desde la línea 677. La pila también señala N2Framework.init, línea 34, y main.nut, línea 73. Este resultado sustituye el bloqueo anterior en Import. No se registran clases vacías ni retornos falsos para avanzar.

El estudio posterior de CApp y el registro inicial de fuentes se completaron en la continuación descrita abajo. La carga de Import en tabla raíz es el caso observado y probado; no cubre aún imports con otro entorno ni caché de módulos.

Audio: muestras de sound.npk y voice.npk identificadas como Vorbis. Video: los 14 WMV usan WMV3 y WMAv2. No se ha probado AVFoundation ni integrado reproducción. FFmpeg ARM64 es un candidato para esos codecs, no una dependencia ya resuelta.

Los tests son sintéticos y no contienen recursos propietarios. Validar el índice y los scripts no equivale a validar todo el contenido ni a demostrar que se puede completar el juego. Saves, estado narrativo, menús, audio y video quedan sin implementar.

## Integridad de los gráficos y verificación final

La comprobación completa del índice efectivo leyó 15,158 recursos, incluidas las sustituciones del parche. Pasaron 10,697 y fallaron 4,461. Todos los fallidos detectados tienen firma RIFF/WEBP, aunque sus nombres terminan en PNG, y sus hashes no coinciden con el índice. Este resultado explica el primer fallo de imagen en la interfaz. La extensión del nombre no basta para identificar su codec.

El lector conserva el rechazo SHA-256. La ventana muestra el aviso y usa un recurso de interfaz del parche que sí pasa el hash. No corrige ni recifra el paquete local. Antes de usar los gráficos transformados en juego hay que establecer su procedencia y un perfil de validación correcto, o recuperar el paquete intacto de la copia legítima.

Validación final: 20 tests sintéticos aprobados, build Release sin warnings, firma ad hoc verificada, `file` confirma Mach-O arm64 y `otool -L` sólo muestra bibliotecas del sistema macOS. Zstandard y Squirrel están enlazados estáticamente. Se probó la selección de carpeta, la visualización de un recurso con hash válido, el botón de arranque, el panel desplazable con la pila de error y el cierre de la aplicación. El proceso terminó al cerrar.

Milestone 1 no alcanzado: no hay ejecución de diálogos ni clic para avanzar la historia. Milestones 2 y 3 tampoco están alcanzados. La base nativa y los diagnósticos son reproducibles; los bloqueos concretos son SQApp, opcode 0x3D, discrepancia de gráficos y los subsistemas aún no implementados.

## Continuación del 8 de septiembre de 2026

El arranque supera ahora el constructor completo de CApp y llega a CScene.nut, línea 14, donde falta SQScene. La pila incluye CScene.nut, línea 819, N2Framework.init, línea 35, y main.nut, línea 73. El Milestone 1 sigue pendiente.

El diagnóstico `disassemble GAME VIRTUAL_PATH` muestra las instrucciones originales, sus operandos, líneas y offsets. Se estudió el flujo de CApp, CFont, N2Framework, ConstantValue y CScene. Los listados quedan en `.local/`, fuera de Git.

Tras implementar el constructor de SQApp apareció un fallo en DEFAULT_FONT_NAME. El valor estaba en el bloque SCRP ignorado por el lector anterior. Su estructura observada es un contador UInt32 seguido de entradas con longitud UInt16 del nombre, nombre UTF-8 terminado en cero, tipo Squirrel UInt32 y valor. Los valores observados son Int32, Float32 o cadenas con longitud UInt32 y terminador cero. Las longitudes incluyen el terminador. Se rechazan truncamientos, nombres duplicados, tipos desconocidos y bytes sobrantes.

Se encontraron 546 constantes en los 1,459 scripts efectivos. Los nombres y valores permanecen en los paquetes originales. El lector genera en memoria una closure inicializadora con cadenas escapadas byte a byte y la ejecuta en la tabla raíz antes de la closure del recurso, también en Import. Esta ubicación y orden permiten el arranque observado; no demuestran aún equivalencia del alcance de constantes ni de imports con otro entorno. El listado de opcodes conserva sólo las instrucciones del juego.

SQApp tiene una instancia con registro propio de fuentes y libera los objetos Core Text al destruirla. loadSystemFont admite el perfil observado de inicio, tamaño positivo, peso 400, charset 10, escritura horizontal y antialias activado. Registra texto y ruby con HiraginoSans-W3 como sustituto explícito de la fuente Windows. Se rechazan otros perfiles. La sustitución no reproduce las métricas de MS PGothic y aún no existe renderizado de diálogo que consuma ese registro.

CApp.update consulta getFrameSpeed y gestiona el cierre mediante el gestor de scripts. CScene necesita SQScene y tres SQAction1D para escalas temporales. El siguiente trabajo requiere definir actualización por frame, propiedad de escenas y acciones antes de conectar esas clases con AppKit. No basta con registrar constructores vacíos.

Validación de esta continuación: 24 tests sintéticos aprobados, inventario completo de scripts sin errores, build Release ARM64 sin warnings y firma ad hoc verificada. El ejecutable enlaza sólo bibliotecas del sistema, ahora también Core Text. Los logs están en `.local/tests-continuation.log`, `.local/build-continuation.log`, `.local/scripts-with-constants.json` y `.local/boot-with-constants.log`. La prueba de arranque termina con código 1 ante SQScene, como corresponde a una API pendiente. No se modificaron los recursos originales ni se relajó SHA-256. La discrepancia WebP sigue pendiente.

## Estado posterior a escenas y carga de módulos

La aplicación supera ahora CScene y llega a `sys_val_product.nut`, línea 274. Se detiene en la llamada a `SQApp.defineSoundGroup`, desde CApp.nut, línea 549. El arranque sigue incompleto y el Milestone 1 no está alcanzado.

Cambios comprobados:

- SQScene conserva habilitación y escalas de tiempo de escena, efectos y luces. Son datos de compatibilidad, todavía sin consumidor gráfico.
- SQAction1D admite setAction con duración y tempo cero, toma el valor de destino y queda inactiva. Sus getters de tiempo devuelven cero porque no admite acciones temporizadas. Rechaza duraciones o tempos no implementados antes de cambiar el estado. Se comprueban valores finitos y escalas no negativas. Esto cubre las tres acciones creadas por CScene durante el arranque, sin simular una animación.
- IncludeFile ejecuta el recurso en la tabla raíz mediante el mismo lector verificado de Import. N2Framework.include consume una lista de rutas y los archivos incluidos añaden miembros a CCommand. El recorrido observado requiere esa tabla raíz. Caché y otros entornos siguen sin verificar.
- La VM lanza una excepción al ejecutar un opcode desconocido. El error incluye operandos y offset en bytes dentro de la función, además de la pila con fuente y línea. El lector ya no rechaza una closure completa porque una función no llamada contenga 0x3D. La implementación anterior de la VM carecía de default en ese switch; ahora no puede pasar por una instrucción desconocida sin error.
- La prueba de diagnóstico detecta suspensión y devuelve error explicando que aún falta conservar la VM entre frames. No confunde suspensión con terminación.

Se examinó 0x3D en CNutStateButton. Aparece dentro de concatenaciones, pero eso no basta para demostrar si convierte, copia o realiza otra operación. No se implementó una hipótesis como comportamiento confirmado. La búsqueda pública y las fuentes locales de MwareStuff no resolvieron su semántica.

Validación: 28 tests sintéticos aprobados. Cubren acciones inmediatas, aislamiento del estado, rechazo de entradas no admitidas, carga de funciones desconocidas sin llamarlas, fallo al ejecutarlas, IncludeFile y suspensión. Build Release ARM64 y firma ad hoc verificados. Logs en `.local/tests-scene.log`, `.local/build-scene.log` y `.local/boot-scene.log`.

El siguiente tramo del arranque pide definir grupos de sonido. Antes de dar por implementado ese método hay que estudiar qué devuelve y cómo se relaciona con volumen, reproducción y configuración. Siguen pendientes el scheduler, gráficos, audio, guardados y los recursos WebP cuyo hash no coincide.

## Continuación con VM persistente

El framework completa su inicialización y main.nut se suspende de forma normal. La misma VM puede reanudarse. El segundo paso ejecuta el script de arranque hasta boot.nut, línea 70, donde CreateProcess necesita SQProcess. La pila ahora conserva CNutProcess.nut, línea 11, CNutManager.nut, línea 99, CCommand.nut, línea 1145, boot.nut, línea 70, y CScript.run, línea 34. No se ha alcanzado el Milestone 1.

SQApp.defineSoundGroup registra nombres en un conjunto propio de la instancia. Rechaza nombres vacíos, NUL y tamaños excesivos; limita a 128 grupos distintos y permite volver a registrar uno existente. El recorrido observado no utiliza su retorno. No se implementó un identificador de retorno hipotético ni reproducción o volumen. Los grupos aún no están conectados a un mezclador.

TNSession y ScriptSession conservan VM, variables, closures, fuentes y contexto de lectura hasta su cierre. Cada step ejecuta hasta suspensión, fallo o terminación. Una sesión fallida no vuelve a ejecutarse; una terminada no reinicia el script. La interfaz puede iniciar una prueba nueva y reanudarla con un botón separado. Cambiar de carpeta descarta la sesión. El CLI `--boot-steps GAME COUNT` hace lo mismo con un máximo de pasos y no anuncia finalización si sólo agota el límite. Un paso no representa una duración real, ni ejecuta un scheduler de audio o gráficos.

Al probar la reanudación se detectó que los subhilos de Squirrel no heredaban el puntero al contexto usado por los callbacks del port. Se corrigió su herencia y se activó el informe de errores antes de desmontar la pila del subhilo. Los tests ejercitan Import, IncludeFile y GetScreenWidth dentro de un subhilo antes y después de suspend. El contexto vive hasta después del cierre de la VM.

Validación: 32 tests sintéticos aprobados; build Release ARM64 sin warnings, firma ad hoc verificada y dependencias del sistema. Prueba visual de inicio, habilitación de Reanudar, continuación hasta SQProcess, deshabilitación tras error y cierre con salida 0. No se modificaron recursos originales. Logs en `.local/tests-session.log`, `.local/build-session.log` y `.local/boot-session.log`.

Se estudió CNutProcess. El gestor de scripts ya implementa buena parte de start, stop, pause y resume mediante subhilos. SQProcess también aparece a través de getSQClass, por lo que falta estudiar los métodos heredados de CNutBase antes de definir su representación nativa. No se registró una clase vacía para pasar el constructor. Siguen pendientes el reloj de frames, los consumidores gráficos y de audio, y los hashes de los recursos WebP.


### Continuación del arranque y funciones de plataforma

SQProcess conserva identidad y flags setLock/setDisused utilizados por CNutBase. SQAction1D añade el factor setPower/getPower y conserva getNowNoPower sin escalar. La temporización de acciones sigue pendiente.

SQApp expone milisegundos monotónicos, el ProductName observado en VERSIONINFO del ejecutable local y un título de ventana por sesión. AppKit aplica el título tras cada paso, también cuando aparece un error. GetSavePathRoot devuelve Application Support/Totono/Save, sin crear archivos. Los tests pueden elegir una raíz temporal.

El arranque completa InitGlobalVars y se detiene en SQFile, llamado desde CheckGlobalVars en sys_function.nut, línea 275, y boot.nut, línea 94. Ese flujo lee common/val.npf y admite variantes de apertura. Hay que estudiar el formato antes de implementar persistencia. No se devuelve éxito ficticio ni se sustituye la partida por valores vacíos.

34 tests pasan. La prueba adicional comprueba reloj entre suspensiones, título, aislamiento de flags y potencia de acciones. Los registros de esta etapa quedan en .local/tests-platform.log, .local/build-platform.log y .local/boot-platform.log. El Milestone 1 continúa pendiente.


### Archivos, audio y gráficos transformados

SQFile permite lectura de archivos planos bajo la raíz elegida por el host. Usa openat con O_NOFOLLOW en cada componente relativo, verifica archivo regular y límite de 64 MiB. Las lecturas numéricas y seeks comprueban límites. Un archivo ausente devuelve error de apertura; permisos, rutas inseguras y formatos codificados existentes lanzan una excepción. La escritura aún no está implementada.

SQSound usa AVAudioPlayer para decodificar recursos leídos con el mismo control de integridad del VFS. Una prueba con el Ogg local ttb01 produjo duración 83.478 segundos. Las pruebas sintéticas verifican reproducción silenciosa, pausa, reanudación, parada, volumen, panorama y bucle entre dos puntos. Los puntos observados se interpretan en milisegundos. El bucle por temporizador depende del run loop y puede producir discontinuidades; requiere reemplazo por programación de buffers PCM para precisión de muestra. La escala temporal y tipo se conservan, pero no hay interpolaciones temporizadas ni mezclador por categoría.

Las fuentes de setting.ini se cargan con CTFontManagerCreateFontDescriptorsFromData sin instalarlas en el sistema. El archivo determina la cara y peso real. Se conserva noAA para el futuro renderizador. No se simulan variantes de peso no presentes en la fuente.

Se añadió una opción explícita para la instalación transformada. Sólo acepta WebP íntegramente decodificable, con cabecera RIFF y tamaño coherentes, dentro de media/cg en cg-001.npk y extensión PNG o JPG. La verificación original sigue activa por defecto. 4,459 imágenes pasaron la primera exploración; otras dos con extensión JPG pasaron la comprobación ampliada. No implica coincidencia con los hashes originales.

El arranque ahora llega a SQSprite durante CreateColorSP en SystemInit. La renderización, controles, opcode 0x3D, guardados completos y reproducción de historia siguen pendientes. No se ha alcanzado el Milestone 1. Registros en .local/tests-host.log, .local/build-host-release.log, .local/boot-font.log y .local/webp-*.json.

### Continuación con AppKit, sprites y texto

La app dentro de `dist` carga automáticamente los NPK de la carpeta superior. Sólo abre el selector si no encuentra `script.npk` y `cg-001.npk`. La prueba visual confirmó el arranque sin argumentos y sin panel.

El host dibuja imágenes y colores con Core Graphics, texto básico con Core Text y audio con AVAudioPlayer. AppKit corrige la orientación del fotograma antes de mostrarlo. Las pulsaciones que empiezan y terminan entre dos frames conservan sus estados de bajada y subida.

Los imports relativos se resuelven bajo `media/script` cuando no existe una coincidencia exacta. Esto permite cargar `lang/en/z1111.nut`. El arranque supera también la configuración de escritura, el fade de texto, la rueda inactiva, `clearFontCache` y `RandomI` inclusivo.

La ejecución llega a la escena posterior a `z1111.nut`, mantiene 20 sprites y no lanza otra excepción, pero el fotograma queda negro. El siguiente trabajo es localizar la operación visual que oculta esos sprites. No conviene añadir más métodos nativos hasta resolver ese render. Pasan 43 tests sintéticos y el build Release ARM64 conserva firma ad hoc válida.
