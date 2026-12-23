# 历史遗留：旧版 Hitboard Air

这里是旧版内容，只作存档，不再更新。当前项目见[主 README](../README.md)。

| 目录 | 内容 |
| --- | --- |
| [01_刷机](./01_刷机) | Raspberry Pi Pico 固件 |
| [02_3D_Files](./02_3D_Files) | 旧外壳的替换打印件 |
| [蓝牙全磁轴版](./蓝牙全磁轴版) | 旧的 ESP32-S3 蓝牙固件 |
| [磁轴外壳_KS20_勿用](./磁轴外壳_KS20_勿用) | 按 KS-20 磁轴画的外壳，已作废，请勿打印 |

## 固件

用于 Hitboard Air 改装的 Pico 和 ESP32-S3 固件。整机项目源自 [vivijie/Hitboard](https://github.com/vivijie/Hitboard)。

| 开发板 | 固件 | 说明 |
| --- | --- | --- |
| Raspberry Pi Pico RP2040 | [GP2040-CE SOCD 修复版](./01_刷机/GP2040/GP2040-CE_0.7.12_HitboardAir_Pico_SOCD.uf2) | [刷机、源码补丁与重建](./01_刷机/GP2040/README.md) |
| ESP32-S3-N16R8 | [蓝牙全磁轴版](./蓝牙全磁轴版/firmware/HitboardAir-S3-N16R8.bin) | [刷写、校准与源码构建](./蓝牙全磁轴版/firmware/刷写与校准.md) |

## 3D 打印补件

[对称磁吸快拆版左上功能键小板](./02_3D_Files/对称版_磁吸快拆/README.md)适配 6 × 6 × 4.3 mm 轻触开关。两颗开关各有独立底托，中间留有焊线通道。

[对称磁吸快拆版机械轴 04 齐平半球上框](./02_3D_Files/对称版_磁吸快拆/04_齐平半球上框.md)提供硬朗、圆润整件和 A1 mini 分体打印件。
