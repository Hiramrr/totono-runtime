# Seguridad

El runtime lee archivos que aporta el usuario (paquetes NPK3, scripts Squirrel compilados y partidas guardadas). Un fallo que permita salir de la carpeta del juego o de la de guardado, ejecutar código nativo o corromper memoria a partir de esos archivos es un problema de seguridad.

## Cómo informar

No abras un issue público. Usa el formulario privado de GitHub: pestaña **Security → Report a vulnerability** de este repositorio.

Incluye la versión (commit), el sistema (macOS o iPadOS), los pasos para reproducirlo y, si puedes, un archivo de prueba **sintético**. No adjuntes archivos ni partidas del juego original.

## Alcance

Sólo se mantiene la rama `master`. Las apps compiladas con `tools/build-app.sh` llevan firma ad hoc y no están notarizadas; no se publican binarios oficiales.
