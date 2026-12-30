# Shader Dock

*A native OBS dock that finds your shader, 3D and perspective filters and gives each one play, progress and drag controls.*

Dock nativo para **OBS Studio** (C++ y Qt) que encuentra en todas tus escenas y fuentes los filtros de shader de mis repos y los filtros de geometría, y te da controles para cada uno sin abrir sus propiedades. Es la versión plugin de [Schnusky Shader Dock](https://github.com/hjmeneses/schnusky-shader-dock): no necesita WebSocket ni contraseña, y toma los colores del tema de OBS.

*[English below](#english)*

<img src="images/dock.png" alt="Shader Dock: pestaña Geometría con el pad de Perspectiva sobre una imagen" width="420">

<sub>La pestaña Geometría con el pad de Perspectiva: cuatro anclas sobre una captura de la fuente. / The Geometry tab with the Perspective pad: four anchors over a capture of the source.</sub>

## Descarga e instalación

Descarga el último [release](https://github.com/hjmeneses/shader-dock/releases/latest) (compilado para OBS 33):

- **Windows:** con OBS cerrado, descomprime el `.zip` en `C:\ProgramData\obs-studio\plugins`.
- **Ubuntu:** `sudo apt install ./shader-dock-<versión>-x86_64-linux-gnu.deb`.
- **macOS:** instala el `.pkg`.

Abre OBS y activa el dock en **Paneles → Efectos**. Si usabas el dock de navegador, puedes quitarlo: este lo reemplaza.

### Actualizar la lista de shaders

Cuando salga un shader nuevo no hace falta reinstalar el dock. En PowerShell:

```powershell
irm https://raw.githubusercontent.com/hjmeneses/shader-dock/main/tools/update-manifest.ps1 | iex
```

En macOS o Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/hjmeneses/shader-dock/main/tools/update-manifest.sh | sh
```

Baja la lista más reciente a la carpeta de configuración del plugin (`plugin_config/shader-dock/shaders.json`, sin permisos de administrador) y el dock la mezcla con la que trae instalada al abrir OBS. Reinicia OBS para verla.

Los filtros que controla vienen de sus propios plugins y repos: [obs-shaderfilter](https://github.com/exeldro/obs-shaderfilter) con los shaders de schnusky-loving-spies, schnusky-retro-tv, schnusky-kr36, schnusky-liquid-glass y schnusky-modern-tv; [Light Trace](https://github.com/hjmeneses/light-trace); [3D Effect](https://github.com/exeldro/obs-3d-effect) y [3D Effect 2](https://github.com/hjmeneses/obs-3d-effect/tree/effect-2); y BFX 3D Rotation, el script que viene con OBS.

También reconoce los demás plugins propios: los filtros Lupa, Natural Pitch y Perfect Pitch, que se prenden y apagan, y las fuentes Caja de voz K2I, PSX Fire, Squircle, SVG vectorial, Markdown FX, Imagen JPEG XL e Imagen animada. En las fuentes, el interruptor las muestra u oculta en todas las escenas donde están, igual que el ojo de OBS.

## Pestaña Efectos

- **Secuencias** (cañón, sangre, túnel, títulos voladores, trazo de luz…): ▶ corre la secuencia una vez en su duración y el mismo botón la detiene; ⏮ y ⏭ llevan el progreso a 0 o a 100 %; una barra para moverlo a mano y la casilla **Bucle**.
- **Efectos continuos** (liquid glass, glitch…): interruptor para encender y apagar.
- **[Schnusky FX](https://github.com/hjmeneses/schnusky-fx):** un menú con los presets del pack, que se aplican al elegirlos. La Tele de tubo trae además **Encender / Apagar**, con su animación; el interruptor, en cambio, quita el filtro de golpe. Los packs con secuencia, como Títulos voladores, llevan los mismos controles que las secuencias; si los disparas con su atajo, la barra del dock lo sigue.

## Pestaña Geometría

Cada filtro trae un pad que se arrastra con el mouse sobre una captura de la fuente, tal como sale al aire. La captura se toma directo de OBS y se actualiza mientras arrastras.

- **3D Effect y 3D Effect 2:** arrastrar gira en X/Y; **Shift** gira en Z; **Ctrl** mueve; la rueda acerca o aleja; las flechas giran de 5° en 5°. Los botones X, Y y Z regresan ese eje a 0 y ↺ lo regresa todo (también con doble clic). La tarjeta chica de la esquina muestra la orientación, con una marca para saber si quedó de espaldas.
- **BFX 3D Rotation:** arrastrar gira en X/Y; en el modo de eje, el arrastre horizontal gira y el vertical cambia el ángulo del eje; la rueda cambia la escala. El pad deja ver lo que se sale del recuadro de la fuente (marcado con línea punteada), porque BFX no recorta.
- **Perspectiva** (`perspectiva.shader`): cuatro anclas sobre una rejilla en perspectiva. **Shift** mueve la esquina vecina en espejo, arrastrar adentro o con **Alt** mueve todo, y ⤢ activa o quita el margen (Expandir) del filtro para que la imagen pueda salirse del recuadro.

Si mueves los sliders en las propiedades del filtro, el pad se pone al día.

## Lista

- Las tarjetas se agrupan por fuente. Con **Solo escena en vivo** apagado, las fuentes al aire van primero y marcadas en rojo; las de la vista previa (modo estudio), en azul.
- **Solo escena en vivo** muestra solo la escena al aire, con sus grupos y escenas anidadas a cualquier profundidad. Si no tiene filtros, una tarjeta lo dice y su botón **Agregar filtro…** abre los filtros de la fuente seleccionada.
- **Mostrar otros shaders** incluye los *User-defined shader* que no son de estos repos.
- La lista se actualiza sola al agregar, quitar o renombrar filtros, fuentes y escenas. El dock recuerda la pestaña y las casillas.
- Textos en español e inglés, según el idioma de OBS.

## Control desde otros programas

Un Stream Deck, Streamer.bot o cualquier programa que hable con obs-websocket (el servidor que ya trae OBS: **Herramientas → Ajustes del servidor WebSocket**) puede usar los efectos con el pedido `CallVendorRequest`, con `vendorName` en `shader-dock`:

| `requestType` | Qué hace | `requestData` |
|---|---|---|
| `GetEffects` | Lista los efectos con su estado | `live` (opcional): solo los de la escena al aire |
| `PlayEffect` | Corre la secuencia una vez, como ▶ | `source`, `filter` |
| `StopEffect` | La detiene donde va y quita el bucle | `source`, `filter` |
| `SetEffectOn` | Enciende o apaga | `source`, `filter`, `on` (`true` o `false`; sin él, cambia al contrario) |

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "shader-dock",
    "requestType": "PlayEffect",
    "requestData": { "source": "Intro", "filter": "Cañón" }
  }
}
```

- `source` y `filter` son los nombres que se ven en OBS, tal como los da `GetEffects`. Basta uno de los dos si no hay otro efecto con el que se confunda. En las fuentes propias, sin filtro, `filter` va vacío (`""`).
- `SetEffectOn` usa la animación de encendido si el efecto la tiene, como la Tele de tubo.
- La respuesta trae `ok` y el estado del efecto (`on`, `playing`, `loop`, `progress`…) o, si algo falla, `error` con el motivo.

## Agregar un shader

La lista de shaders reconocidos es `data/shaders.json`, y es la fuente de verdad del catálogo: para agregar un shader, agrega aquí su entrada. Quien use el dock la recibe con el script de [Actualizar la lista de shaders](#actualizar-la-lista-de-shaders). Lo demás se pone al día solo:

- El workflow **Catalog** valida la lista (`node tools/check-catalog.mjs data/shaders.json`).
- [Schnusky Shader Dock](https://github.com/hjmeneses/schnusky-shader-dock) regenera su `shaders.js` con **Catalog Sync**: a diario o, si existe aquí el secreto `CATALOG_DISPATCH_TOKEN`, al momento del push.
- Cada pack de shaders corre la misma verificación y falla si tiene un `.shader` que no está en la lista. Los que no deben salir en el dock van en `.catalog-ignore` del pack. Agrega primero la entrada aquí y después sube el shader al pack.

Cada entrada lleva `repo`, `label`, `label_en`, `type` (`sequence`, `continuous`, `stinger` o `corners`), `duration` (para secuencias) y `files` y/o `kinds`.

Un filtro o una fuente nativa se reconoce por su id (campo `kinds`); un *User-defined shader*, por el nombre de su archivo.

Para Schnusky FX, `packs` elige la entrada según el pack del filtro, y `power` es el ajuste (sí o no) que lo enciende y apaga con animación, por ejemplo `crt-tube.power`. Los presets no se declaran: el dock los lee del filtro. Tampoco las secuencias: su entrada es `continuous`, y el dock muestra los controles si el pack tiene los ajustes `playback` (0 bucle, 1 una vez, 2 manual), `play` (interruptor: cada cambio la empieza) y `progress` (0 a 100); `duration`, en segundos, es opcional.

## Compilar

Igual que la [plantilla oficial de plugins de OBS](https://github.com/obsproject/obs-plugintemplate), con Qt: `cmake --preset windows-x64` y `cmake --build build_x64 --config RelWithDebInfo`.

## macOS y Linux

El plugin se compila en CI para macOS y Ubuntu con cada cambio. Se probó en OBS 33 real en Ubuntu 26.04 (WSL): se instaló con el `.deb` de la release, OBS lo cargó y el panel descargó la lista de shaders actualizada. Falta probarlo en una Mac; si algo se ve distinto ahí, abre un issue.

En Linux, el `.deb` instala en `/usr`, donde busca plugins el OBS del PPA de Ubuntu (`ppa:obsproject/obs-studio`). El `.deb` de OBS que se publica en GitHub instala en `/usr/local` y no busca en `/usr`. Con ese OBS, enlaza `/usr/lib/x86_64-linux-gnu/obs-modules/plugins/shader-dock.so` en `/usr/local/lib/x86_64-linux-gnu/obs-modules/plugins/` y `/usr/share/obs/obs-modules/plugins/shader-dock` en `/usr/local/share/obs/obs-modules/plugins/`.

> **Nota:** hasta la versión 0.6.0, el `.deb` usa la carpeta anterior de OBS: en esas rutas, cambia `obs-modules/plugins` por `obs-plugins`. Las versiones siguientes usan la carpeta nueva y piden OBS 33 o más nuevo.

## Transparencia y uso de IA

Siguiendo las [directrices de recursos de OBS](https://obsproject.com/forum/resources/) y la [política de IA de OBS Studio](https://github.com/obsproject/obs-studio/blob/master/CONTRIBUTING.md#aimachine-learning-policy):

- **Asistencia de IA:** Este plugin se desarrolló con apoyo de asistentes de programación de IA para la implementación en C++/Qt (interfaz del dock, pads interactivos y captura de fuente), scripts de manifiesto, CI multiplataforma y documentación, bajo dirección, revisión y pruebas del autor.
- **Verificación y pruebas:** Compilado en CI para Windows, macOS y Ubuntu, y probado en vivo en OBS Studio 33 con filtros de shader, 3D Effect / 3D Effect 2, BFX 3D Rotation, Perspectiva y Light Trace.

---

## English

A native dock for **OBS Studio** (C++ and Qt) that finds, in all your scenes and sources, the shader filters from my repos and the geometry filters, and gives you controls for each one without opening its properties. It is the plugin version of [Schnusky Shader Dock](https://github.com/hjmeneses/schnusky-shader-dock): it needs no WebSocket or password, and it takes its colours from the OBS theme.

### Download and install

Download the latest [release](https://github.com/hjmeneses/shader-dock/releases/latest) (built for OBS 33):

- **Windows:** with OBS closed, unzip the `.zip` into `C:\ProgramData\obs-studio\plugins`.
- **Ubuntu:** `sudo apt install ./shader-dock-<version>-x86_64-linux-gnu.deb`.
- **macOS:** install the `.pkg`.

Open OBS and turn on the dock in **Docks → Effects**. If you used the browser dock, you can remove it: this one replaces it.

#### Updating the shader list

When a new shader comes out there is no need to reinstall the dock. In PowerShell:

```powershell
irm https://raw.githubusercontent.com/hjmeneses/shader-dock/main/tools/update-manifest.ps1 | iex
```

On macOS or Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/hjmeneses/shader-dock/main/tools/update-manifest.sh | sh
```

It downloads the latest list into the plugin's config folder (`plugin_config/shader-dock/shaders.json`, no admin rights needed) and the dock merges it with the bundled one when OBS opens. Restart OBS to see it.

The filters it controls come from their own plugins and repos: [obs-shaderfilter](https://github.com/exeldro/obs-shaderfilter) with the shaders from schnusky-loving-spies, schnusky-retro-tv, schnusky-kr36, schnusky-liquid-glass and schnusky-modern-tv; [Light Trace](https://github.com/hjmeneses/light-trace); [3D Effect](https://github.com/exeldro/obs-3d-effect) and [3D Effect 2](https://github.com/hjmeneses/obs-3d-effect/tree/effect-2); and BFX 3D Rotation, the script that ships with OBS.

It also recognizes the other plugins of mine: the Loupe, Natural Pitch and Perfect Pitch filters, which it turns on and off, and the K2I Voice Box, PSX Fire, Squircle, SVG Vector, Markdown FX, JPEG XL Image and Animated Image sources. For sources, the switch shows or hides them in every scene they are in, like the OBS eye.

### Effects tab

- **Sequences** (gun barrel, blood, tunnel, flying titles, light trace…): ▶ plays the sequence once over its duration and the same button stops it; ⏮ and ⏭ take the progress to 0 or 100 %; a bar to move it by hand, and the **Loop** box.
- **Continuous effects** (liquid glass, glitch…): a switch to turn them on and off.
- **[Schnusky FX](https://github.com/hjmeneses/schnusky-fx):** a menu with the pack's presets, applied as you pick them. CRT television also gets **Power on / Power off**, with its animation; the switch removes the filter at once instead. Packs with a sequence, such as Flying titles, get the same controls as the sequences; if you trigger them with their hotkey, the bar in the dock follows.

### Geometry tab

Each filter comes with a pad you drag with the mouse over a capture of the source, as it goes on air. The capture is taken straight from OBS and updates while you drag.

- **3D Effect and 3D Effect 2:** dragging rotates on X/Y; **Shift** rotates on Z; **Ctrl** moves; the wheel zooms in or out; the arrow keys rotate in 5° steps. The X, Y and Z buttons reset that axis to 0 and ↺ resets everything (double-click too). The small card in the corner shows the orientation, with a mark to tell whether it ended up facing away.
- **BFX 3D Rotation:** dragging rotates on X/Y; in axis mode, horizontal dragging rotates and vertical dragging changes the axis angle; the wheel changes the scale. The pad shows what spills past the source bounds (marked with a dotted line), because BFX does not clip.
- **Perspective** (`perspective.shader`, or `perspectiva.shader` in Spanish): four anchors over a perspective grid. **Shift** mirrors the neighbouring corner, dragging inside or with **Alt** moves everything, and ⤢ turns the filter's margin (Expand) on or off so the image can go past the source bounds.

If you move the sliders in the filter's properties, the pad catches up.

### List

- Cards are grouped by source. With **Live scene only** off, the sources on air come first, marked in red; those in the preview (Studio Mode), in blue.
- **Live scene only** shows only the scene on air, with its groups and nested scenes at any depth. If it has no filters, a card says so and its **Add filter…** button opens the filters of the selected source.
- **Show other shaders** includes *User-defined shader* filters that are not from these repos.
- The list refreshes by itself when filters, sources and scenes are added, removed or renamed. The dock remembers the tab and the boxes.
- Text in Spanish and English, following OBS's language.

### Control from other programs

A Stream Deck, Streamer.bot or any program that talks to obs-websocket (the server that ships with OBS: **Tools → WebSocket Server Settings**) can use the effects through the `CallVendorRequest` request, with `shader-dock` as the `vendorName`:

| `requestType` | What it does | `requestData` |
|---|---|---|
| `GetEffects` | Lists the effects and their state | `live` (optional): only those in the scene on air |
| `PlayEffect` | Plays the sequence once, like ▶ | `source`, `filter` |
| `StopEffect` | Stops it where it is and turns Loop off | `source`, `filter` |
| `SetEffectOn` | Turns it on or off | `source`, `filter`, `on` (`true` or `false`; without it, it toggles) |

```json
{
  "requestType": "CallVendorRequest",
  "requestData": {
    "vendorName": "shader-dock",
    "requestType": "PlayEffect",
    "requestData": { "source": "Intro", "filter": "Gun barrel" }
  }
}
```

- `source` and `filter` are the names you see in OBS, as `GetEffects` returns them. One of the two is enough if no other effect matches it. For sources of mine, which have no filter, `filter` is empty (`""`).
- `SetEffectOn` uses the power animation if the effect has one, like CRT television.
- The response has `ok` and the state of the effect (`on`, `playing`, `loop`, `progress`…) or, if something fails, `error` with the reason.

### Adding a shader

The list of known shaders is `data/shaders.json`, and it is the single source of truth of the catalog: to add a shader, add its entry here. Dock users get it with the script from [Updating the shader list](#updating-the-shader-list). Everything else catches up by itself:

- The **Catalog** workflow validates the list (`node tools/check-catalog.mjs data/shaders.json`).
- [Schnusky Shader Dock](https://github.com/hjmeneses/schnusky-shader-dock) regenerates its `shaders.js` with **Catalog Sync**: daily or, if the `CATALOG_DISPATCH_TOKEN` secret exists here, right at push time.
- Every shader pack runs the same check and fails if it has a `.shader` that is not on the list. Those that should not show up in the dock go in the pack's `.catalog-ignore`. Add the entry here first, then push the shader to the pack.

Each entry has `repo`, `label`, `label_en`, `type` (`sequence`, `continuous`, `stinger` or `corners`), `duration` (for sequences) and `files` and/or `kinds`.

A native filter or source is recognized by its id (the `kinds` field); a *User-defined shader*, by its file name.

For Schnusky FX, `packs` picks the entry from the filter's pack, and `power` is the on/off setting that turns it on and off with an animation, for example `crt-tube.power`. Presets are not declared: the dock reads them from the filter. Neither are sequences: their entry is `continuous`, and the dock shows the controls if the pack has the settings `playback` (0 loop, 1 once, 2 manual), `play` (switch: every change starts it) and `progress` (0 to 100); `duration`, in seconds, is optional.

### Build

Like the official [OBS plugin template](https://github.com/obsproject/obs-plugintemplate), with Qt: `cmake --preset windows-x64` and `cmake --build build_x64 --config RelWithDebInfo`.

### macOS and Linux

The plugin is built in CI for macOS and Ubuntu on every change. It was tried in real OBS 33 on Ubuntu 26.04 (WSL): installed from the release `.deb`, OBS loaded it and the dock downloaded the updated shader list. It still needs a try on a Mac; if something looks different there, please open an issue.

On Linux, the `.deb` installs to `/usr`, where the OBS from the Ubuntu PPA (`ppa:obsproject/obs-studio`) looks for plugins. The OBS `.deb` published on GitHub installs to `/usr/local` and does not look in `/usr`. With that OBS, link `/usr/lib/x86_64-linux-gnu/obs-modules/plugins/shader-dock.so` into `/usr/local/lib/x86_64-linux-gnu/obs-modules/plugins/` and `/usr/share/obs/obs-modules/plugins/shader-dock` into `/usr/local/share/obs/obs-modules/plugins/`.

> **Note:** up to version 0.6.0, the `.deb` uses the previous OBS folder: in those paths, replace `obs-modules/plugins` with `obs-plugins`. Later versions use the new folder and require OBS 33 or newer.

### Development Transparency & AI Disclosure

In compliance with the [OBS Project Resource Guidelines](https://obsproject.com/forum/resources/) and the [OBS AI/Machine Learning Policy](https://github.com/obsproject/obs-studio/blob/master/CONTRIBUTING.md#aimachine-learning-policy):

- **AI Assistance:** This plugin was developed with the assistance of AI coding tools for C++/Qt implementation (dock UI, interactive pads, and source capture), manifest scripts, cross-platform CI, and documentation, under the author's direction, review, and testing.
- **Verification & Testing:** Built in CI for Windows, macOS, and Ubuntu, and tested live in OBS Studio 33 with shader filters, 3D Effect / 3D Effect 2, BFX 3D Rotation, Perspective, and Light Trace.

## License

GPL-2.0-or-later
