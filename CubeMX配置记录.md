# Fourth Task CubeMX 配置记录

本文件记录 Fourth_Task 工程的 CubeMX 配置基线，便于重新配置、检查生成代码和追溯后续外设变更。实施过程与测试结果另见《开发日志.md》。

初始记录：2026年11月30日；最近更新：2026年12月1日。

核对依据：Fourth_Task.ioc、Core/Src/main.c、Core/Src/fsmc.c、Core/Src/gpio.c 及当前屏幕驱动。

## 1 工程与配置状态

| 项目 | 当前值 |
|---|---|
| 开发板 | KF56-10 |
| MCU | STM32F407ZGT6，LQFP144 |
| CubeMX | 6.18.1 |
| STM32Cube 固件包 | STM32Cube FW_F4 V1.28.3 |
| 工具链 | CMake、GCC，VS Code 开发 |
| 外设初始化 | 独立 .c/.h 文件 |
| 保留用户代码 | 开启 Keep User Code |

| 配置项 | 状态 |
|---|---|
| RCC、SYS、SysTick | 已配置，已核对生成代码 |
| FSMC 显示接口、PB15 背光 | 已配置，已核对生成代码 |
| 电阻触摸、EEPROM 软件总线 | 由手写驱动初始化，CubeMX 中保留引脚 |
| DAC、波形定时器、输出 DMA | 功能四CubeMX配置及生成代码已核对通过；双路输出见第 13 节 |
| ADC、采样定时器、采集 DMA | PA6、TIM2、DMA2 Stream0 |

配置核对通过与编译通过不等同于实物验证通过。显示、触摸、EEPROM 和实际频率的上板结果以开发日志中的实测记录为准。

## 2 系统时钟

### CubeMX 配置

在 System Core → RCC 中，HSE 选择 Crystal/Ceramic Resonator。

| 参数 | 当前值 |
|---|---|
| HSE 输入 | 8 MHz，与板载晶振一致 |
| PLL Source | HSE |
| PLLM | 8 |
| PLLN | 336 |
| PLLP | 2 |
| PLLQ | 4，当前未启用对应外设 |
| System Clock Source | PLLCLK |
| AHB Prescaler | /1 |
| APB1 Prescaler | /4 |
| APB2 Prescaler | /2 |
| 电源调压等级 | Scale 1 |
| Flash Latency | 5 |

```text
HSE 8 MHz ÷ 8 × 336 = VCO 336 MHz
VCO 336 MHz ÷ 2 = SYSCLK 168 MHz
```

| 时钟 | 当前频率 |
|---|---:|
| SYSCLK、HCLK、CPU | 168 MHz |
| APB1 总线 PCLK1 | 42 MHz |
| APB1 定时器 | 84 MHz |
| APB2 总线 PCLK2 | 84 MHz |
| APB2 定时器 | 168 MHz |

PLLQ 当前分支为 336/4=84 MHz，未作为已经配置好的 48 MHz 外设时钟使用。以后启用 USB 等相关功能时再核对该分支；若需要 48 MHz，VCO 为 336 MHz 时可配置 Q=7。当前灰显时不需要为修改它额外启用外设。

生成代码核对：PLLSource 为 RCC_PLLSOURCE_HSE；PLLM=8、PLLN=336、PLLP=DIV2；stm32f4xx_hal_conf.h 中 HSE_VALUE=8000000U。

## 3 SYS 与中断

| 项目 | 当前配置 |
|---|---|
| Debug | Serial Wire |
| SWDIO、SWCLK | PA13、PA14 |
| HAL Timebase | SysTick |
| NVIC 分组 | NVIC_PRIORITYGROUP_4 |
| SysTick 抢占优先级 | 15 |

当前屏幕不使用 DMA 或 EXTI 中断。微秒延时使用 DWT，由 Screen_DelayInit() 启用，不额外占用通用定时器。

## 4 FSMC 显示接口

### 模式与控制参数

配置入口：Connectivity → FSMC → NOR Flash/PSRAM/SRAM/ROM/LCD。

| 参数 | 当前配置 |
|---|---|
| Chip Select | NE4 |
| Memory Type | LCD Interface；生成代码为 FSMC_MEMORY_TYPE_SRAM |
| Bank | FSMC_NORSRAM_BANK4 |
| LCD Register Select | A6 |
| Memory Data Width | 16 bits |
| Data/Address Multiplex | Disable |
| Write Operation | Enable |
| Extended Mode | Enable |
| Burst Access、Write Burst | Disable |
| Wait Signal、Asynchronous Wait | Disable |
| Wrap Mode | Disable |
| Access Mode | A |

目前只启用 LCD 的 NE4，不启用板载 SRAM 的 NE3，不分配额外地址线。

### 读写时序

下表按 CubeMX 中的十进制参数值记录，适用于当前 HCLK=168 MHz 的配置基线。

| 字段 | 普通／读 Timing | 扩展／写 ExtTiming |
|---|---:|---:|
| Address Setup Time | 15 | 15 |
| Address Hold Time | 15 | 15 |
| Data Setup Time | 96 | 16 |
| Bus Turn Around Duration | 0 | 0 |
| Clock Division | 16 | 16 |
| Data Latency | 17 | 17 |
| Access Mode | A | A |

