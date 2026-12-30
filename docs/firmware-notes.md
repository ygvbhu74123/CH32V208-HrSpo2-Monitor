# 下位机源代码说明（CH32V208 心率血氧测量终端）

- **最终可执行文件**：`ch32v208_hrspo2.hex`（Intel HEX，烧录用），同目录附 `ch32v208_hrspo2.bin`
- **对应压缩包**：`CH32V208下位机_源代码与hex.zip`
- **硬件平台**：CH32V208RBT6（RISC-V，160 KB Flash / 32 KB RAM），MounRiver Studio / RISC-V GCC 8.2
- **功能**：MAX30102 双通道 PPG 采集、实时心率/血氧/灌注指数算法、ST7789 中文卡片式 LCD 显示、W25Q32 配置与报警事件存储、蜂鸣器/LED 报警、AA55 串口协议与 Qt 上位机通信

---

## 1. 压缩包目录结构

```
CH32V208下位机/
├── firmware/
│   ├── ch32v208_hrspo2.hex      最终可执行文件（WCH-Link / MounRiver 烧录）
│   └── ch32v208_hrspo2.bin      二进制镜像
├── Makefile                     命令行编译脚本
├── flash.cfg                    WCH-Link OpenOCD 烧录脚本
├── .project / .cproject / .launch / .settings/   MounRiver Studio 工程配置
├── Ld/Link.ld                   链接脚本
├── Startup/startup_ch32v20x_D8W.S
├── User/                        main.c、system_ch32v20x.c、ch32v20x_it.c、ch32v20x_conf.h
├── Core/                        core_riscv.c/.h
├── Debug/                       debug.c/.h
├── Peripheral/                  CH32V20x 标准外设库（inc/、src/）
└── App/
    ├── inc/
    │   ├── bsp_conf.h           引脚/外设/开关统一配置（移植只改这里）
    │   ├── cn_font16.h          16×16 中文点阵字模子集（46 字）
    │   ├── max30102.h           MAX30102 驱动接口
    │   ├── w25q32.h             W25Q32 驱动与存储接口
    │   ├── ppg_algo.h           实时 PPG 算法接口
    │   ├── app_protocol.h       AA55 协议帧定义
    │   └── app_tasks.h          任务/队列/全局状态接口
    └── src/
        ├── bsp_ch32v208.c       板级驱动：软 I2C、软 SPI、硬件 SPI1、ST7789、UART、按键、LED/蜂鸣器
        ├── max30102.c           Part ID 自检、自动增益、FIFO 批量读取、I2C 恢复
        ├── w25q32.c             JEDEC ID、SPI 读写、A/B 配置双备份、事件环形日志、后台擦除
        ├── ppg_algo.c           滑动窗 DC 去直流 + 高通 + 低通 + 自适应检峰，输出 HR/SpO2/PI/QUAL
        ├── app_protocol.c       帧组包/解析、CRC16-CCITT、ACK、命令分发
        └── app_tasks.c          裸机协作式任务调度、结果队列、LCD 三页中文 UI、阈值设置
```

> 压缩包中不含 `obj/` 下的 `.o`、`.map`、`.lst`、`.elf`、`moc_*` 等中间文件；编译时会由 Makefile 或 MounRiver 自动重建。

---

## 2. 编译与烧录

**方式一：MounRiver Studio（推荐）**
1. 解压后，用 MounRiver Studio 选择 `Existing Projects into Workspace` 导入本目录。
2. 确认工程宏为 `CH32V20x_D8W`，点击 Build 生成 `obj/ch32v208_hrspo2.hex`。
3. 接好 WCH-Link（SWDIO→PA13、SWCLK→PA14、3V3、GND），点击 Download。

**方式二：命令行编译 + OpenOCD 烧录**

```bash
export PATH="/d/M/MounRiver_Studio/toolchain/RISC-V Embedded GCC/bin:$PATH"
make
"D:/M/MounRiver_Studio/toolchain/OpenOCD/bin/openocd.exe" -f flash.cfg
```

