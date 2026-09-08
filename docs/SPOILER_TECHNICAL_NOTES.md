# Notas técnicas de estado persistente

Este documento reserva el lugar para compatibilidad narrativa sensible. No se ha demostrado todavía el comportamiento completo del estado persistente. No se incluyen textos de la historia.

Hechos observados en la instalación y sus scripts:

- `setting.ini` indica `<APPDATA>/Nitroplus/totono/1.00`.
- El framework distingue `reset`, `reload` y `requestReset`. Esos nombres no demuestran que deban borrar los mismos datos.
- El arranque real requiere `SQApp` desde el constructor de `CApp.nut`. Es una dependencia nativa, no otra escena.
- La copia tiene un parche que sustituye recursos y un script de extras en texto fuente. La prioridad del parche se implementó y se probó con datos sintéticos; falta contrastar toda su semántica con el motor original.

No se escriben saves, flags ni estado narrativo. La aplicación no toca los guardados del usuario. No existe una implementación temporal que simule guardados exitosos.

Próxima investigación: identificar los métodos usados sobre `SQApp`, sus objetos de archivo y las llamadas de guardado. Después separar estado de escena, configuración y persistencia entre procesos. Las rutas virtuales de Windows deben mapearse bajo Application Support sin permitir salir de esa raíz.

Tests pendientes antes de declarar compatibilidad: cerrar y abrir el proceso, reiniciar la VM, nueva partida, cargar un save anterior conservando estado persistente posterior, escrituras interrumpidas y cambios del menú por flags. Cada expectativa necesita evidencia en scripts o ejecución de referencia. Estos tests todavía no existen.
