# Pruebas / Testing

[Español](#español) · [English](#english)

---

## Español

Cómo se prueba **Schnusky Depth Engine** antes de publicar una versión. Las herramientas y los detalles de cada revisión están en [Schnusky Plugin Tools](https://github.com/hjmeneses/schnusky-plugin-tools).

### 1. Mientras desarrollas
- Formato: clang-format 19.1.1 y gersemi, las mismas versiones que revisa el CI.
- Prueba visual en un OBS portátil aparte: copiar a mano la DLL y `data/`, y comprobar que la DLL sea del commit actual antes de reportar un bug. Nunca en el OBS de uso diario sin cerrarlo antes.

### 2. Antes de subir: gates
El hook `pre-push` corre `plugin-gates.ps1`; si algo falla, el push no sale (`git push --no-verify` para saltarlo).
- **CI y empaquetado:** el Ubuntu del build coincide con el que se empaqueta, `macos-26`, `AUTOMOC_COMPILER_PREDEFINES OFF` si usa Qt, scripts 100755 y `run-*` como symlinks, correo en `buildspec.json`, tags y versión, imágenes del README en git.
- **Shaders:** compilan en D3D y OpenGL, sin casts estilo C, nombres reservados ni `Sample()` en bucles de vueltas por píxel (lo rechaza el compilador de D3D; el gate dice si usar `SampleLevel` o `SampleGrad`).
- **Reglas de este repo** (`.gates.json`): ver abajo.

### 3. CI
Cada push compila Windows x64, macOS universal y Ubuntu 26.04, y revisa el formato. Si macOS sale *cancelled* sin pasos fallidos, es falta de runners de GitHub: relanzar con `gh run rerun <id> --failed`.

### 4. Prueba de humo en Linux
`plugin-smoke-wsl.ps1 .` baja el paquete de Ubuntu que el CI compiló para el commit actual, lo instala en un OBS 33 de WSL y revisa: cada filtro/fuente se registra, se crea y dibuja; OBS cierra solo en menos de 20 s; no agrega fugas de memoria.

### 5. macOS
Sin prueba en ejecución: solo compila en el CI. Revisar a mano en una Mac cuando cambie algo de interfaz o de gráficos.

### 6. Versión nueva
1. Subir `version` en `buildspec.json`.
2. Gates, CI en verde y prueba de humo en Linux.
3. Prueba visual en el OBS portátil.
4. Tag `X.Y.Z`: el CI crea el release con `.zip`, `.pkg`, `.deb` y el código fuente.
5. Notas bilingües en el release.

### Lo propio de este plugin
**Prueba de humo:**
- filtro `schnusky_depth_engine`

**Prueba del motor** (`tests/framegrab` de [schnusky-depth](https://github.com/hjmeneses/schnusky-depth), libobs real sin interfaz): `engine=<dll con />` `engine_data=<data>` `config=<carpeta vacía>`.
- Con `engine_click=download`: baja el modelo, comprueba el SHA-256, calcula el mapa y lo pone en el shader.
- Sin modelo y con la foto en caché: usa la caché. Sin modelo y sin caché: estado «falta el modelo».
- Con `<foto>.depth.png` junto a la foto: usa el mapa manual.
- La ruta del motor con `/`: con `\` libobs toma la ruta entera como nombre del módulo.

**Reglas** (`.gates.json`, fallan el push si aparecen):
- `\bgs_image_file_(t|init|free|init_texture)\b` en `src`: OBS 33 quitó gs_image_file_t: usar gs_image_file_ex_* o gs_create_texture_file_data2
- `"(lib)?onnxruntime\.(dll|so|dylib)` en `src`: otros plugins traen su propio onnxruntime: cargar solo la copia con nombre propio, por ruta completa

---

## English

How **Schnusky Depth Engine** is tested before a release. The tools and the details of each check live in [Schnusky Plugin Tools](https://github.com/hjmeneses/schnusky-plugin-tools).

### 1. While developing
- Formatting: clang-format 19.1.1 and gersemi, the same versions CI checks.
- Visual test in a separate portable OBS: copy the DLL and `data/` by hand, and make sure the DLL is from the current commit before reporting a bug. Never in the everyday OBS without closing it first.

### 2. Before pushing: gates
The `pre-push` hook runs `plugin-gates.ps1`; if anything fails, the push is blocked (`git push --no-verify` to skip).
- **CI and packaging:** the build's Ubuntu matches the packaged one, `macos-26`, `AUTOMOC_COMPILER_PREDEFINES OFF` with Qt, scripts 100755 and `run-*` as symlinks, an email in `buildspec.json`, tags and version, README images tracked.
- **Shaders:** compile for D3D and OpenGL, with no C-style casts, reserved names or `Sample()` in loops whose iteration count varies per pixel (the D3D compiler rejects it; the gate says whether to use `SampleLevel` or `SampleGrad`).
- **This repo's rules** (`.gates.json`): see below.

### 3. CI
Every push builds Windows x64, macOS universal and Ubuntu 26.04, and checks formatting. If macOS ends *cancelled* with no failed step, GitHub ran out of runners: rerun with `gh run rerun <id> --failed`.

### 4. Linux smoke test
`plugin-smoke-wsl.ps1 .` downloads the Ubuntu package CI built for the current commit, installs it in a WSL OBS 33 and checks: every filter/source registers, can be created and draws; OBS quits on its own within 20 s; no extra memory leaks.

### 5. macOS
No runtime test: it only builds in CI. Check by hand on a Mac when UI or graphics code changes.

### 6. New release
1. Bump `version` in `buildspec.json`.
2. Gates, green CI and the Linux smoke test.
3. Visual test in the portable OBS.
4. Tag `X.Y.Z`: CI creates the release with `.zip`, `.pkg`, `.deb` and the source.
5. Bilingual release notes.

### Specific to this plugin
**Smoke test:**
- filter `schnusky_depth_engine`

**Engine test** (`tests/framegrab` in [schnusky-depth](https://github.com/hjmeneses/schnusky-depth), real libobs without UI): `engine=<dll with />` `engine_data=<data>` `config=<empty folder>`.
- With `engine_click=download`: downloads the model, checks its SHA-256, computes the map and puts it in the shader.
- No model, photo in the cache: uses the cache. No model, no cache: "model is missing" status.
- With `<photo>.depth.png` next to the photo: uses the manual map.
- Give the engine path with `/`: with `\` libobs takes the whole path as the module name.

**Rules** (`.gates.json`, they block the push if found):
- `\bgs_image_file_(t|init|free|init_texture)\b` in `src`: OBS 33 removed gs_image_file_t: use gs_image_file_ex_* or gs_create_texture_file_data2
- `"(lib)?onnxruntime\.(dll|so|dylib)` in `src`: other plugins bring their own onnxruntime: load only the privately named copy, by full path