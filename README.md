# CH32V208 + Qt 便携式心率血氧测量与数据管理终端

基于 **CH32V208RBT6**（RISC-V）与 **Qt 5 / C++** 的心率、血氧（SpO₂）、灌注指数（PI）实时监测与历史数据管理系统。下位机采集 MAX30102 双通道 PPG 信号，本地 LCD 显示与越限报警、W25Q32 存储事件；通过 AA55 二进制串口协议与 Qt 上位机通信，上位机提供实时波形、指标卡、趋势、历史筛选与 CSV 导出。

> 本项目为教学演示设备，**不是医疗器械**；心率、血氧及灌注指数为经验估算值，不可用于任何临床判断。

## 功能一览

- **下位机**：MAX30102 100 Hz 双通道采集、滑动窗 DC + 高通/低滤波 + 自适应检峰、1 Hz 结果上报、ST7789 中文卡片式 3 页 UI（主页 / 统计 / 设置）、蜂鸣器与 LED 报警、W25Q32 配置双备份与事件环形日志
- **上位机**：Qt 四页签（实时监测 / 历史数据 / 设备设置 / 存储管理）、QPainter 双通道滚动波形、SQLite 本地记录与 CSV 导出、阈值配置、时间同步、W25Q32 事件管理

## 目录结构

```
.
├── firmware/                 CH32V208 MounRiver 工程（源码 + 最终 hex/bin + flash.cfg）
│   ├── firmware/ch32v208_hrspo2.hex   最终烧录镜像
│   ├── App/                  板级驱动、MAX30102、PPG 算法、协议、UI 任务
│   ├── User/ Core/ Debug/ Peripheral/ Startup/ Ld/
│   └── Makefile  .project  .cproject  .launch  flash.cfg
├── host/                     Qt 上位机工程
│   ├── src/                  全部 C++ 源码、.pro / CMakeLists.txt、schema.sql
│   └── HrSpo2Host.exe        Windows x64 可执行文件（运行需 Qt 5 运行库）
├── docs/
│   ├── firmware-notes.md     下位机源代码说明（中文，含完整接线表与模块设计）
│   └── host-notes.md         上位机源代码说明（中文，含构建与排障）
└── LICENSE                   MIT License
```

**开箱即用的完整运行包**（含已部署的 Qt/MinGW DLL 与插件的两个 zip）请到 [Releases](../../releases) 下载。

## 硬件接线

| 模块 | 引脚 | 说明 |
|---|---|---|
| MAX30102 | SCL→PB6，SDA→PB7，VIN→3.3V，GND→GND | 软件 I2C，地址 `0x57`，4.7 kΩ 上拉到 3.3V |
| W25Q32 | CS→PB12，SCK→PB13，MISO→PB14，MOSI→PB15 | 软件 SPI Mode 0，WP/HOLD→3.3V |
| ST7789 LCD | SCL→PA5，SDA→PA7，CS→PA4，DC→PA1，RST→PC4，BLK→PA0 | 硬件 SPI1，240×320 RGB565 |
| USART1 | TX→PA9，RX→PA10 | 115200 8N1，交叉接 USB-TTL，必须共地 |
| 按键 | KEY1~4→PC13 / PC0 / PC1 / PC3 | 低电平有效，内部上拉 |
| LED / 蜂鸣器 | PB1 / PB2 | 高电平有效 |
| WCH-Link | SWDIO→PA13，SWCLK→PA14，3V3，GND | 烧录与调试 |

⚠️ MAX30102 的 VIN 只能接 **3.3V**，切勿接 5V 或反接。

## 快速开始

### 1. 烧录下位机

- 用 MounRiver Studio 导入 `firmware/`（Existing Projects into Workspace），确认工程宏 `CH32V20x_D8W`，Build 后 Download；
- 或直接用 WCH-Link 工具烧录 `firmware/firmware/ch32v208_hrspo2.hex`；命令行方式见 `docs/firmware-notes.md`。

### 2. 运行上位机

- 推荐从 Releases 下载 `HrSpo2Host上位机_源代码与exe.zip`，解压后双击 `HrSpo2Host.exe`（DLL 已部署，无需安装 Qt）；
- 若只使用本仓库的 `host/HrSpo2Host.exe`，需本机已安装 Qt 5.14.2 MinGW 64 位运行库，或自行执行 `windeployqt`；
- 在「设备设置」页选择 USB-TTL 的 COM 口（115200 8N1）点击连接，连接后自动读配置、对时、开启上传与采集。

### 3. 从源码编译上位机

需要 Qt Widgets、Qt SerialPort、Qt SQL 模块，工程路径请使用**纯英文目录**（MinGW qmake 5.14 无法解析中文路径）：

```bash
cd host/src
qmake HrSpo2Host.pro
mingw32-make -j4
```

## 串口协议（AA55）

`AA 55 | VER(0x01) | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)`，小端序，CRC16-CCITT；ACK 为 `CMD | 0x80`。

| CMD | 方向 | 说明 |
|---|---|---|
| `0x01` | 下行/ACK | 设备信息 |
| `0x02` | 上行 | PPG 批量数据 `ts_ms(4)+n(1)+n×[red(4)+ir(4)]` |
| `0x03` | 上行 1 Hz | 结果帧 18 B：`ts_ms(4)+hr(f32)+spo2(f32)+pi(f32)+quality(1)+valid(1)` |
| `0x04` | 下行 | 时间同步（Unix 秒） |
| `0x05` | 下行/ACK | 采集/上传控制与传感器诊断 |
| `0x06`~`0x09` | 下行 | 配置读写、存储读取、清空事件、恢复默认 |

串口助手查看原始数据请切换 **HEX 显示**，或直接连接 Qt 上位机。详细信息见 `docs/firmware-notes.md`。

## 许可证

[MIT](LICENSE) —— 可自由使用、修改与分发，请保留版权声明。Qt 5 运行库遵循 LGPL/GPL，随包分发时请保留其许可证与版权声明。
