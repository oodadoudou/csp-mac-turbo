<p align="center">
  <img src="assets/readme/csp-mac-turbo-hero.svg" width="100%" alt="CSP Mac Turbo">
</p>
<p align="center"><strong>Paint with large brushes in CLIP STUDIO PAINT on Apple Silicon without waiting for the picture to catch up.</strong></p>
<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-macOS%2013%2B%20%7C%20Apple%20Silicon-lightgrey?style=flat-square">
  <img alt="CLIP STUDIO PAINT 5.2.1, 5.0.4, 4.2.7" src="https://img.shields.io/badge/CLIP%20STUDIO%20PAINT-5.2.1%20%7C%205.0.4%20%7C%204.2.7-lightgrey?style=flat-square">
</p>
<p align="center">English | <a href="README.zh-CN.md">简体中文</a></p>

<p align="center">
  <img src="assets/readme/screenshots/panel.webp" width="288" alt="CSP Mac Turbo control panel">
  <img src="assets/readme/screenshots/picker.webp" width="201" alt="Colour picker">
  <img src="assets/readme/screenshots/wheel.webp" width="201" alt="Colour picker with the colour wheel">
</p>

> [!IMPORTANT]
> Unofficial and not supported by CELSYS. Only tested on an M2 Pro with CLIP STUDIO PAINT 5.2.1, 5.0.4 and 4.2.7. Once installed, the plug-in contains code from your own copy of CSP, so share the download, not the installed plug-in.

---

### Features

- **Large brushes without the lag** — round, image-tip, dual, colour-mixing, thick-paint and ink brushes use all performance cores instead of two threads.
- **Smudge, blur and finger tools that keep up** — even at very large sizes.
- **Faster liquify** — a step takes about 10 ms at 1500 px and 11 ms at 2000 px.
- **Live colour adjustment** — the picture follows while you drag hue, levels and curves.
- **Colour picker** — a small window over the canvas that shows every colour of the same lightness, so hue can change while light and shade stay. It follows CSP's colour and sets it directly, and can be pinned, shrunk or expanded. Expanded, it also mixes the main and sub colour, evenly or like paint: blue and yellow then give green. A button swaps the board for a colour wheel with HSV sliders, RGB sliders, both or none. Below are a palette of your own and the last colours painted with. Switch it on in the panel; each start of CSP begins without it.
- **Grey view** — ⌥⌘B or the button on the colour picker turns the canvas grey to check values, and back. Only the display changes, never the picture.
- **Slow brush** — speeds up brushes with very dense dabs, in steps from 1 to 10. A higher step is faster and changes strokes slightly, so it is off by default.
- **Control panel** — pause and resume at once, set shortcuts, open CSP, install, update or remove the plug-in, and export a log.
- **Updates itself** — new releases are fetched from GitHub and checked before they replace the old version.
- **English and Chinese** — the panel and the colour picker follow the system language, or the one chosen in the panel.

<img src="assets/readme/screenshots/grey.webp" width="100%" alt="Van Gogh's Café Terrace at Night in CSP, in colour and in the grey view">

| 4000×4000 canvas, M2 Pro | CSP alone | With CSP Mac Turbo |
| ------------------------ | --------- | ------------------ |
| Watercolour round, 1000 px, delay | 0.55 s | 6 ms |
| Colour-mixing round, 1000 px, delay | 360 ms | 1.5 ms |
| Evenly mixing brush, 1500 px, delay | 6 s | 19 ms |
| Smudge, 1500 px, delay | 0.3–0.5 s | 4–9 ms |
| Blur, 1500 px, delay | 0.4–0.8 s | 3–9 ms |
| Finger, 1500 px, delay | 4.7 s | 60–120 ms |
| Wet watercolour, 100 px, delay | 140 ms | 14 ms |
| Liquify, 2000 px, one step | 56 ms | 11 ms |
| Hue slider, delay | 165–172 ms | 8–12 ms |

Most brushes up to about 100 px already take only 3–4 ms in CSP, so they feel the same. When other programs keep the processor busy, the gain shrinks.

### Why CSP Mac Turbo

- **The same picture** — with Slow brush off, results match CSP's own byte for byte.
- **CSP's files stay untouched** — it adds one plug-in to CSP's plug-in folder, and removing that plug-in restores everything.
- **Careful with versions** — it works with CSP 5.2.1, 5.0.4 and 4.2.7. Any other build is left alone. 4.2.7 has no quick hue preview.

### Installation

1. Download the `.dmg` file from [Releases](https://github.com/oodadoudou/csp-mac-turbo/releases/latest) and open it.
2. Drag **CSP Mac Turbo** onto **Applications**, then open it from there.
3. Press **Install**, then quit and reopen CSP.

CSP shows a short "Acceleration on" when it starts. Nothing else has to be opened.

To remove the plug-in, press the bin icon in the panel.

#### If macOS will not open the app

The app is not registered with Apple, so macOS stops it the first time. Either of these is needed only once.

**In System Settings**

1. Open the app and press **Done** in the warning.
2. Open **System Settings → Privacy & Security** and scroll down to **Security**.
3. Next to "CSP Mac Turbo" press **Open Anyway**, then enter your password.

**Or with one command** in Terminal, after dragging the app to Applications:

```bash
xattr -dr com.apple.quarantine "/Applications/CSP Mac Turbo.app"
```

#### Updates

The panel looks for a new release on GitHub each time it opens and installs it by itself, including the plug-in inside CSP. The new version works after CSP is restarted.

### Development

Building needs a supported CLIP STUDIO PAINT and the Xcode command line tools (`xcode-select --install`). If CSP is not in `/Applications/CLIP STUDIO 1.5`, set `CSP_BINARY` to the path of its executable.

```bash
./build_app.sh         # the panel with the plug-in inside
./build_dmg.sh         # the installer and the update archive; also needs rsvg-convert and uv
tools/test.sh          # compares every replacement with the code of the CSP in CSP_BINARY
tools/test_update.sh   # tries good and bad releases on a local page
./build.sh dev         # adds a profiler and a stroke benchmark
./switch.sh off        # the main switch, from the command line; or: on
```

Background, in Chinese: [designing CSP plug-ins](docs/plugin-guide.zh-CN.md), [measurements and choice of methods](docs/research.zh-CN.md), [Android tablets](docs/android.zh-CN.md).

Paint mixing follows [spectral.js](https://github.com/rvanwijnen/spectral.js) ([MIT](licenses/spectral.js.txt)).