Clock Division、Data Latency 在当前异步非突发模式下不作为显示时钟分频使用。以上时序是保守起点，尚未认定为实测最优值。

应生成：

```c
hsram4.Init.ExtendedMode = FSMC_EXTENDED_MODE_ENABLE;
Timing.DataSetupTime = 96;
Timing.BusTurnAroundDuration = 0;
ExtTiming.DataSetupTime = 16;
ExtTiming.BusTurnAroundDuration = 0;
HAL_SRAM_Init(&hsram4, &Timing, &ExtTiming);
```

### 引脚

| LCD 信号 | MCU 引脚 |
|---|---|
| D0 | PD14 |
| D1 | PD15 |
| D2 | PD0 |
| D3 | PD1 |
| D4～D12 | PE7～PE15，依次对应 |
| D13～D15 | PD8～PD10，依次对应 |
| NOE | PD4 |
| NWE | PD5 |
| NE4 | PG12 |
| A6 | PF12 |

上述引脚统一使用 AF12 FSMC、Alternate Function Push Pull、No Pull、Very High Speed。

命令地址为 0x6C00007E，数据地址为 0x6C000080。屏幕 RESET 接板上公共复位网络，没有额外配置运行期复位 GPIO。

## 5 背光 GPIO

配置入口：PB15 → GPIO_Output，再进入 System Core → GPIO。

| 参数 | 当前值 |
|---|---|
| 引脚 | PB15 |
| User Label | LCD_BL |
| 初始输出 | High |
| Mode | Output Push Pull |
| Pull | No Pull |
| Speed | Low |

生成宏为 LCD_BL_Pin、LCD_BL_GPIO_Port；MX_GPIO_Init() 先设置初始高电平，再配置输出模式。

## 6 触摸和 EEPROM 保留引脚

当前采用电阻触摸软件串行通信与 EEPROM 软件 I²C。下列引脚在 CubeMX 中未分配，初始化由 BSP/Screen/touch.c 与 iic.c 完成。

| 用途 | 引脚 | 驱动配置 |
|---|---|---|
| T_SCK | PB0 | 推挽输出，初始低 |
| T_MOSI | PF11 | 推挽输出，初始低 |
| T_CS | PC13 | 推挽输出，初始高 |
| T_PEN | PB1 | 上拉输入，按下为低 |
| T_MISO | PB2 | 上拉输入 |
| EEPROM SCL | PB8 | 开漏输出，使用板载上拉 |
| EEPROM SDA | PB9 | 开漏输出，使用板载上拉 |

- 不为这些引脚启用硬件 SPI、I2C1、触摸 EXTI 或其他复用功能。
- 特别避免额外 FSMC 地址线占用 PF11。
- PB2 还涉及 BOOT1，保持开发板正常从 Flash 启动的跳帽设置。
- EEPROM 校准记录使用地址 200～213；地址 255 为原移植包兼容性保留。

以下是驱动参数，不属于 CubeMX 参数，集中于 BSP/Screen/screen_config.h：

| 参数 | 当前值 |
|---|---:|
| SCREEN_DISPLAY_DIRECTION | 0，竖屏 |
| SCREEN_TOUCH_PERIOD_MS | 15 ms |
| SCREEN_STATUS_PERIOD_MS | 50 ms |
| SCREEN_TOUCH_FILTER_SAMPLES | 5 |

屏幕方向改变后，旧方向的校准记录失效，需要重新校准。实物为电容触摸时，应替换触摸驱动，不能直接沿用此分支。

## 7 代码生成与接入检查

1. 保存 Fourth_Task.ioc，再执行 Generate Code。
2. 检查 Core/Src/fsmc.c 中 Bank4、16 位、Extended Mode 和两组时序。
3. 检查 Core/Src/gpio.c 中 PB15 初始高电平。
4. 检查 stm32f4xx_hal_conf.h 已开启 HAL_SRAM_MODULE_ENABLED。
5. 检查生成的 CMake 包含 fsmc.c、stm32f4xx_hal_sram.c、stm32f4xx_ll_fsmc.c。
6. 检查 main.c 保留用户区的 app.h、App_Init()、App_Process() 调用。
7. 检查根 CMake 保留 BSP 与 App 子目录接入。
8. 重新 Configure、Build，然后进行对应的上板检查。

当前初始化顺序：

```text
HAL_Init → SystemClock_Config
    → MX_GPIO_Init → MX_FSMC_Init
    → App_Init
        → Screen_DelayInit → LCD_Init → LCD_Display_Dir
        → Touch_Init → UI_Init
    → 主循环 App_Process
```

LCD 驱动使用第四题提供的 lcd.c、lcd.h、FONT.H，底层已经适配 HAL，不再覆盖 CubeMX 生成的 FSMC 时序。

## 8 后续配置待办

以下同时记录已启用资源与后续规划；已启用不代表实物验收通过。

