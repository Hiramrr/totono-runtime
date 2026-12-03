# Snapshot de guardado Mware (`frames.npf`)

> **Nota (octubre de 2026):** el port ya guarda y carga partidas con un formato propio (`TNF3`, con lectura de `TNF2`, en `GraphSnapshot.cpp`). Este documento describe el formato de las partidas de **Windows**, que el port solo inspecciona; los apartados «pendiente» y «abierto» se refieren a importar esas partidas, no al guardado del port.

Estado verificado contra partidas reales de Windows (`0001`, `0070`,
slots de ~3.5/2.3 MiB en disco, 16/10 MiB decodificados). Todo lo marcado
✓ está fijado por `SaveTests.testWindowsSnapshotStructure` (inventario
exacto por fichero + recorrido estructural + censo de cola). Lo marcado (→) es el
siguiente paso, con su evidencia.

## Contenedores

- `info.npf`, `val.npf`, `frames.npf`: contenedor `MWCF` ✓
  (`MWCF\0` + u32 total + bloques `BLCK\0` + u32 packed + u32 unpacked +
  zstd). Lectura y **escritura** implementadas (`File.cpp`,
  `tn_zstd_compress`); el test escribe MWCF y lo relee.
- `thum.npf`: PNG plano (vía `tn_open_save_write`, sin MWCF). ✓
- `val.npf` decodificado: `NPFS\0` + entradas `key\0 + u32 tipo +
  payload` (1 = string NUL, 3 = int32). ✓ (lectura del juego intacta)
- `frames.npf` decodificado: tabla `WriteSaveDataTable`
  (`{Version="1.00", backlog=array}`) + snapshot desde `ROOT\0`. ✓
  Códigos de `WriteSaveDataTable/Array` (de `savenutfunction.nut`):
  claves 0/2; valores 0=int, 1=float, 2=string NUL, 3=tabla, 4=array,
  5=bool, 6=Vec3, 7=Vec2, 8=null, recursivos. ✓

## Snapshot: gramática verificada ✓

Tags (20, de `.rdata` de `totono_en.exe`, 4 chars + 4 NULs):
`INSI INRE STRI TABL TABI ARRY NTCI CLSI INST WEKI FUNC FNCI CLOS CLOI
THRD THRI ROOT INSC REFT INSR`.

- Cabecera: `ROOT u32a u32b INSC`. `u32b` = nº instancias
  (0001: 1031, 0070: 341) = nº registros INSI/INST/INRE. `u32a` =
  capacidad de nodos de la tabla raíz (27475/25399).
- Nodos de valor entre registros: u32 `OT_` completos de Squirrel
  (`OT_STRING=0x08000010`, `OT_TABLE=0x0A000020`,
  `OT_ARRAY=0x08000040`, `OT_CLASS=0x08004000`,
  `OT_INSTANCE=0x0A008000`, `OT_CLOSURE=0x08000100`,
  `OT_FUNCPROTO=0x08002000`, ...). Cada nodo OT precede al registro
  que tipa (probado en costuras STRI→FNCI, CLSI→TABI, TABI→REFT,
  INSI→siguiente).
- `STRI`: tag + u32 id + u32 len + bytes, SIN NUL. Ids crecen con el
  tamaño serializado.
