# Schnusky Depth Engine

Filtro de OBS que calcula mapas de profundidad para los shaders que siguen el
[Depth Contract v1](../schnusky-depth/DEPTH_CONTRACT.md).

Ponlo en una fuente de imagen con el filtro **Profundidad automática**. Cuando cambia la foto busca
el mapa en este orden:

1. `<foto>.depth.png` junto a la foto (el mapa manual siempre gana)
2. la caché: `plugin_config/schnusky-depth-engine/schnusky-depth/v1/<clave>.depth.png`
3. el modelo Depth Anything V2 Small (ONNX), en segundo plano, que guarda el resultado en la caché

Después llena `depth_map` y `depth_size` en los filtros de shader de esa fuente que usan el contrato.

## Modelo

`depth-anything-v2-small.onnx` (onnx-community, Apache-2.0) va en
`plugin_config/schnusky-depth-engine/models/`, o se elige otro en las propiedades del filtro.

## ONNX Runtime

Usa ONNX Runtime (MIT) solo CPU, cargado en tiempo de ejecución desde
`schnusky-onnxruntime.dll` junto al plugin. El nombre propio evita chocar con el `onnxruntime.dll`
que traen otros plugins. Para compilar:

```
cmake --preset windows-x64 -DONNXRUNTIME_DLL=<ruta a onnxruntime.dll>
cmake --build --preset windows-x64 --config RelWithDebInfo
```

Por ahora solo Windows; en Linux y macOS el filtro avisa que no está disponible.
