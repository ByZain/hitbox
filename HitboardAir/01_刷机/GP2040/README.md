# Hitboard Air Pico 固件

[下载 SOCD 修复版](./GP2040-CE_0.7.12_HitboardAir_Pico_SOCD.uf2)，适用于 Raspberry Pi Pico RP2040。基于 GP2040-CE v0.7.12，默认 GP2、GP14 为「上」，GP3 为「下」，SOCD 为「中立」。

网页版本号为 `v0.7.12-hitboardair-socd`。UF2 的 SHA-256 为 `06cad9b16f5ad31ac7dc6155289965a9e9cb1689809c3ad67f70d2bd6c55e672`。

## 刷机与验收

1. 已配置过的设备，先在网页配置的「备份与恢复」中导出设置。
2. 按住 BOOTSEL 键接入 USB，将修复版 UF2 拖入 `RPI-RP2`。设备会自动重启并读取原有设置。
3. 在当前配置档核对 GP2、GP14 为普通「上」，GP3 为「下」，SOCD 为「中立」。修改后保存并重启。
4. 在手柄测试器分别验证 GP2＋GP3、GP14＋GP3。每组先上后下、先下后上各测一次。双键保持时回中，松开任一键时恢复仍按住的方向。方向键模式为左摇杆或右摇杆时，同时检查十字键输出。

原版 [Pico UF2](./GP2040-CE_0.7.12_Pico.uf2) 可按同样步骤刷回。

## 修复内容

0.7.12 会把自定义组合里的方向同时分配给当前方向键模式和独立数字十字键。方向键模式选为左摇杆或右摇杆时，SOCD 只清理摇杆方向，组合产生的十字键方向仍会输出。修复后，单独设置的「上」和组合中的「上」都跟随当前方向键模式，应用同一套 SOCD 清理。

「数字/方向键 上」固定输出数字十字键，「DDI 上」用于双方向输入插件，「左摇杆 Y- (上)」直接控制左摇杆。双上键布局请选择普通「上」。

## 重建固件

构建使用 Pico SDK 2.1.1、Arm GNU Toolchain 14.2.Rel1、CMake、Ninja、Node.js 和 Python 3.12。设置 `PICO_SDK_PATH` 后，从本目录运行以下命令。 [上游构建文档](https://gp2040-ce.info/development/build-environment/)

```powershell
git clone --recursive --branch v0.7.12 https://github.com/OpenStickCommunity/GP2040-CE.git gp2040-ce
git -C gp2040-ce rev-parse HEAD
git -C gp2040-ce apply --check ../hitboardair-pico-socd.patch
git -C gp2040-ce apply ../hitboardair-pico-socd.patch
git -C gp2040-ce commit -am "Fix Hitboard Air GP14 SOCD routing"
git -C gp2040-ce tag -a v0.7.12-hitboardair-socd -m "Hitboard Air GP14 SOCD fix"
npm.cmd --prefix gp2040-ce/www ci
npm.cmd --prefix gp2040-ce/www run build
$constraint = New-TemporaryFile
Set-Content -LiteralPath $constraint.FullName -Encoding ascii 'setuptools==80.9.0'
$env:PIP_CONSTRAINT = $constraint.FullName
$pythonPath = (py -3.12 -c 'import sys; print(sys.executable)').Trim()
cmake -S gp2040-ce -B gp2040-ce/build -G Ninja -DPICO_BOARD=pico -DGP2040_BOARDCONFIG=Pico -DCMAKE_BUILD_TYPE=Release "-DPython3_EXECUTABLE=$pythonPath" -DSKIP_WEBBUILD=TRUE -DSKIP_SUBMODULES=TRUE
cmake --build gp2040-ce/build
```

上游提交应为 `0014e4ae2a312332e2582f6708dcc7d6bec5de8c`。构建完成后，将输出的 Pico UF2 以修复版文件名保存。上游许可随固件提供。 [MIT 许可证](./GP2040-CE-LICENSE.txt)