- `FNCI`: 45B fijos (tag + id + 8 campos de `SQFunctionProto`:
  `[0x5c]ninstructions [0x34]nliterals [0x3c]nparameters [0x44]nfunctions
  [0x4c]nouters [0x2c]nlineinfos [0x24]nlocalinfos [0x54]ndefparams +
  u32 final). Mapeado a `third_party/squirrel2/squirrel/sqfuncproto.h`.
- `TABI`: 13B (tag + id + u32 índice de nodo).
- `CLOI`: 21B (tag + id + u32 + `OT_FUNCPROTO` + id de proto).
- `NTCI` = índice de native closure: compacto 17B u otra variante con
  string inline (`OT_STRING` + len + bytes, SIN NUL) con el nombre del
  nativo (p. ej. `SetClearTrue`, también registrado en este port).
- `CLSI`: id + `OT_STRING` + len + bytes SIN NUL.
- `THRI`: 17B. `WEKI`: 25B.
- `INSI` (1031/341, inventario completo de objetos vivos del juego en
  el test: scripts, sonidos bgm, sprites del menú de guardado...):
  tag + id + clase\0 + payload + OT(sig. registro):
  `CScript` + ruta\0; `CNutBase` + subclase\0 + nombre\0;
  `CWatcher` + subtipo\0; `CApp` + tabla `WriteSaveDataTable` (4 listas);
  resto (CFont/CScene/CCommand*/managers/Unknown) solo clase.
  Refleja `InstanceRecreateSaveCallback` 1:1.
- `INRE`: tag + u32 rid + (vacío | u32 nf + nf entradas `WriteSaveData`)
  + cuerpo nativo opcional + u32 orden de creación. Vacío omite nf (secciones de 13B: 703 en
  0001, 248 en 0070). El fichero termina con centinela `INRE`+rid de
  9B. `nf` observado ∈ {2,8,12,20,35} según clase.
- `INSR`: tag + id, abre la región de estado.
- `REFT`: tag desnudo (sin id), un `OT_STRING` por cada `STRI` anterior
  (9735/9172) y un `OT_FUNCPROTO` que abre el primer `FUNC`. El primer
  `FUNC` empieza en 790786/683183, relativo al inicio del snapshot.
- `FUNC`: un registro por cada `FNCI` previo (3952/3887), en el mismo
  orden. `FNCI` da las ocho cantidades de instrucciones, literales,
  parámetros, funciones, variables externas, líneas, variables locales
  y parámetros por defecto. El cuerpo guarda nombre de origen y función,
  longitud de instrucciones, instrucciones, SHA-256 de esas instrucciones,
  tamaño de pila y dos palabras de flags; luego variables locales,
  líneas, otra copia de instrucciones, literales, parámetros, funciones,
  variables externas y parámetros por defecto. La codificación de cada
  valor es `u32 presencia + OT + (u32 dato/ref si aplica)`. Se verificó
  SHA-256 y la alineación de los 3952/3887 cuerpos en ambas partidas.
- `INST`: id + nº de campos + pares `(longitud + nombre, valor VM)`.
  El walk recorre los 1031/341 registros completos.
- `CLOS`: id + valor de entorno + nº de variables externas y sus valores
  + nº de parámetros por defecto y sus valores.
- `ARRY`: id + nº de elementos + valores VM.
- `TABL`: id + nº de pares + claves/valores VM + valor de delegado.
  Un valor VM sin referencia usa presencia 0; -1 marca una referencia
  sin resolver. El tipo crudo `0x800` no lleva dato adicional.
- El id de `STRI`, `FUNC`, `INST` y `THRD` señala el final del cuerpo,
  en offset absoluto del `frames.npf` decodificado. El lector infiere el
  offset base a partir del primer `STRI` y comprueba el final de cada
  `THRD` sin interpretar sus datos internos.
- El id de `INRE` señala la palabra del orden de creación; el último
  `INRE` es un centinela de 9 bytes cuyo id equivale al tamaño total del
  `frames.npf` decodificado.
  El recorrido llega al final de ambos snapshots, pero salta el interior
  del cuerpo nativo.

## Cuerpos nativos de `INRE`

El tramo posterior a `WriteSaveDataTable` aparece solo en registros
`CNutBase`, alineado a cuatro bytes. El lector enlaza cada `INRE` con el
`INSI` de la misma posición y cuenta 215 cuerpos (4,771,660 bytes) en
`0001` y 33 (2,371,272 bytes) en `0070`.

En `0001` hay 206 cuerpos de 48 bytes, cinco de 1,084, uno de 40,
uno de 37,624 y dos de 2,359,344. En `0070` hay 26 de 48, tres de
1,084, dos de 40, uno de 7,348 y uno de 2,359,344. Los grandes
pertenecen a `CNutText` y `CNutSprite` (por ejemplo,
`DIALOG/GAME_SCREEN`). Los primeros tres u32 de los 248 cuerpos son,
respectivamente, el offset absoluto del byte 12 del cuerpo, el offset
absoluto del byte 4 y cero. El lector comprueba esa cabecera. Aún falta
determinar qué otros campos son referencias a instancias y cómo
reconstruirlos.

## Interior de `THRD`

El writer de Windows (`totono_en.exe`, VA `0x477160`) escribe una lista
de valores con referencias, el tamaño y base de la pila, los indicadores
de suspensión, la tabla raíz, los marcos de llamada y los valores de la
pila. Cada marco ocupa 0x30 bytes en memoria y escribe sus campos
escalares, un índice de instrucción y la clausura por el writer de valores
compartido. Los cuerpos acaban con valores nulos de tipo
`OT_NULL=0x01000001`.

El censo de los 15 `THRD` de `0001` y los 9 de `0070` confirma registros
anidados `STRI`, `FNCI`, `FUNC`, `CLOI`, `CLOS`, `TABI`, `TABL` y `NTCI`.
Por ejemplo, el hilo de 20,971 bytes de `0001` contiene dos `FNCI`, dos
`FUNC`, tres `CLOI` y tres `CLOS`. Su id apunta al final del cuerpo, pero
el lector todavía no recorre los campos ni enlaza esas referencias.

## Prueba de restauración pendiente

`CLEAN` solo confirma que el inspector llega al final del archivo. No
demuestra que una VM pueda reanudar la partida. El criterio para habilitar
`SerializeRootTable` y `DeserializeRootTable` es este:

`GraphSnapshot.cpp` ya pasa una prueba entre dos VMs para primitivas,
tablas, arrays, ciclos, referencias compartidas y débiles, closures con capturas,
clases e instancias puras de Squirrel, e hilos suspendidos. La prueba reanuda
un hilo simple, otro dentro de `try` y otro con dos marcos de llamada. También
llama un método de una instancia restaurada y comprueba la identidad compartida.
El formato propio `TNG4` rechaza clases e instancias con estado nativo. Una
prueba adicional de `TNG5` enlaza una clase registrada en la VM de destino y
una instancia nativa recreada, y rechaza la restauración si falta esa instancia.
Todavía no guarda el cuerpo nativo, invoca los callbacks del juego ni participa
en `frames.npf`.
La tabla raíz de un hilo se enlaza a la tabla raíz de la VM de destino;
su contenido no se copia con el hilo.

1. Ampliar el roundtrip sintético al estado nativo y a los callbacks de
   recreación. Comprobar identidad y ausencia de referencias sin resolver.
2. En un punto estable de una partida real, guardar y registrar una huella
   semántica: variables de guion, estado narrativo, número y tipos de
   instancias, relaciones entre instancias y estado de los hilos.
3. Destruir la VM original. Crear otra con los mismos scripts y recursos,
   cargar la ranura y comparar la huella. Contar las llamadas a los
   callbacks de recreación y restauración, y comprobar que todas las
   referencias queden resueltas.
4. Preparar una VM de control independiente con las mismas entradas hasta
   el punto de guardado. Aplicar a esa VM y a la restaurada la misma
   secuencia corta de entradas y tiempos de frame. Comparar de nuevo las
   huellas y la ruta narrativa alcanzada.
5. Cargar `0001` y `0070` de Windows en VMs nuevas como casos de referencia.
   Comparar el estado restaurado y su continuación; no exigir igualdad
   byte a byte al reescribir `frames.npf`.

La prueba debe usar una ranura temporal. Solo después de pasarla se puede
quitar el bloqueo de guardado y reemplazar una ranura existente de forma
transaccional.

## Abierto (→)

1. Cuerpos nativos dentro de `INRE`: interpretar los formatos de
   `CNutBase`, `CNutText` y `CNutSprite`, e identificar y enlazar sus
   referencias a `INST`. Los bloques de sprite son demasiado grandes
   para tratarlos como una simple lista de ids.
2. Cuerpo `THRD`: el recorrido comprueba su final mediante el id, pero
   salta el interior. Incluye valores y registros anidados de funciones,
   clausuras y tablas, además de la pila y los marcos de llamada.
3. Mapa de writers (totono_en.exe, primer ref de cada par = writer):
   INSI 0x732e6, INRE 0x736e1, STRI 0x73b20, TABL 0x73e1c,
   TABI 0x743b0, ARRY 0x7470f, NTCI 0x74a60, CLSI 0x74de0,
   INST 0x75170, WEKI 0x75480, FUNC 0x75e6f, FNCI 0x76740,
   CLOS 0x76b37, CLOI 0x76eb0, THRD 0x771a3, THRI 0x78470,
   ROOT/INSC/REFT/INSR driver 0x479430. Value-writer compartido pasa
   por 0x478750/0x4789c0/0x479090.
4. Walker de escritura: con (1)-(2) cerrados, implementar sobre
   `third_party/squirrel2` (acceso a internos de `SQVM`: hilos, pilas,
   closures por (script, índice), tablas/arrays/instancias con dedup,
   callbacks `InstanceRecreate/ResetSave` del juego para estado
   nativo, `CreateReferenceTable` —ya con registro real en
   `Native.cpp`— para los u32 de orden). Mantener `Serialize/`
   `DeserializeRootTable` lanzando hasta el roundtrip completo para no
   escribir saves corruptos.
