<p align="center">
  <img src="assets/readme/csp-mac-turbo-hero.svg" width="100%" alt="CSP Mac Turbo">
</p>
<p align="center"><strong>Paint with large brushes in CLIP STUDIO PAINT on Apple Silicon without waiting for the picture to catch up.</strong></p>
<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-macOS%2013%2B%20%7C%20Apple%20Silicon-lightgrey?style=flat-square">
  <img alt="CLIP STUDIO PAINT 5.0.4" src="https://img.shields.io/badge/CLIP%20STUDIO%20PAINT-5.0.4-lightgrey?style=flat-square">
</p>
<p align="center">English | <a href="README.zh-CN.md">简体中文</a></p>

<p align="center">
  <img src="assets/readme/screenshots/panel.webp" width="320" alt="CSP Mac Turbo control panel">
  <img src="assets/readme/screenshots/picker.webp" width="264" alt="Colour picker">
</p>

> [!IMPORTANT]
> Unofficial and not supported by CELSYS. The built plug-in contains code taken from the copy of CLIP STUDIO PAINT on your Mac, so build it yourself and do not share the result.

---

### Features

- **Large brushes without the lag** — round, image-tip, dual, colour-mixing, thick-paint and ink brushes use all performance cores instead of two threads.
- **Faster liquify** — each step takes about a quarter of the time.
- **Live colour adjustment** — the picture follows while you drag hue, levels and curves.
- **Colour picker** — a small window over the canvas that shows every colour of the same lightness, so hue can change while light and shade stay. It follows CSP's colour and sets it directly, and can be pinned, shrunk or expanded.
- **3 % spacing step** — an optional setting for brushes with very dense dabs. It changes strokes slightly, so it is off by default.
- **Control panel** — pause and resume at once, set a shortcut, open CSP, install, update or remove the plug-in, and export a log.
- **English and Chinese** — the panel and the colour picker follow the system language, or the one chosen in the panel.

| 4000×4000 canvas, M2 Pro | CSP alone | With CSP Mac Turbo |
| ------------------------ | --------- | ------------------ |
| Watercolour round, 1000 px, delay | 0.55 s | 6 ms |
| Colour-mixing round, 1000 px, delay | 360 ms | 1.5 ms |
| Wet watercolour, 100 px, delay | 140 ms | 14 ms |
| Liquify, 1000 px, one step | 26–32 ms | 7 ms |
| Hue slider, delay | 165–172 ms | 8–12 ms |

Most brushes up to about 100 px already take only 3–4 ms in CSP, so they feel the same. When other programs keep the processor busy, the gain shrinks.

### Why CSP Mac Turbo

- **The same picture** — with the 3 % step off, results match CSP's own byte for byte.
- **CSP's files stay untouched** — it adds one plug-in to CSP's plug-in folder, and removing that plug-in restores everything.
- **Careful with versions** — any CSP build other than 5.0.4 is left alone, and the plug-in stays idle.

### Installation

There is no download; the plug-in has to be built on the Mac that uses it. You need CLIP STUDIO PAINT 5.0.4 and the Xcode command line tools (`xcode-select --install`).

```bash
git clone https://github.com/oodadoudou/csp-mac-turbo.git
cd csp-mac-turbo
./build_app.sh
open "build/CSP Mac Turbo.app"
```

Press **Install** in the panel, then restart CSP. If CSP is not in `/Applications/CLIP STUDIO 1.5`, set `CSP_BINARY` to the path of its executable before building.

### Development

```bash
tools/test.sh          # compares every replacement with CSP's own code
./build.sh dev         # adds a profiler and a stroke benchmark
./switch.sh off        # the main switch, from the command line; or: on
```

Background, in Chinese: [designing CSP plug-ins](docs/plugin-guide.zh-CN.md), [measurements and choice of methods](docs/research.zh-CN.md), [Android tablets](docs/android.zh-CN.md).
