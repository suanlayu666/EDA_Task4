# 电子设计协会软件培训第四题

**项目状态 · 双通道 DAC 信号源功能已接入。** 本项目基于 KF56-10 冠军开发板、STM32F407ZGT6 和板载 ILI9341 电阻触摸屏，使用 STM32CubeMX、HAL、VS Code、CMake 和 Arm GNU Toolchain。支持双路波形输出、触摸调参、CH1 ADC 回采自检和双路扫频。

## 功能与操作

上电进入信号源主界面。首次出现触摸校准提示时，依次点按屏幕上的校准点。通过 `CH1` 和 `CH2` 选择要编辑的通道，点参数进入输入界面。

| 功能 | 操作与显示 |
| --- | --- |
| 定频波形 | 选择正弦波、方波、三角波或锯齿波，频率设定范围为 1 Hz～200 kHz。 |
| 幅度与偏置 | 调整峰峰值和直流偏置。两者联动限幅，使波形的目标电压落在 DAC 可用输出范围内。 |
| 方波与占空比 | 调整方波高电平所占比例。定频输出根据计时计划安排翻转时刻，高频窄脉冲的实际幅度与形状以示波器为准。 |
| 双路与相位 | 两路共享定频时基，可分别设置波形、电压和方波占空比，并设定 CH2 相对 CH1 的相位。 |
| ADC 自检 | 接好 CH1 回采跳线后按 `TEST`，查看实测频率、峰峰值、偏置及判定。按 `RETEST` 重新采集。 |
| 双路扫频 | 按 `SWEEP` 进入扫频页，设置起止频率、时长和模式，按 `START` 开始，按 `STOP` 停止。 |

## 硬件接口

| 功能 | 开发板接口 | 外设 |
| --- | --- | --- |
| CH1 模拟输出 | **P8-30 / PA4** | DAC_OUT1 |
| CH2 模拟输出 | **P8-29 / PA5** | DAC_OUT2 |
| CH1 自检回采 | **P8-30 → P8-32 / PA6** | ADC1_IN6 |
| 屏幕与触摸 | 板载 LCD | ILI9341 / FSMC、电阻触摸 |
| 烧录与调试 | ST-LINK / SWD | PA13 SWDIO、PA14 SWCLK |

示波器使用高阻输入，与开发板共地。测 CH2 前断开 J4 的 4–5 跳帽，避免板上共用的 `STM_ADC` 支路影响输出。仅在进行 CH1 回采自检时接上 PA4→PA6 跳线，两路 DAC 输出各自接到示波器通道。

## 构建与烧录

在 VS Code 打开项目根目录并选择 `Release` 预设。命令行环境需在 `PATH` 中提供 CMake、Ninja 和 `arm-none-eabi-gcc`。

```sh
cmake --preset Release
cmake --build --preset Release
```

使用 STM32CubeProgrammer 经 ST-LINK / SWD 烧录并校验 `build/Release/Fourth_Task.elf`。源码调试时将两条命令的预设改为 `Debug`，产物位于 `build/Debug/Fourth_Task.elf`。

## 验证与实测边界

首次上板可用 **1 kHz、2 Vpp、1.65 V 偏置**检查四类定频波形。两路设为同频正弦后可检查相位，90° 对应四分之一周期。接上回采跳线后运行自检，并连续执行重测。

双路正弦已在 9,999、10,000、10,001、11,000、20,000 Hz 做过实板回归，期间补数迟到、DMA 失步、传输错误及 DAC 欠载计数均为零。10 kHz 回采自检实测约 **10,000.536 Hz、2.000 Vpp、1.647 V 偏置**。双路混合波形和扫频仍需按应用设置逐项验证。

200 kHz、50% 方波的每个平台仅有 2.5 µs。板上 DAC 的模拟建立时间会使边沿变缓、平台缩短，窄脉冲的幅值也可能下降。验收高频波形时，同时记录实际 Vpp、边沿时间和占空比。

## 代码结构

| 路径 | 职责 |
| --- | --- |
| [App/](App/) | 应用调度、触摸输入、参数编辑和显示 |
| [Services/generator.c](Services/generator.c) | 双路波形计划、电压码生成、幅度偏置控制和扫频 |
| [Services/self_test.c](Services/self_test.c) | 启动 CH1 回采、管理采集状态并判定测量结果 |
| [Algorithm/](Algorithm/) | 波形计算、边沿时序、扫频轨迹、时域与频谱测量 |
| [BSP/WaveOut/](BSP/WaveOut/) | TIM6 TRGO 触发双路 DAC，DMA 更新电压码和定时器 ARR |
| [BSP/AdcCapture/](BSP/AdcCapture/) | TIM2 触发 ADC1，DMA 采集 CH1 回采样点 |
| [BSP/Screen/](BSP/Screen/) | LCD 驱动、触摸与校准 |
| [Core/](Core/) / [Fourth_Task.ioc](Fourth_Task.ioc) | CubeMX 外设配置、生成代码和中断入口 |