`flash.cfg` 默认烧录 `firmware/ch32v208_hrspo2.hex`；也可在 WCH-Link 工具中直接选择该文件。
编译结果参考：`text ≈ 0x7a54 (31316 B)`、`bss ≈ 0x2f54`，Flash/RAM 余量充足。

---

## 3. 引脚接线（最终确认）

| 模块 | 引脚 | 说明 |
|---|---|---|
| MAX30102 | SCL→PB6，SDA→PB7，VIN→3.3V，GND→GND，INT 不接 | 软件 I2C，地址 `0x57`，4.7 kΩ 上拉到 3.3 V；`PART_ID(0xFF)=0x15` |
| W25Q32 | CS→PB12，SCK→PB13，MISO→PB14，MOSI→PB15 | 软件 SPI Mode 0，WP/HOLD→3.3 V，JEDEC ID 应为 `0xEF4016` |
| ST7789 LCD | SCL→PA5，SDA→PA7，CS→PA4，DC→PA1，RST→PC4，BLK→PA0 | 硬件 SPI1，240×320 RGB565，BLK 高电平亮 |
| USART1 | TX→PA9，RX→PA10 | 115200 8N1，交叉接 USB-TTL，装 H7 跳线帽，必须共地 |
| 按键 | KEY1~4→PC13 / PC0 / PC1 / PC3 | 低电平有效，内部上拉 |
| LED / 蜂鸣器 | PB1 / PB2 | 高电平有效 |
| WCH-Link | SWDIO→PA13，SWCLK→PA14，3V3，GND | 烧录与调试 |

LCD 走硬件 SPI1（GPIOA），W25Q32 走软件 SPI（GPIOB），两条独立总线不冲突；`bsp_spi_lock/unlock()` 保留互斥挂钩。若 LCD 分辨率或电平极性不同，修改 `App/inc/bsp_conf.h` 中的 `BSP_LCD_W/H`、`BSP_LED_ACTIVE_LEVEL`、`BSP_BUZZER_ACTIVE_LEVEL`。

---

## 4. 模块设计说明

### 4.1 任务调度（无 RTOS）
`App/src/app_tasks.c` 采用裸机协作式五任务循环，靠 `bsp_millis()` 节拍驱动：

| 任务 | 周期 | 职责 |
|---|---|---|
| TaskSensor | 10 ms | 读取 MAX30102 FIFO 样本，推入 PPG 算法与 PPG 批量上传缓冲 |
| TaskProcess | 10 ms / 1 s | 喂给 `ppg_algo_push()`，1 Hz 生成结果帧并入队，维护 60 秒统计与越限报警事件 |
| TaskComm | 5 ms | 解析 AA55 下行命令、发送 PPG 批量帧 `0x02` 与结果帧 `0x03` |
| TaskUI | 250 ms | 按键处理、LCD 差量刷新、LED 心跳与蜂鸣器报警 |
| TaskStorage | 事件触发 | 报警事件写 W25Q32、后台逐扇区擦除（避免阻塞导致 ACK 超时） |

### 4.2 PPG 实时算法（`ppg_algo.c`）
- 3 秒滑动窗 DC 均值去直流 + 0.8 Hz 一阶高通 + 3.2 Hz 一阶低通；
- 手指放上/拿开或移动造成 DC 阶跃时，`ctx_rebase()` 立即用当前光强重建基线，不必空等 3 秒；
- 自适应峰值包络 + 不应期检峰，RR 间隔中值滤波得到 HR；
- 由红/红外 AC/DC 比值经验估算 SpO₂（`SpO2 = 110 - 25R`），PI = `(IR_AC / IR_DC) × 100%`；
- 噪声门限按 DC 0.05% 自适应，弱信号或平线时输出 `valid=0`。

### 4.3 串口协议（`app_protocol.c`）
帧格式：`AA 55 | VER(0x01) | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)`，CRC16-CCITT，小端序；ACK 为 `CMD | 0x80`，上行帧 SEQ 从 `0x8000` 起，与上位机下行序号错开。

