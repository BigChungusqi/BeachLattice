# BeachLattice

Beachhead 2000 游戏资源查看器 —— 浏览、检查和导出游戏中的纹理、调色板、精灵动画与 3D 模型资源。

> 原作者：bigchungusqi

## 当前架构（Win32 版）

**本版本已完全移除 Qt 与 ui-template**，改为：

- **UI**：原生 Win32 API（菜单 / 列表框 / 自绘预览 / 属性面板 / 日志 / 状态栏 / 拖放）
- **3D 渲染**：ortiz-software-renderer 的纯软件光栅化管线（`Rasterizer::drawTriangles` + 深度缓冲 + 透视校正 + 纹理采样），经 `src/render3d.*` 桥接 `.3D` 数据
- **资源解析**：`src/texparser.*`、`src/modelparser.*`，纯标准 C++，无第三方依赖
- **图像**：`src/bl_types.*` 自研 RGBA8888 图像类型，内置无 zlib 依赖的 PNG 编码器
- **构建**：CMake + Ninja + MinGW-w64 GCC，**不需要 Qt、SDL2、OpenGL、MSVC**

旧的 Qt 源码完整保留在 `_legacy_qt/`，如需回退可直接取用。

## 功能

- 纹理：`CLUT / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP`，自动匹配 PAL/CLUT
  - TMAP32 按网页版 `exe/web3d/bhres.js` 的解码：像素在文件末尾（前有标签容器头），字节序 ARGB（A,R,G,B），与 `exe/tools/gen_world_models.py` 逐像素一致；旧实现的"从偏移 0 读 + BGRA"是错的，已修正
- 调色板：`PAL`，文件列表以 `[+] / [?] / [!]` 标注状态
- 精灵：`SPR`（旧式图集 + Bh.exe 标签容器 RLE），逐帧浏览
- 3D：`.3D` 模型解析、实例展开、贴图表（TextureMap/ReflectanceMap/Clut 状态）、ortiz 软件渲染预览、鼠标旋转 / 滚轮缩放 / 线框模式
- 导出：预览帧 → PNG；`.3D` → OBJ + MTL + 纹理 PNG
- 操作：单文件打开、整目录扫描、拖放文件/文件夹、**中英双语界面**（默认中文，菜单「语言 → 当前：中文」点击切换英文，菜单、属性、状态栏、对话框、About 全量本地化）
- **特效动画播放**：9 组特效（flash/blood/fire/tracer/dirt/groundex/explosion/water/smoke）按网页版 `exe/web3d/fxpreview.html` 的 FX 表播放——**每组独立 fps**（16–30）与锚点（center/bottom），`frame = floor(clock*fps) % frames`。预览区下方有播放条：播放/暂停、上一帧/下一帧、速度档位（0.25×–4×）、帧号显示；空格键播放/暂停。解析器漏判的帧数（如 BlackSmoke 5400px/帧高90 = 60 帧）由 FX 表补全并按帧高裁切。
- **图片缩放**：三种模式——适应窗口 / 实际大小 1:1 / 自由倍率（0.05×–64×）。滚轮以光标为中心缩放并可拖动平移查看局部；视图菜单有放大/缩小/适应窗口/实际大小，状态栏实时显示缩放百分比。调色板页与 3D 页也各有对应预览方式，互不干扰。
- **分页预览**：每种文件用专属预览界面——纹理类显示图像、CLUT/PAL 显示调色板色块网格、3D 显示软件渲染模型；文件内含多个子项时自动分页，预览区顶部有 `< 页码/标题 >` 导航条，支持按钮和键盘 ←→ / PageUp/PageDown / Home/End 翻页。TMAP8/SPR 按动画帧分页（实测 Blood 10 帧、Explosion 32 帧）、PAL 按调色板分页、`.3D` 为"全部对象"+每对象各一页（Beachhead.3D 共 195 页、ShapeData2 共 11 页）。
- **文件打开检索**：「打开文件」对话框按游戏资源类型提供 11 个过滤项——全部资源 / CLUT / PAL / RGB / RMAP8 / TMAP8 / TMAP32 / HMAP / SPR / 3D / 所有文件，直接按类型检索筛选。
- **资源白名单**：只加载属于 Beachhead 2000 的游戏资源——9 种已知格式（CLUT/RGB/RMAP8/TMAP8/TMAP32/HMAP/PAL/SPR/.3D）以及无扩展名的 3D 模型数据（如 `ShapeData2`）。`wav / exe / dll / ini / log` 和 `level_XX` 关卡脚本一律拒绝（扫描时跳过、打开/拖放时提示）。实测游戏目录 79 个资源全部纳入，无遗漏无误伤。

## 构建

需要：CMake、Ninja、MinGW-w64 GCC（本项目用 VSCodium 自带的 `D:/Program Files/VSCodium/mingw64`）。

```bat
set PATH=D:\Program Files\VSCodium\mingw64\bin;D:\Program Files\VSCodium;D:\Program Files\CMake\bin;%PATH%
cmake -S . -B build_win -G Ninja -DCMAKE_BUILD_TYPE=Release
ninja -C build_win
build_win\BeachLattice.exe
```

`ortiz-software-renderer` 的 SDL2 依赖由 `src/ortiz_compat/SDL.h` 提供最小替身（仅 `Uint32` / `SDL_MapRGB` / `SDL_GetTicks`），核心管线不链接 SDL2。数学常量通过编译宏注入，未修改上游源码。

## 已知限制

- ortiz 的像素管线使用 gamma 校正 LUT，颜色表现与原 Qt 版自研光栅器略有差异
- HMAP 的地形调色板仍是代码生成的近似色，不是游戏原始调色板
- 3D 实例的 Translate/Rotate/Scale 已解析保存，但渲染时尚未应用变换矩阵
