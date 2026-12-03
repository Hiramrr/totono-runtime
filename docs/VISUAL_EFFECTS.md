# Efectos visuales

El renderizador de macOS calcula los efectos del juego con Core Graphics y Core Text. No ejecuta los archivos DXBC de Direct3D. Las llamadas que antes solo guardaban parámetros ahora modifican las imágenes, y los temporizadores se pueden consultar y adelantar.

| API | Resultado |
| --- | --- |
| `setColorBalance`, `setColorHue`, `setColorSaturation`, `setColorBrightness`, `setColorLevel`, `setColorGlow` | Balance RGB, tono HSV, saturación, brillo, niveles y resplandor. El tono usa vueltas, 0.25 equivale a un cuarto del círculo. |
| `setRadialBlur`, `setDirectionalBlur` | Muestreo alrededor del centro o en la dirección indicada. |
| `setRipple`, `setRaster`, `setLens`, `setDisplacementMap`, `setDither` | Ondas, desplazamiento sinusoidal, lente, deformación con textura y tramado. |
| `scroll`, `moveVertex` | Coordenadas de textura repetidas y deformación de la imagen mediante triángulos. |
| `splitFace`, `pushSplitAction`, `beginSplitAction` | Fragmentos con distribución, semilla, retardo, velocidad, aceleración y resistencia. |
| `SQCamera` y `setCamera` | Perspectiva u ortografía, posición y giro animados, punto de mira, planos de recorte, trayectorias y fotogramas de cámara. |
| `setBlur` | Estelas de movimiento de sprites y texto, con cantidad, opacidad, intervalo y orden de dibujo. |
| `SQText` | Ruby con `#base{lectura}#`, fuente de ruby, color por carácter y por ruby, sombras, transiciones con regla, transformaciones, sacudidas y efectos de color y deformación. |
| `setSurface`, `setCopyTarget` | Texto dentro de superficies y copia del destino nombrado. |
| `SQScene.setRadialBlur` | Efecto sobre la imagen final, con duración, temporizador y escala temporal. |

`createCustomEffect` reconoce los shaders de color, ondas, lente, desenfoque y bloom que tienen un equivalente en este renderizador. `setCustomEffectParameter` recibe una constante o un arreglo de constantes. Un shader desconocido produce un error; no se acepta una operación sin dibujarla.

El formato TNF3 guarda los parámetros nativos, las acciones en curso, las imágenes y las estelas después de los callbacks del grafo Squirrel. El lector conserva compatibilidad con TNF2. Las partidas nuevas necesitan esta versión del port.

Las pruebas en `tests/VisualTests.swift` comparan píxeles, verifican temporizadores, prueban recorte y movimiento de cámara y comparan la imagen antes y después de guardar y cargar. También prueban el rechazo de estados truncados y la lectura de TNF2.

Falta comparar cuadros equivalentes con el motor de Windows. Las curvas de movimiento, la física de los fragmentos y el alcance de algunos filtros son aproximaciones. El renderizador trabaja con imágenes RGBA de 8 bits y no reproduce una cadena HDR arbitraria de Direct3D. Los filtros animados de imágenes grandes calculan píxeles en la CPU; su costo depende del tamaño y de los filtros activos.