| 功能 | 计划资源 | 状态 |
|---|---|---|
| 第一路 DAC | PA4 / DAC_OUT1 | 已配置，单路代码已接入 |
| 第二路 DAC | PA5 / DAC_OUT2 | 已配置并生成初始化；双路输出启动代码待适配 |
| 波形更新时钟 | TIM6 TRGO | 已配置；平滑波形固定间隔，方波按边沿变间隔 |
| 输出 DMA | DAC1：Stream5/Ch7；TIM6_UP：Stream1/Ch7；均为DMA1半字循环 | 已配置，512对电压/ARR数据分半更新 |
| 自回采输入 | PA6 / ADC1_IN6 | 已配置 |
| ADC 采样时钟 | TIM2 TRGO | 待配置 |
| 采集 DMA | 计划 DMA2 Stream0 Channel0 | 待配置 |

每个功能开始实施时，再依据实际驱动方案补充参数，并同步核对触发源、DMA 映射与引脚冲突。PA5 用于第二路输出前，需要断开 J4 上与电位器、触摸实验点或 PA4 的连接。

## 9 配置变更记录

| 日期 | 配置变更 | 核对结果 |
|---|---|---|
| 2026年11月30日 | 改用 HSE 8 MHz，PLL 输出 168 MHz | ioc 与生成代码一致 |
| 2026年11月30日 | 配置 FSMC NE4、A6、16 位，开启扩展模式，设置独立读写时序 | ioc 与生成代码一致 |
| 2026年11月30日 | 配置 PB15 背光，保留软件触摸和 EEPROM 引脚 | 已核对代码 |
| 2026年11月30日 | 建立本配置记录文档 | 后续新增外设时持续更新 |
| 2026年11月30日 | 单路DAC、TIM6、DMA配置核对与功能一代码接入 | 生成代码已核对，Debug/Release编译通过；实物待测 |

2026年12月1日：补充第12节功能四双路DAC与DMA配置教程；本次只更新配置记录，当前ioc和程序仍为单路版本，未进行双路生成或上板验收。

后续记录格式：日期、功能、修改参数、修改原因、生成代码核对结果、实测结果。未实测的内容明确标记为待验证。

## 10 功能一 四种波形输出配置方案

记录日期：2026年11月30日。

状态：已核对当前 Fourth_Task.ioc 与生成代码，DAC1、TIM6、DMA1 Stream5及Stream1已启用；功能一代码已接入。本文区分CubeMX初始值和业务启动后的运行值；尚未连接实物测量。

### 10.1 阶段范围与资源

功能一包括正弦、方波、三角、锯齿，频率设置、采样方案与每周期点数自适应，以及切换过程的连续性。先完成单路固定参数输出，再逐步扩展；初始配置不是全频段验收结论。

| 功能 | 本阶段资源 |
|---|---|
| 输出 | PA4 / DAC_OUT1 |
| DAC 触发 | TIM6 TRGO |
| 定时器时钟 | 84 MHz，来自当前 APB1 定时器时钟 |
| DMA 请求 | DAC1搬电压；另加TIM6_UP搬ARR，见第11节 |
| DMA 映射 | 电压：DMA1 Stream5 Channel7；ARR：DMA1 Stream1 Channel7 |
| 输出数据寄存器 | DAC DHR12R1，12 位右对齐 |
| 样点存储 | uint16_t，DMA 可访问的 SRAM |
| 运行缓冲 | 512对电压码/ARR值，分成两个256对半区 |
| CubeMX初始采样率 | 100 kHz；业务启动后改为2 MS/s，见10.7 |
| 初始波形频率 | 1 kHz |
| 初始峰峰值、偏置 | 2.0 V、1.65 V，理论范围 0.65～2.65 V |

PA5 第二路保持待配置。显示、触摸、EEPROM、SWD 与 SysTick 使用当前配置。

### 10.2 DAC 与 PA4

进入 Analog → DAC，选择 OUT1 Connected to external pin；不同版本界面可能表述为使能通道 1 外部输出。

| 参数 | 设置 |
|---|---|
| Channel 1 / OUT1 | Enable，连接外部引脚 PA4 |
| Trigger | Timer 6 Trigger Out event / TIM6 TRGO |
| Output Buffer | Disable，先沿用原例程方案 |
| Noise / Triangle / Wave Generation，若显示 | None / Disable |
| Channel 2 | 本阶段不启用 |

PA4 由 DAC 功能配置为 Analog、No Pull，不选择 GPIO_Output、定时器 PWM 或普通 GPIO Alternate Function。

关闭片内输出缓冲后，输出阻抗和探头电容会影响幅度、建立时间与高频波形。初次使用高阻示波器输入与 10 倍探头，后续结合负载和输出范围重新评估缓冲方案，不能假定关闭缓冲就能满足 200 kHz 质量指标。

12 位右对齐在运行期以 DAC_ALIGN_12B_R 传给 HAL 启动接口；若 CubeMX 页面没有该选项，不需要另找 GPIO 设置代替。

### 10.3 TIM6

进入 Timers → TIM6，选择 Activated；若显示时钟源选项，选择 Internal Clock。

