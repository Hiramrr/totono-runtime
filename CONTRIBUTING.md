# Cómo contribuir

Gracias por el interés. Este es un proyecto no oficial y sin ánimo de lucro; lee el [aviso legal del README](README.md#aviso-legal) antes de empezar.

## Regla principal: nada del juego entra en el repositorio

No subas, ni en commits ni en issues ni en pull requests:

- archivos del juego (`.npk`, `.exe`, `.dll`, parches) ni recursos extraídos de ellos;
- scripts `.nut`, desensamblados, volcados de texto del guion, nombres de escenas o diálogos;
- imágenes, audio, video o fuentes del juego, ni conversiones (PNG, WebP, MP4, WAV...);
- partidas guardadas, propias o ajenas.

El `.gitignore` es una lista de permitidos y bloquea esas extensiones, pero no lo cubre todo: revisa `git status` y `git diff --cached` antes de cada commit y no uses `git add -A` en una carpeta que también contiene el juego. Los informes de diagnóstico van en `.local/`, que Git ignora.

Los tests usan datos sintéticos generados en el propio test (paquetes NPK3, scripts Squirrel en texto, imágenes y audio de pocos bytes). Si un error sólo se reproduce con el juego, describe el script, la línea y el opcode que muestra el panel de diagnóstico, sin copiar el contenido.

## Compilar y probar

Requisitos: Mac con Apple Silicon, macOS 26 y Swift 6 (Xcode o Command Line Tools).

```bash
swift build
TOTONO_SILENT=1 swift test
```

`TOTONO_SILENT=1` evita que los tests reproduzcan sonido. Sin el juego, estos tests se omiten solos:

| Test | Qué necesita |
| --- | --- |
| `GameProbeTests.testProbe` | `script.npk` y el resto de la instalación en la carpeta del paquete |
| `SaveTests.testLocalWindowsExamplesReadOnly`, `SaveTests.testWindowsSnapshotStructure` | `TOTONO_WINDOWS_SAVES` apuntando a partidas de Windows |
| `HostTests.testAudioUsesVerifiedResourceAndNativePlayback` | reproducción real; se omite con `TOTONO_SILENT` |

La app de iPad se comprueba con `ios/build.sh` (simulador, necesita `brew install xcodegen`).

## Pull requests

- Un cambio por pull request, con su test sintético cuando sea posible.
- Las fuentes de terceros modificadas llevan un comentario al principio y una línea en [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md).
- No añadas dependencias nuevas sin indicar su licencia en ese mismo documento.
- Al enviar código aceptas que se publique bajo la licencia del repositorio ([LICENSE](LICENSE)).