| CMD | 方向 | 内容 |
|---|---|---|
| `0x01` 设备信息 | 下行/ACK | 型号 `CH32V208-HR-SPO2 V1.0`、Flash ID、固件版本 |
| `0x02` PPG 批量 | 上行 | `ts_ms(4)+n(1)+n×[red(4)+ir(4)]` |
| `0x03` 结果帧 | 上行 1 Hz | `ts_ms(4)+hr(f32)+spo2(f32)+pi(f32)+quality(1)+valid(1)`，共 18 B |
| `0x04` 时间同步 | 下行 | Unix 秒，供 LCD 时钟与报警事件时间戳使用 |
| `0x05` 控制 | 下行/ACK | `[upload, acq, FIFO, RUN]`，ACK 回传传感器诊断 |
| `0x06` 配置读写 / `0x07` 存储读取 / `0x08` 清空事件 / `0x09` 恢复默认 | 下行 | 阈值与 W25Q32 事件管理，事件每条固定 12 B（含 1 B 保留位） |

原始数据为二进制帧，用串口助手查看须切 **HEX 显示**，或直接连接 Qt 上位机。

### 4.4 W25Q32 存储（`w25q32.c`）
Sector 0/1 为配置 A/B 双备份（magic + seq + CRC16），Sector 2~129 为事件环形日志（32 B/条，16384 条）；上电快速扫描恢复，清空事件在后台逐扇区执行。报警阈值（`g_hr_high` 30~200 bpm、`g_spo2_low` 70~100 %）由按键或上位机修改后 2 秒统一写入 Flash。

### 4.5 LCD 中文卡片式 UI（`bsp_ch32v208.c` + `app_tasks.c`）
- 共 **3 个界面**，底栏 3 个圆点 + `主页 1/3`、`统计 2/3`、`设置 3/3` 指示当前页与总页数；
- 顶栏：状态点（绿/红/灰）、「心率血氧监测」、北京时间（未对时 `--:--:--`）；
- 主页：心率/血氧大号数字卡片、「灌注 x.xx%」胶囊、信号质量/报警胶囊、实时 PPG 波形；
- 统计页：最近 60 秒心率最高/最低/平均；
- 设置页：心率报警上限、血氧报警下限。**KEY2 切换选中项**（标签变黄 + 左侧黄色竖条），KEY3/KEY4 减/加；非设置页 KEY2 为采集开关，KEY1 始终切页；
- 中文显示由 `cn_font16.h`（16×16 点阵，按 Unicode 码点二分查找）与 `bsp_lcd_show_text_ex()`（UTF-8 混排、ASCII 5×7 与汉字 16×16 垂直居中）实现；新增汉字只需在字模表按码点顺序加 16 行位图；
- `ui_text()` 文本槽差量刷新：内容/颜色/位置变化才重绘，位置变化时先擦旧区域再画新区域（避免字符重影），静态卡片仅切页时绘制，不整屏清屏闪烁；灌注数值采用整数定点格式化输出两位小数（newlib-nano 未启用 `%f` 浮点打印）。

---

## 5. 常见问题排查

1. **串口看到「猆、€、菳」等字符**：这是二进制 AA55 帧被串口助手按 GBK 解码，不是乱码；切 HEX 显示或直接用 Qt 上位机。
2. **LCD 闪烁 / 上传变慢**：旧版全屏清屏阻塞 SPI 的问题已通过差量刷新解决；确认烧录的是本压缩包中的最终 hex。
3. **放上手指后 HR/SpO₂ 暂时为 `--`**：属正常，算法立即重定基线后 2~3 秒出值；若只有 `cmd=0x02` 没有 `cmd=0x03`，说明烧录的不是最终 hex。
4. **灌注显示 `灌注>99%`**：手指移动或接触瞬态导致 AC/DC 比值虚高，放稳手指几秒后回落到常见 0.5%~5%。
5. **事件时间为 1970 年或未对时**：上位机连接时会自动下发 `CMD_TIME_SYNC`；Flash 中旧记录可在存储管理页点「清空记录」后重新采集。

---

## 6. 声明

本项目为**教学演示设备，不是医疗器械**；血氧值为基于经验公式的估算值，不可用于任何临床判断。