| 参数 | 初始值 |
|---|---|
| Prescaler / PSC | 0 |
| Counter Mode | Up |
| Counter Period / ARR | 839 |
| Auto-reload Preload | Enable |
| Trigger Event Selection / TRGO | Update Event |
| Master/Slave Mode，若显示 | Disable |
| TIM6 更新中断 | 不启用 |
| TIM6 Update DMA request | 不添加 |

```text
Fs = 84,000,000 / [(PSC + 1)(ARR + 1)]
   = 84,000,000 / 840
   = 100,000 samples/s

固定单周期表：fout = Fs / N = 100,000 / 100 = 1,000 Hz
```

TIM6 通过内部 TRGO 触发 DAC，不需要将定时器信号输出到外部引脚。TRGO 不依赖定时器更新中断。

### 10.4 DAC DMA

在 DAC → DMA Settings 中 Add 一条 DAC1 请求，或在 DMA 配置页确认对应请求。

| 参数 | 本阶段设置 |
|---|---|
| Request | DAC1 |
| Stream / Channel | DMA1 Stream5 / Channel7 |
| Direction | Memory to Peripheral |
| Mode | Circular |
| Peripheral Increment | Disable |
| Memory Increment | Enable |
| Peripheral Data Alignment | Half Word，16 位 |
| Memory Data Alignment | Half Word，16 位 |
| Priority | Very High |
| FIFO | Disable，先使用直接模式 |
| Memory / Peripheral Burst，若显示 | Single |

数组是 uint16_t 时，内存和外设宽度都按 Half Word 配置，DMA 长度表示样点数量，不是字节数。100 点传输长度为 100，数组占 200 字节。

HAL_DAC_Start_DMA() 的 pData 形参为 uint32_t 指针，并不自动把传输宽度改成 Word。调用时传递的地址、对齐与 DMA 配置必须一致。静态 uint16_t 数组可显式使用 4 字节对齐，存放于普通 SRAM；不要使用返回后失效的局部数组或 CCM RAM。

后续双通道打包到 DHR12RD 时，数据变为 uint32_t，内存和外设宽度均改为 Word，由 BSP 实现双通道寄存器启动。此处的单路 Half Word 与此前双路规划属于不同阶段，不混合使用。

### 10.5 NVIC

| 项目 | 设置 |
|---|---|
| NVIC 分组 | 保持 NVIC_PRIORITYGROUP_4 |
| DMA1 Stream1 / Stream5 global interrupt | Enable；Stream1运行时只启用错误中断 |
| DMA1 Stream1 / Stream5 抢占优先级 | 均为0；高于SysTick的15 |
| 子优先级 | 0 |
| TIM6 global interrupt | 本阶段不启用 |
| SysTick 抢占优先级 | 保持 15 |

DMA 中断用于半传输、全传输和错误事件，不逐点进入中断。静态单周期表主要由硬件循环；动态 DDS 再在约定期限内准备可写半缓冲。后续若启用 DAC 欠载中断，需要单独处理其共享向量和 HAL 回调。

### 10.6 生成后检查

1. 保存 ioc 并 Generate Code。
2. 确认新增 dac.c/.h、tim.c/.h、dma.c/.h，实际拆分以 CubeMX 生成为准。
3. dac.c 中通道 1 的触发源为 DAC_TRIGGER_T6_TRGO，输出缓冲为 DAC_OUTPUTBUFFER_DISABLE，PA4 为模拟无上下拉。
4. tim.c 中 TIM6 的 Prescaler=0、Period=839、AutoReloadPreload=ENABLE，MasterOutputTrigger=TIM_TRGO_UPDATE。
5. DAC DMA 为 DMA1_Stream5、DMA_CHANNEL_7、MemoryToPeripheral、Circular、内存递增、内存和外设均 Half Word。
6. DAC MSP 初始化中将该 DMA handle 链接到 DAC 的 DMA_Handle1。
7. DMA1 Stream5和Stream1 IRQ均已使能，分别调用对应HAL_DMA_IRQHandler；TIM6_UP句柄链接到htim6.hdma[TIM_DMA_ID_UPDATE]。
8. main 中先完成 MX_DMA_Init，再进行需要 DMA handle 的 MX_DAC_Init；GPIO、FSMC、TIM6 初始化都应在业务启动之前完成。MX_TIM6_Init 不应在业务准备前直接开始计数。
9. HAL 配置及生成的 CMake 包含 DAC、TIM、DMA 的必要驱动，保留现有 FSMC 和 App/BSP 接入。

示例初始化结构，具体外设顺序以依赖关系为准，避免重复添加 CubeMX 已生成的调用：

```text
HAL_Init → SystemClock_Config
    → MX_GPIO_Init → MX_DMA_Init
    → MX_FSMC_Init → MX_DAC_Init → MX_TIM6_Init
    → App_Init
```

CubeMX 只生成外设初始化，运行期仍需建立波形数组、预装首个数据、启动 DAC DMA，最后启动 TIM6。仅勾选外设不会自动输出波形。

