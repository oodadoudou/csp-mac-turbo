<p align="center">
  <img src="assets/readme/csp-mac-turbo-hero.svg" width="100%" alt="CSP Mac Turbo">
</p>
<p align="center"><strong>让 Apple 芯片 Mac 上的 CLIP STUDIO PAINT 用大笔刷也能跟手。</strong></p>
<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-macOS%2013%2B%20%7C%20Apple%20Silicon-lightgrey?style=flat-square">
  <img alt="CLIP STUDIO PAINT 5.0.4" src="https://img.shields.io/badge/CLIP%20STUDIO%20PAINT-5.0.4-lightgrey?style=flat-square">
</p>
<p align="center"><a href="README.md">English</a> | 简体中文</p>

<p align="center">
  <img src="assets/readme/screenshots/panel.zh-CN.webp" width="320" alt="CSP Mac Turbo 控制面板">
  <img src="assets/readme/screenshots/picker.zh-CN.webp" width="264" alt="取色器">
</p>

> [!IMPORTANT]
> 非官方插件，CELSYS 不提供支持。编译出的插件含有从你 Mac 上的 CLIP STUDIO PAINT 取出的代码，请自行编译，不要分享编译结果。

---

### 功能

- **大笔刷不卡**：圆笔、图像笔尖、双重笔刷、混色、厚涂和水墨笔刷会用上全部性能核心，而不是只用两个线程。
- **液化更快**：每一步只需约四分之一的时间。
- **调色实时预览**：拖动色相、色阶和曲线时，画面同步变化。
- **取色器**：悬浮在画布上的小窗，列出同一明度的所有颜色，换色相不影响明暗。与 CSP 的颜色双向同步，可以钉住、缩小或展开。
- **细腻档（3%）**：供笔点很密的笔刷选用。会让笔触略有变化，默认关闭。
- **控制面板**：随时暂停和继续，设置快捷键，打开 CSP，安装、更新或卸载插件，导出日志。
- **中英双语**：面板和取色器跟随系统语言，也可以在面板里指定。

| 4000×4000 画布，M2 Pro | 原版 CSP | 使用 CSP Mac Turbo |
| ---------------------- | -------- | ------------------ |
| 水彩圆笔，1000 px，延迟 | 0.55 s | 6 ms |
| 混色圆笔，1000 px，延迟 | 360 ms | 1.5 ms |
| 湿润水彩，100 px，延迟 | 140 ms | 14 ms |
| 液化，1000 px，每一步 | 26–32 ms | 7 ms |
| 色相滑块，延迟 | 165–172 ms | 8–12 ms |

100 px 以内的多数笔刷在 CSP 里本来就只要 3–4 ms，用起来没有区别。其他程序占满处理器时，提升会变小。

### 为什么用 CSP Mac Turbo

- **画面不变**：关闭细腻档时，结果与 CSP 原版逐字节一致。
- **不改 CSP 的文件**：只在 CSP 的插件文件夹里加一个插件，移除后一切复原。
- **只认对的版本**：遇到 5.0.4 以外的 CSP，插件不会启用，也不做任何改动。

### 安装

没有现成的安装包，要在使用它的 Mac 上自行编译。需要 CLIP STUDIO PAINT 5.0.4 和 Xcode 命令行工具（`xcode-select --install`）。

```bash
git clone https://github.com/oodadoudou/csp-mac-turbo.git
cd csp-mac-turbo
./build_app.sh
open "build/CSP Mac Turbo.app"
```

在面板里点**安装**，然后重启 CSP。如果 CSP 不在 `/Applications/CLIP STUDIO 1.5`，编译前把 `CSP_BINARY` 设为它的可执行文件路径。

### 开发

```bash
tools/test.sh          # 把每一处替换与 CSP 自己的代码对比
./build.sh dev         # 加入性能分析和笔触基准测试
./switch.sh off        # 命令行总开关；也可以用 on
```

更多资料：[设计 CSP 插件的方法](docs/plugin-guide.zh-CN.md)、[实测与方法选择](docs/research.zh-CN.md)、[安卓平板](docs/android.zh-CN.md)。
