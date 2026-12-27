<p align="center">
  <img src="assets/readme/csp-mac-turbo-hero.svg" width="100%" alt="CSP Mac Turbo">
</p>
<p align="center"><strong>让 Apple 芯片 Mac 上的 CLIP STUDIO PAINT 用大笔刷也能跟手。</strong></p>
<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-macOS%2013%2B%20%7C%20Apple%20Silicon-lightgrey?style=flat-square">
  <img alt="CLIP STUDIO PAINT 5.2.1, 5.0.4, 4.2.7" src="https://img.shields.io/badge/CLIP%20STUDIO%20PAINT-5.2.1%20%7C%205.0.4%20%7C%204.2.7-lightgrey?style=flat-square">
</p>
<p align="center"><a href="README.md">English</a> | 简体中文</p>

<p align="center">
  <img src="assets/readme/screenshots/panel.zh-CN.webp" width="288" alt="CSP Mac Turbo 控制面板">
  <img src="assets/readme/screenshots/picker.zh-CN.webp" width="201" alt="取色器">
  <img src="assets/readme/screenshots/wheel.zh-CN.webp" width="201" alt="换成色环的取色器">
</p>

> [!IMPORTANT]
> 非官方插件，CELSYS 不提供支持。只在 M2 Pro 和 CLIP STUDIO PAINT 5.2.1、5.0.4、4.2.7 上测过。装好的插件含有你自己那份 CSP 里的代码，想分享请发安装包，不要发装好的插件。

---

### 功能

- **大笔刷不卡**：圆笔、图像笔尖、双重笔刷、混色、厚涂和水墨笔刷会用上全部性能核心，而不是只用两个线程。
- **涂抹、模糊、指尖跟手**：调到很大也不再拖着走。
- **液化更快**：1500 px 时每一步约 10 ms，2000 px 时约 11 ms。
- **调色实时预览**：拖动色相、色阶和曲线时，画面同步变化。
- **取色器**：悬浮在画布上的小窗，列出同一明度的所有颜色，换色相不影响明暗。与 CSP 的颜色双向同步，可以钉住、缩小或展开。展开后还能混合主色和副色，也可以切换成像颜料一样混合，比如蓝加黄得到绿。也可以换成色环，HSV 和 RGB 滑条各自开关。下方可以切换看自己存的色板和最近画过的颜色。在面板里打开，重开 CSP 后默认不显示。
- **灰度**：按 ⌥⌘B 或点取色器上的按钮，画布变成黑白灰，方便看素描关系，再按一次变回彩色。只改显示，不动画。
- **慢笔加速**：让画起来特别慢的笔刷更快，1 到 10 档可调。档位越高越快，笔触会略有变化，默认关闭。
- **控制面板**：随时暂停和继续，设置快捷键，打开 CSP，安装、更新或卸载插件，导出日志。
- **自动更新**：从 GitHub 下载新版，检查无误后才替换旧版。
- **中英双语**：面板和取色器跟随系统语言，也可以在面板里指定。

<img src="assets/readme/screenshots/grey.webp" width="100%" alt="CSP 里的梵高《夜间露天咖啡座》，左边彩色，右边灰度">

| 4000×4000 画布，M2 Pro | 原版 CSP | 使用 CSP Mac Turbo |
| ---------------------- | -------- | ------------------ |
| 水彩圆笔，1000 px，延迟 | 0.55 s | 6 ms |
| 混色圆笔，1000 px，延迟 | 360 ms | 1.5 ms |
| 均匀混色画笔，1500 px，延迟 | 6 s | 19 ms |
| 涂抹，1500 px，延迟 | 0.3–0.5 s | 4–9 ms |
| 模糊，1500 px，延迟 | 0.4–0.8 s | 3–9 ms |
| 指尖，1500 px，延迟 | 4.7 s | 60–120 ms |
| 湿润水彩，100 px，延迟 | 140 ms | 14 ms |
| 液化，2000 px，每一步 | 56 ms | 11 ms |
| 色相滑块，延迟 | 165–172 ms | 8–12 ms |

100 px 以内的多数笔刷在 CSP 里本来就只要 3–4 ms，用起来没有区别。其他程序占满处理器时，提升会变小。

### 为什么用 CSP Mac Turbo

- **画面不变**：不开慢笔加速时，结果与 CSP 原版逐字节一致。
- **不改 CSP 的文件**：只在 CSP 的插件文件夹里加一个插件，移除后一切复原。
- **只认对的版本**：支持 CSP 5.2.1、5.0.4 和 4.2.7，遇到其他版本不会启用，也不做任何改动。4.2.7 的色相滑块不加速。

### 安装

1. 在[下载页](https://github.com/oodadoudou/csp-mac-turbo/releases/latest)下载 `.dmg` 文件，双击打开。
2. 把 **CSP Mac Turbo** 拖到 **Applications**（应用程序），再从那里打开。
3. 点**安装**，然后把 CSP 关掉再打开。

以后打开 CSP 会浮出「加速中」，说明已经生效，不用再开面板。

不想用了，点面板里的垃圾桶图标就能卸载。

#### 打不开怎么办

这个软件没有在 Apple 登记，第一次打开会被 macOS 拦住。下面两种办法选一种，只需要做一次。

**在系统设置里允许**

1. 打开软件，在弹出的提示里点**完成**。
2. 打开**系统设置 → 隐私与安全性**，往下滑到**安全性**。
3. 在“CSP Mac Turbo”旁边点**仍要打开**，再输入开机密码。

<img src="assets/readme/screenshots/open-anyway.zh-CN.webp" width="480" alt="第一次打开被拦住时：点完成，打开系统设置的隐私与安全性，点仍要打开">

**或者用一条命令**：先把软件拖到“应用程序”，再打开“终端”，粘贴下面这行并按回车。

```bash
xattr -dr com.apple.quarantine "/Applications/CSP Mac Turbo.app"
```

#### 更新

每次打开面板，它会去 GitHub 看有没有新版，有就自动装好，CSP 里的插件也一起更新。重启 CSP 后生效。

### 开发

编译需要一个受支持的 CLIP STUDIO PAINT 和 Xcode 命令行工具（`xcode-select --install`）。如果 CSP 不在 `/Applications/CLIP STUDIO 1.5`，把 `CSP_BINARY` 设为它的可执行文件路径。

```bash
./build_app.sh         # 带插件的面板
./build_dmg.sh         # 安装包和自动更新用的压缩包，另需 rsvg-convert 和 uv
tools/test.sh          # 把每一处替换与 CSP_BINARY 那份 CSP 自己的代码对比
tools/test_update.sh   # 用本机的发布页试装好的和坏的新版
./build.sh dev         # 加入性能分析和笔触基准测试
./switch.sh off        # 命令行总开关；也可以用 on
```

更多资料：[设计 CSP 插件的方法](docs/plugin-guide.zh-CN.md)、[实测与方法选择](docs/research.zh-CN.md)、[安卓平板](docs/android.zh-CN.md)。

颜料混色参考了 [spectral.js](https://github.com/rvanwijnen/spectral.js)（[MIT](licenses/spectral.js.txt)）。
