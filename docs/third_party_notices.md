# 第三方声明

## JSON for Modern C++

启动器更新模块使用 nlohmann/json v3.11.3，采用 MIT License。源码、完整许可和固定版本来源见 [third_party/nlohmann](../third_party/nlohmann/README.md)。

## Lucide Icons

对白音量提示中的喇叭轮廓参考了 Lucide Icons 的 `volume-2` 图标语义与造型。程序不打包或加载 SVG 文件，而是在运行时使用基础矢量几何绘制可缩放轮廓。

Lucide Icons Copyright Lucide Contributors，采用 [ISC License](https://github.com/lucide-icons/lucide/blob/main/LICENSE)。项目与图标说明见 [Lucide README](https://github.com/lucide-icons/lucide/blob/main/README.md)。

## SDL3

启动器与游戏内的标准布局手柄支持使用 SDL 3.4.20。来源和 zlib 许可证见 [third_party/sdl](../third_party/sdl/LICENSE.txt)，发布包保留完整许可。

## OpenVR

SteamVR 模式使用 Valve OpenVR SDK v2.5.1 的头文件与 x86 loader，采用 BSD 3-Clause 许可。[来源与校验值](../third_party/openvr/README.md) · [许可证](../third_party/openvr/LICENSE)

发布包在 `pal4_inject` 下保留 `OPENVR_LICENSE.txt`。