### 10.7 当前软件运行参数与公式

业务启动链路：App_Init → Generator_Init → WaveOut_Init → WaveOut_Start。启动前预装第一对电压和ARR，再开启两路DMA，最后启动TIM6。

| 项目 | 当前运行实现 |
|---|---|
| TIM6时钟/PSC | 84 MHz / 0，运行中不改PSC |
| CubeMX初始ARR | 839，仅为初始化值 |
| 正弦、三角、锯齿 | ARR固定41，2 MS/s；DDS相位累加取样 |
| 方波 | DMA按高低持续时间更新ARR，稳态边沿单步切换 |
| 公式表 | 两份1024点备用/生效表，表数据共4 KB |
| DMA数组 | 电压512个uint16_t，ARR 512个uint16_t，各1024 B |
| 半区 | 256对；两路DMA均离开该半区后才允许重填 |
| 默认参数 | 1 kHz正弦、2 Vpp、偏置1.65 V、方波占空比50% |
| 波形切换 | 原32点短过渡保留；不停止DAC、TIM6或DMA |

电压关系V=Offset+Vpp/2×w，12位端点近似码D=round(V/Vref×4095)。参考电压暂取3.3 V，软件保护范围0.1～3.2 V，实际范围和精度须实测。正弦/三角使用公式码表并线性插值，锯齿直接按线性相位取值并单步回落。

三种非方波使用K=round(f/Fs×2^32)，相位P=P+K，32位溢出回绕。方波使用N=round(Ftim/f)、Nh=round(N×Duty/100)、Nl=N−Nh；周期计数和高低计数一次计算，避免分别舍入导致周期改变。

例如200 kHz、5%：N=420、Nh=21、Nl=399，因此高电平ARR=20、低电平ARR=398；95%时交换。界面Duty显示100×Nh/N的计数推算值，Freq显示请求值，均不是ADC实测值。

### 10.8 预装载同步、低频拆分与期限

每个数组下标代表一对“输出电压、随后保持多久”。更新事件将先前DHR送入DAC输出寄存器，并将ARR预装载送入计数器；两路DMA随后装入下一对数据。两个数组长度、起点、半区边界一致。UG只在开启两路DMA和DAC之前执行，运行中不手动UG或重启流。开机首对数据额外保持一次，稳态不重复。

低频方波长保持时间拆为若干相同电压段，每段最长100 μs。PSC始终0，既避免16位ARR溢出，又把512对数据的预生成时间限制在约51.2 ms以内。拆分时为末段保留至少16个计数，稳态高低时长总和仍严格等于Nh和Nl。

切模式/改参数时，如新边沿只剩不足16个计数，会推进到邻近边沿，避免过短残段导致DMA/DAC来不及响应。这只影响交接的局部片段；不在稳定周期中丢计数。实际调参稳定时间、边沿和连续性须实测。

DAC半/全DMA中断统一重填两张数组。驱动检查两路NDTR的安全半区，允许TIM6与DAC请求延迟造成瞬时相差一个元素；超出则记录失步。期限按活动半区尚未消费的sum(ARR+1)/Ftim保守计算，不能再固定使用点数/2MS/s。DWT记录填充耗时。内部Late、DMA错误、ARR错误、失步及DAC欠载须为0，界面不显示这些调试信息。

