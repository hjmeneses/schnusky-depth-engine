# Schnusky Depth Engine

**SchnuskySoft — Independent Software Lab**

*English below.*

Filtro nativo para OBS Studio que calcula el **mapa de profundidad** de una foto y se lo pasa a los efectos de esa misma fuente. Los efectos usan el mapa para saber qué está cerca y qué está lejos: el bokeh desenfoca solo el fondo y la lluvia pasa por detrás de las personas.

![Una calle con autos, un autobús y gente, y a su lado el mapa que calculó el filtro: lo cercano en amarillo claro, lo lejano en morado oscuro](images/depth-engine.png)

El mapa sale de [Depth Anything V2 Small](https://github.com/DepthAnything/Depth-Anything-V2), un modelo que corre en tu equipo con [ONNX Runtime](https://onnxruntime.ai/), solo con CPU. La foto no sale de tu equipo.

Sigue el [Depth Contract v1](https://github.com/hjmeneses/schnusky-depth/blob/main/DEPTH_CONTRACT.md), así que el mapa llega a:

- **Schnusky FX** 0.1.2 o posterior, pack *Optical Bokeh* (parámetro *Mapa de profundidad*).
- Shaders de **obs-shaderfilter** que declaran los parámetros del contrato (`depth_map`, `depth_gamma`, `depth_edge_bias`…), por ejemplo los de [schnusky-depth](https://github.com/hjmeneses/schnusky-depth).

**Estado:** versión 0.1.2, compilada para OBS 33 y probada en Windows. El paquete de Ubuntu sale del mismo código, sin pruebas en esa plataforma. En macOS el modelo solo corre en Apple Silicon (ONNX Runtime no publica una versión para Mac Intel) y tampoco se ha probado.

---

## Uso

1. En una **fuente de imagen**: **Filtros → + → Profundidad automática**.
2. La primera vez, pulsa **Descargar el modelo**. Baja 99 MB de Hugging Face, una sola vez; el plugin comprueba la suma SHA-256 antes de usarlo.
3. Agrega el efecto que use la profundidad en la misma fuente, por ejemplo **Schnusky FX → Optical Bokeh**. El filtro le llena el mapa solo.

Cada vez que cambias la foto, el filtro busca su mapa en este orden:

1. `<foto>.depth.png` junto a la foto: un mapa hecho a mano siempre gana.
2. La caché, si esa foto ya se calculó con el mismo modelo y tamaño.
3. El modelo, en segundo plano (unos 2–5 s con CPU). El resultado se guarda en la caché.

**Tamaño del mapa** fija el lado mayor del mapa (1024 px por defecto). **Recalcular el mapa** ignora la caché.

| SO | Modelo y caché |
|---|---|
| Windows | `%APPDATA%\obs-studio\plugin_config\schnusky-depth-engine\` |
| macOS | `~/Library/Application Support/obs-studio/plugin_config/schnusky-depth-engine/` |
| Linux | `~/.config/obs-studio/plugin_config/schnusky-depth-engine/` |

Puedes borrar la carpeta `schnusky-depth/v1` en cualquier momento: los mapas se vuelven a calcular.

## Instalación

Descarga el paquete de tu sistema desde **Releases**.

| SO | Paquete | Dónde va |
|---|---|---|
| Windows | `schnusky-depth-engine-<versión>-windows-x64.zip` | Descomprime en `C:\ProgramData\obs-studio\plugins\` |
| macOS | `.pkg` | Lo instala solo |
| Ubuntu 26.04 | `.deb` | `sudo apt install ./schnusky-depth-engine-*.deb` |

## Licencias

- El plugin: GPL-2.0 o posterior (`LICENSE`).
- **ONNX Runtime** 1.24.4 (Microsoft, MIT) va incluido junto al plugin, con un nombre propio (`schnusky-onnxruntime`) para no chocar con el de otros plugins. Su licencia y avisos de terceros se instalan con el plugin (`onnxruntime-LICENSE.txt`, `onnxruntime-ThirdPartyNotices.txt`).
- **Depth Anything V2 Small** (Lihe Yang et al., Apache-2.0) **no** va incluido. Se descarga con el botón desde [onnx-community/depth-anything-v2-small](https://huggingface.co/onnx-community/depth-anything-v2-small), en una revisión fija. Las versiones Base y Large del modelo tienen licencia no comercial y el plugin no las usa.

## Compilación

Basado en [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate); GitHub Actions compila Windows x64, macOS universal y Ubuntu 26.04. CMake descarga ONNX Runtime de su release oficial y comprueba su SHA-256 (`cmake/onnxruntime.cmake`). Las pruebas están en [TESTING.md](TESTING.md).

```
cmake --preset windows-x64
cmake --build --preset windows-x64 --config RelWithDebInfo
```

---

# English

Native OBS Studio filter that computes a photo's **depth map** and hands it to the effects on the same source. The effects use it to tell what is near and what is far: bokeh blurs only the background, and rain falls behind people.

![A street with cars, a bus and people, next to the map the filter computed: near in light yellow, far in dark purple](images/depth-engine.png)

The map comes from [Depth Anything V2 Small](https://github.com/DepthAnything/Depth-Anything-V2), a model that runs on your machine with [ONNX Runtime](https://onnxruntime.ai/), CPU only. The photo never leaves your machine.

It follows the [Depth Contract v1](https://github.com/hjmeneses/schnusky-depth/blob/main/DEPTH_CONTRACT.md), so the map reaches:

- **Schnusky FX** 0.1.2 or later, *Optical Bokeh* pack (*Depth map* parameter).
- **obs-shaderfilter** shaders that declare the contract's parameters (`depth_map`, `depth_gamma`, `depth_edge_bias`…), such as the ones in [schnusky-depth](https://github.com/hjmeneses/schnusky-depth).

**Status:** version 0.1.2, built for OBS 33 and tested on Windows. The Ubuntu package is built from the same code, untested on that platform. On macOS the model only runs on Apple Silicon (ONNX Runtime ships no Intel Mac build), also untested.

## Usage

1. On an **image source**: **Filters → + → Automatic depth**.
2. The first time, click **Download the model**. It downloads 99 MB from Hugging Face, once; the plugin checks its SHA-256 before using it.
3. Add a depth-aware effect to the same source, for example **Schnusky FX → Optical Bokeh**. The filter fills in its map.

Whenever the photo changes, the filter looks for its map in this order:

1. `<photo>.depth.png` next to the photo: a hand-made map always wins.
2. The cache, if that photo was already computed with the same model and size.
3. The model, in the background (about 2–5 s on CPU). The result is stored in the cache.

**Map size** sets the map's longest side (1024 px by default). **Recompute map** skips the cache.

| OS | Model and cache |
|---|---|
| Windows | `%APPDATA%\obs-studio\plugin_config\schnusky-depth-engine\` |
| macOS | `~/Library/Application Support/obs-studio/plugin_config/schnusky-depth-engine/` |
| Linux | `~/.config/obs-studio/plugin_config/schnusky-depth-engine/` |

You can delete the `schnusky-depth/v1` folder at any time: maps are computed again.

## Installation

Download your system's package from **Releases**.

| OS | Package | Where it goes |
|---|---|---|
| Windows | `schnusky-depth-engine-<version>-windows-x64.zip` | Extract into `C:\ProgramData\obs-studio\plugins\` |
| macOS | `.pkg` | Installs itself |
| Ubuntu 26.04 | `.deb` | `sudo apt install ./schnusky-depth-engine-*.deb` |

## Licenses

- The plugin: GPL-2.0 or later (`LICENSE`).
- **ONNX Runtime** 1.24.4 (Microsoft, MIT) ships next to the plugin under its own name (`schnusky-onnxruntime`) so it does not clash with other plugins' copies. Its license and third-party notices are installed with the plugin (`onnxruntime-LICENSE.txt`, `onnxruntime-ThirdPartyNotices.txt`).
- **Depth Anything V2 Small** (Lihe Yang et al., Apache-2.0) is **not** bundled. The button downloads it from [onnx-community/depth-anything-v2-small](https://huggingface.co/onnx-community/depth-anything-v2-small) at a pinned revision. The model's Base and Large versions are non-commercial and the plugin does not use them.

## Building

Based on [obs-plugintemplate](https://github.com/obsproject/obs-plugintemplate); GitHub Actions builds Windows x64, macOS universal and Ubuntu 26.04. CMake downloads ONNX Runtime from its official release and checks its SHA-256 (`cmake/onnxruntime.cmake`). Testing is described in [TESTING.md](TESTING.md).