三种非方波仍为2 MS/s，因此高频模拟质量、总线负载、建立时间依然需要示波器检查。方波计数时间也不等于模拟引脚立即稳定，APB同步和负载仍会影响实际窄脉冲。依据[ST AN4566](https://www.st.com/resource/en/application_note/an4566-how-to-extend-the-dac-performance-on-stm32-mcus-stmicroelectronics.pdf)评估输出级，不能以数字测试代替模拟验收。

### 10.9 上板与阶段验收

见功能一测试说明及功能二三测试说明。重点先测200 kHz、5%和95%的0.25 μs窄脉冲，再测随机频率/占空比、1 Hz长电平、波形切换及触摸压力。数码时序已验证，模拟读数尚未填写。

## 11 功能三 TIM6_UP DMA配置与接入

本次已同步修改ioc及对应初始化代码，保留原PA4、DAC1、TIM6 TRGO和电压DMA；只增加一条TIM6_UP DMA请求，不新增引脚或定时器。

| CubeMX项目 | 设置 |
|---|---|
| TIM6 → DMA Settings → Request | TIM6_UP |
| Stream / Channel | DMA1 Stream1 / Channel7 |
| Direction | Memory to Peripheral |
| Mode | Circular |
| Peripheral Increment | Disable |
| Memory Increment | Enable |
| Peripheral / Memory width | Half Word / Half Word |
| Priority | Very High |
| FIFO | Disable |
| DMA1 Stream1 NVIC | Enable，抢占0、子优先级0 |
| TIM6 ARR preload | Enable，原设置保留 |
| TIM6 TRGO | Update Event，原设置保留 |
| TIM6更新中断 | 不启用；使用DMA请求，不逐点进CPU中断 |

生成后核对：tim.c定义hdma_tim6_up，配置为上述参数并链接htim6.hdma[TIM_DMA_ID_UPDATE]；dma.c使能Stream1中断；stm32f4xx_it.c将Stream1 IRQ转发给该DMA句柄。电压仍使用原DMA1 Stream5 Channel7。

业务驱动通过HAL_DMA_Start把ARR数组传向TIM6->ARR，只启用ARR流错误中断；正常重填统一由DAC DMA回调完成。main中不额外调用HAL_TIM_Base_Start_DMA或再次启动输出，避免破坏已配对的启动顺序。

资源映射依据[RM0090](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf)。此前“高频非50%设置被拒绝”的软件限制已移除；现在支持全范围参数提交，模拟精度和波形质量仍待硬件验收。


## 12 功能四 双路DAC、同频与相位差的CubeMX配置教程

更新日期：2026年12月1日。状态：**CubeMX配置核对通过，双路业务已接入，实板待测**。用户已完成本节DAC2及32位电压DMA设置并生成代码；功能四实现未改ioc及Core生成代码。第10、11节为单路历史基线，当前运行行为以第12、13节为准。

目标方案：PA4输出CH1，PA5输出CH2；两路均由TIM6 TRGO同步触发。原DAC1 DMA一次搬运一个32位打包数据到DHR12RD；原TIM6_UP DMA继续搬运16位ARR。频率、相位差以及两路边沿时间序列由业务代码计算，不在CubeMX里设置相位差。

### 12.1 先检查PA5和J4跳线

依据开发板原理图的ADC/J4部分，PA5复用DAC_OUT2，但板上网络名为STM_ADC。J4连接如下：

| J4脚号 | 网络 | 说明 |
|---|---|---|
| 1 | R_ADC | 板载电位器AD1的滑动端 |
| 2 | STM_ADC | PA5 |
| 3 | P_TOUCH | 触摸实验连接点 |
| 4 | STM_ADC | 与2脚同网，也是PA5 |
| 5 | STM_DAC | PA4 |

作为两路输出时，断开把PA5接到电位器、P_TOUCH或PA4的跳帽，尤其检查J4的1-2、2-3/3-4、4-5连接。按实物1脚标记确定脚号，不直接按图上朝向判断。PA4与PA5各接示波器独立通道，探头地共接开发板GND；不要通过4-5跳帽把两个输出连在一起。

原理图文件：/Users/mac/Downloads/2026创新基地班软件培训第四题/KF56-10冠军开发板原理图_副本2.pdf。已核对唯一一页中的J4图和PA4/PA5网络。

### 12.2 DAC使能OUT2，并保持两路相同触发

打开Fourth_Task.ioc，进入Analog → DAC。在Mode中保留OUT1 Connected to external pin，并启用OUT2 Connected to external pin；若页面按Channel编号显示，分别使能Channel 1和Channel 2的外部输出。

进入Parameter Settings：

| 项目 | CH1 | CH2 |
|---|---|---|
| 外部引脚 | PA4 / DAC_OUT1 | PA5 / DAC_OUT2 |
| Trigger | Timer 6 Trigger Out event / TIM6 TRGO | 同CH1，TIM6 TRGO |
| Output Buffer | Disable | Disable，与当前CH1一致 |
| GPIO Mode | Analog | Analog |
| Pull-up/Pull-down | No Pull | No Pull |

确认PA5没有被选成ADC_IN5、普通GPIO输出或PWM。GPIO模拟模式通常由DAC功能自动设置，在GPIO Settings中核对即可。12位右对齐由后续启动代码及打包格式决定，不需要另找GPIO参数。

### 12.3 将DAC1数据DMA改成Word

在DAC → DMA Settings找到现有DAC1请求，只修改该流的两项传输宽度：

| 参数 | 功能四目标值 |
|---|---|
| Request | DAC1，保留 |
| Stream / Channel | DMA1 Stream5 / Channel7，保留 |
| Direction | Memory to Peripheral |
| Mode | Circular |
| Peripheral Increment | Disable |
| Memory Increment | Enable |
| Peripheral Data Width | **Word，32位，由Half Word改为Word** |
| Memory Data Width | **Word，32位，由Half Word改为Word** |
| Priority | Very High |
| FIFO | Disable |
| Memory / Peripheral Burst，如显示 | Single |

本方案启用DAC通道2，但不添加DAC2 DMA请求，也不另占DMA1 Stream6。两路电压合成一个32位数据，由DAC1的一个DMA请求统一搬运；运行时只启用DMAEN1，DMAEN2保持关闭。

### 12.4 TIM6与ARR DMA保持现有配置

进入Timers → TIM6，核对以下初始值：

| 参数 | 值 |
|---|---|
| Activated / Clock | 开启，Internal Clock |
| Prescaler | 0 |
| Counter Mode | Up |
| Counter Period | 839，保持现有CubeMX初值 |
| Auto-reload preload | Enable |
| TRGO / Trigger Output | Update Event |

TIM6时钟继续为84 MHz。839只是初始化值，现有业务启动后使用ARR=41，随后由ARR DMA接管；双路代码将统一计算两路需要的更新时刻。无需为CH2增加TIM7或另一个定时器。

TIM6 → DMA Settings中的TIM6_UP请求保持：

| 参数 | 值 |
|---|---|
| Stream / Channel | DMA1 Stream1 / Channel7 |
| Direction / Mode | Memory to Peripheral / Circular |
| Peripheral / Memory Increment | Disable / Enable |
| Peripheral / Memory Data Width | **Half Word / Half Word，均为16位** |
| Priority / FIFO | Very High / Disable |

两条流的区别：Stream5搬32位的CH1+CH2电压对；Stream1搬16位ARR。两个流的元素数量保持一致，例如都是512项；它们各占2048 B和1024 B，DMA长度均填写512，不按字节数填写。

### 12.5 NVIC、系统时钟和生成选项

| 项目 | 值 |
|---|---|
| DMA1 Stream5 global interrupt | Enable，抢占0，子优先级0 |
| DMA1 Stream1 global interrupt | Enable，抢占0，子优先级0 |
| TIM6/DAC global interrupt | 本阶段不新增启用，沿用当前欠载标志检查 |
| NVIC分组 / SysTick优先级 | NVIC_PRIORITYGROUP_4 / 15，保持 |
| SYSCLK / APB1 / APB1 timer | 168 MHz / 42 MHz / 84 MHz，保持 |
| FSMC、背光、触摸及EEPROM引脚 | 保持现有设置 |
| Keep User Code | 开启 |
| Toolchain | CMake |

保存ioc并Generate Code后核对初始化；不要额外在main中启动第二套输出。正常半区重填由DAC数据流回调统一处理，ARR流运行期仍只启用错误中断。

### 12.6 生成代码应出现的变化

1. dac.c中分别调用HAL_DAC_ConfigChannel配置DAC_CHANNEL_1和DAC_CHANNEL_2，二者触发源均为DAC_TRIGGER_T6_TRGO，OutputBuffer均Disable。
2. GPIO初始化包含PA4和PA5，均为GPIO_MODE_ANALOG、GPIO_NOPULL。
3. hdma_dac1仍是DMA1_Stream5、DMA_CHANNEL_7，MemDataAlignment及PeriphDataAlignment都变为WORD。
4. hdma_tim6_up仍是DMA1_Stream1、DMA_CHANNEL_7，两个DataAlignment保持HALFWORD，并链接到htim6.hdma[TIM_DMA_ID_UPDATE]。
5. Stream5和Stream1 IRQ分别转发给正确的DMA handle；DAC2不增加第二个电压DMA handle或流。
6. main仍先初始化DMA，再完成DAC和TIM6初始化，最后进入App_Init；未生成逐点写DAC的中断循环。

以上只能验证配置准备正确，不能据此认定双路程序已完成。

### 12.7 必须配套修改的输出代码

以下适配已在功能四中完成。若回退历史单路代码，须同时恢复DMA宽度；不得让uint16_t电压数组配合Word DMA运行。

当前实现：

- 电压数组改为uint32_t并按4字节对齐，放普通SRAM；ARR数组继续uint16_t。
- 打包格式为低12位CH1、高16位起的12位CH2：`packed = (code1 & 0x0FFFU) | ((uint32_t)(code2 & 0x0FFFU) << 16)`。
- 电压DMA目标地址改为`&DAC->DHR12RD`。单通道HAL_DAC_Start_DMA调用会选择DHR12R1；仅改成Word不会自动变成双通道目标地址，需要在BSP中实现双通道启动。
- 两个DAC通道均启用、均使用TIM6触发；只启用一个DAC数据DMA请求。首个打包电压和首个ARR需在第一次触发前预装，两路DMA起点及长度对齐，最后启动TIM6。
- generator管理两套波形/电压/占空比参数，共用实际周期和相位基准；将两路方波边沿及平滑波形更新时间合并为共同ARR序列，并检查过近事件的服务间隔。
- 调相位或改频率只更新后续缓冲，不重启输出；相位差0°～360°、5°一档属于软件参数，没有单独的CubeMX配置项。

这些改动已完成并构建验证；从两路1 kHz正弦、0°相位开始上板测试，随后检查90°、180°、改频后相位保持，以及不同波形组合和高频窄脉冲。

双通道同步、单DMA请求及DHR12RD依据：ST RM0090的14.3.7、14.4.7和14.5.9节；启动地址另外核对当前工程的Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_dac.c。官方资料入口：[STM32F407ZG文档页](https://www.st.com/en/microcontrollers-microprocessors/stm32f407zg.html#documentation)；[ST DAC驱动源码](https://github.com/STMicroelectronics/stm32f4xx-hal-driver/blob/master/Src/stm32f4xx_hal_dac.c)。


### 12.8 本次配置核对结果

2026年12月1日检查Fourth_Task.ioc与生成代码，结果通过：

- PA4/PA5均为DAC输出，GPIO为Analog、No Pull；两路触发TIM6 TRGO，输出缓冲均Disable。
- DAC1为DMA1 Stream5 Channel7，内存和外设均Word，循环、内存递增、Very High、FIFO关闭。
- TIM6_UP为DMA1 Stream1 Channel7，两项宽度均Half Word；循环、内存递增、Very High、FIFO关闭，并正确链接更新DMA句柄。
- TIM6为PSC=0、初始ARR=839、ARR预装载Enable、Update TRGO；两个DMA IRQ为0/0，处理函数与初始化顺序正确。
- 后续功能四接入已将generator电压数组改为uint32_t、BSP目标改为DHR12RD，启动两个DAC通道，且只启用DMAEN1。Debug/Release通过；未在本次改动中重写ioc或生成代码。

本次只核对文件配置，未进行硬件输出验收，也未把编译通过当作双路验证。


## 13 功能四运行期代码与CubeMX配置的对应关系

2026年12月1日：软件已接入，硬件待测。CubeMX无需新增配置，继续使用第12节的双DAC和两条DMA。

| 项目 | 当前实现 |
|---|---|
| PA4 / PA5 | CH1 / CH2，两个DAC均TIM6 TRGO |
| Stream5目标 | DAC->DHR12RD，1024个uint32_t；低12位CH1、位16～27为CH2 |
| Stream1目标 | TIM6->ARR，1024个uint16_t；与电压数组下标对应 |
| 共同周期 | N=round(84 MHz/f)，实际频率=84 MHz/N |
| 相位 | shift=round(N×Phase/360)；CH2取周期位置(p−shift) mod N |
| 平滑波形取样 | 固定频率低于 10 kHz 约 500 kS/s。高频周期表最多约 64 点/周期，均匀取样上限约 4 MS/s |
| 双方波 | 按合并后的边沿事件触发；长电平拆分为最多100 μs一段 |
| 最短数字间隔 | 16个定时器计数，约190.48 ns，实际总线和DAC服务能力待测 |
| 更新方式 | 前台准备备用计划，短临界区提交；不停止TIM6/DAC/DMA |

共同整数周期替代历史版本单路的独立DDS控制字，避免双路长期相位漂移。Q48倒数与电压表在前台计算；正弦/三角的组合额外准备双路打包表，稳态共用索引插值以减轻中断负担。方波/锯齿的跳变保留直接比较/线性取样。两路码仍由程序根据当前参数计算，不硬编码波形数据。

两个方波的不同边沿可能只隔1～15计数，不能直接把这样短的间隔交给DMA。算法先尝试精确整数边沿；必要时在有界搜索中合并/移动邻近边沿，数字占空比偏差限制在2个百分点、相位偏差限制在10°内。Duty 和 Phase 显示数字时序计划的生效值。这里的“2个百分点”不是相对误差2%的保证；若考核采用相对误差口径，需按更严格口径重新验收和调整方案。模拟误差还需另计，不能因数字误差恰好在边界就认定实测合格。

改变参数的交接片段可能有残段调整，稳态按新计划输出。波形类型切换只对该路做32个输出事件的短过渡；电压和偏置不增加过渡。1024 对数据的预生成时间最多约 102.4 ms；实际1秒内稳定及不超过一周期错误电平由实测确认。

启动仍先预装第一对DHR/ARR，启用两个DAC及两条DMA后最后启动TIM6；仅开机首对额外保持一次。ARR错误中断和DAC半/全回调配对检查保留。调试时检查WaveOut_GetStats的late_count、sync_errors、dma_errors、arr_errors、dac_underrun为0，并核对max_fill_cycles；主机模型无法证明ARM实际重填耗时。

测试步骤见《功能四测试说明.md》。

## 功能六 ADC 回采配置
PA6（P8-32）使用 ADC1_IN6，外接 PA4（P8-30）。保持 P2 摄像头断开，PB1 保留给触摸 PEN。ADC1 配置为 PCLK2/4（21 MHz）、12 位右对齐、15 周期、单通道、TIM2 TRGO 上升沿、DMA 连续请求开启，ADC 连续转换关闭。DMA2 Stream0 Channel 0 使用 Normal、Half Word、内存递增、High。ADC 和 DMA2 Stream0 抢占优先级为 2。

TIM2 使用 84 MHz 内部时钟，PSC=0，初始 ARR=839，Update TRGO。回采启动前按目标采样率重设 ARR，最高请求 700 kS/s。采集回调只停止 TIM2 和标记状态。TIM6 输出链继续独立工作。

## 拓展扫频的外设对应

扫频复用双路 DAC、同一个 TIM6 TRGO 以及电压/ARR 双 DMA。PSC 维持0，两路共享每段 `ARR+1` 个定时器计数。软件通过 `WaveOut_GetPlayback()` 读取电压DMA的NDTR与TIM6 CNT计算播放位置。CubeMX 沿用功能四/六配置。

### 当前 DAC 输出缓冲配置

两路 DAC 的 Output Buffer 改为 Enable，对应 Fourth_Task.ioc 和生成的 dac.c。STM32F407 数据手册给出的缓冲输出摆幅约为 0.2 V 至 VDDA−0.2 V。工程暂按 VDDA 与参考电压同为 3.3 V，软件限幅使用 0.2～3.1 V。
