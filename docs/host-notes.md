# HrSpo2Host 上位机交付说明（使用 · 数据 · 源码）

- **最终可执行文件**：`HrSpo2Host上位机_源代码与exe.zip` 内的 `HrSpo2Host.exe`（Windows x64，Qt 5.14.2 + MinGW 7.3 构建，同目录已部署全部运行库与插件，可独立双击运行）
- **功能**：串口连接下位机、实时双通道 PPG 波形与指标卡、历史数据查询与 CSV 导出、报警阈值配置、时间同步、W25Q32 事件存储管理
- **配套下位机**：`CH32V208下位机_源代码与hex.zip`（同一套 AA55 协议）
- **开源仓库**：https://github.com/ygvbhu74123/CH32V208-HrSpo2-Monitor

> 本项目为**教学演示设备，不是医疗器械**；心率、血氧及灌注指数均为经验估算值，不可用于任何临床判断。

---

## 1. 交付清单

按「1 个上位机压缩包 + 1 个下位机压缩包 + 2 份说明 md」提交，本文件对应上位机：

```
最终提交/
├── CH32V208下位机_源代码与hex.zip      ← 下位机包（源码 + 最终 hex/bin + flash.cfg）
├── HrSpo2Host上位机_源代码与exe.zip    ← 本说明对应包（exe + Qt 运行库 + src/）
├── 下位机源代码说明.md
└── 上位机源代码说明.md                ← 本文件
```

压缩包中不含 `Makefile*`、`.qmake.stash`、`.pro.user`、`*.o`、`moc_*`、`object_script.*`、`release/`、旧版 exe 备份、`hspo2.db`、`measurement.csv` 等中间文件或运行期数据。首次运行会在 exe 同目录自动生成 `hspo2.db`。

---

## 2. 运行环境与安装

| 项目 | 要求 |
|---|---|
| 操作系统 | Windows 7 / 10 / 11，64 位 |
| Qt 运行库 | **无需单独安装**，所需 Qt5 DLL、MinGW 运行库、plugins 已与 exe 同目录部署 |
| 串口 | CH340 / USB-TTL 驱动已装，115200 8N1，与下位机 PA9/PA10 交叉连接并共地 |
| 磁盘 | 首次运行自动生成 SQLite 数据库 `hspo2.db`，建议放在可写目录 |

安装步骤：
1. 解压 `HrSpo2Host上位机_源代码与exe.zip` 到任意**纯英文路径**（避免 Qt/SQLite 路径问题）；
2. 双击 `HrSpo2Host.exe` 即可启动，无需安装 Qt 或配置环境变量；
3. 若报找不到 `Qt5SerialPort.dll`，说明 DLL 未与 exe 放在同一目录，请保持压缩包原有平铺结构。

> 从源码重新构建时，工程路径也必须用**纯英文目录**：MinGW 版 qmake 5.14 不能正确解析含中文的路径，否则报 `Cannot find file: xxx.pro`。

---

## 3. 快速上手

1. 烧录下位机最终 hex，接好 MAX30102、LCD、W25Q32 与 USB-TTL，上电；
2. 打开 `HrSpo2Host.exe`，进入「设备设置」页，在串口下拉框选择 CH340 对应的 COM 口（115200 8N1）；
3. 点 **连接**：连接成功后自动读配置、自动下发时间同步、开启上传与采集；
4. 切到「实时监测」页查看双通道 PPG 波形和 HR / SpO₂ / PI / QUAL 指标卡；
5. 手指放上 MAX30102 传感器，2~3 秒后数值稳定；
6. 「历史数据」页按时间筛选测量记录并可导出 CSV；「存储管理」页读取/清空下位机 W25Q32 中保存的报警事件。

上位机**不参与实时测量与报警判定**，拔掉串口后下位机仍能独立测量、显示与越限报警。

---

## 4. 界面操作说明（四页签）

### 4.1 实时监测
- 左/上方为红、红外双通道滚动 PPG 波形（QPainter 自绘，自动按窗口范围缩放）；
- 四张指标卡：**HR（心率 bpm）**、**SpO₂（血氧 %）**、**PI（灌注 %）**、**QUAL（信号质量 0~3）**；
- 连接后自动下发时间同步与 `upload=1, acq=1`；原始帧日志栏实时打印 `RX seq=... cmd=0x03 len=18 [HR=.. SP=.. PI=.. Q=.. V=..]`，便于核对解析结果；
- 无有效信号时显示「等待有效信号」：只有 `cmd=0x02` 波形正常而指标卡不动，通常是下位机未发 `0x03` 或 exe 版本过旧。

### 4.2 历史数据
- 按起止时间筛选 SQLite 中保存的测量记录，切换页签自动刷新并把时间上限更新到当前时刻；
- 表格列：时间（本地 `yyyy-MM-dd HH:mm:ss`）、心率、血氧、PI、质量、有效标志；数值统一两位小数；
- 点 **导出 CSV** 保存到本地，格式为 `time,hr_bpm,spo2_pct,pi_pct,quality,valid`，数值固定 `QString::number(...,'f',2)` 两位小数。

### 4.3 设备设置
- 串口选择、连接/断开；
- 报警阈值下发与回读：**心率报警上限**（30~200 bpm）、**血氧报警下限**（70~100 %）；
- 采集/上传开关、时间同步、恢复默认阈值。

### 4.4 存储管理
- 读取 W25Q32 事件分页、清空事件日志、恢复默认阈值；
- 表格列「时间 / 事件 / 心率 / 血氧 / PI」，事件类型中文映射：心率过高 / 血氧过低 / 开机记录 / 恢复默认；
- 未对时记录显示「未对时（开机 N 秒）」；连接或切页自动读取第 0 页。

---

## 5. 数据存储与导出格式

### 5.1 数据库
首次运行自动在 exe 同目录生成 `hspo2.db`（SQLite），保存测量记录与必要的配置/事件信息。建表 DDL 内嵌于 `DbManager`，不依赖外部 `schema.sql` 是否存在，仓库 `host/src/schema.sql` 供参考。

### 5.2 时间戳规则
- 测量入库时间使用 **PC 接收时刻**（而非下位机上电毫秒数），避免 1970 年或 Unix 秒显示；
- 启动时清理历史错误时间戳脏数据；
- 历史查询用 SQLite `strftime('%Y-%m-%d %H:%M:%S', ts, 'unixepoch', 'localtime')` 与 `printf('%.2f', ...)` 转为本地时间并保留两位小数。

### 5.3 CSV 格式示例

```csv
time,hr_bpm,spo2_pct,pi_pct,quality,valid
2026-12-30 09:15:34,72.00,98.00,1.35,3,1
2026-12-30 09:15:35,73.00,97.00,1.42,3,1
```

---

## 6. 压缩包目录结构

```
HrSpo2Host上位机/
├── HrSpo2Host.exe               最终可执行文件（双击运行）
├── Qt5Core.dll / Qt5Gui.dll / Qt5Widgets.dll / Qt5SerialPort.dll / Qt5Sql.dll / Qt5Svg.dll
├── libgcc_s_seh-1.dll / libstdc++-6.dll / libwinpthread-1.dll
├── D3Dcompiler_47.dll / opengl32sw.dll / libEGL.dll / libGLESv2.dll
├── platforms/、styles/、sqldrivers/、iconengines/、imageformats/、translations/   Qt 插件
└── src/                         全部源代码
    ├── HrSpo2Host.pro           qmake 工程（Qt 5.12+ / Qt 6）
    ├── CMakeLists.txt           CMake 工程（Qt 6）
    ├── main.cpp                 程序入口
    ├── mainwindow.h / .cpp      四页签主窗口、指标卡、命令下发、事件与历史展示
    ├── uitheme.h                统一 QSS 样式主题
    ├── protocol.h / .cpp        AA55 协议层：帧编解码、CRC16-CCITT、结果/事件解析
    ├── serialmanager.h / .cpp   QSerialPort 收发、自动重连、ACK 匹配与超时重试
    ├── dbmanager.h / .cpp       SQLite 建表、测量记录/报警事件读写、筛选、CSV 导出
    ├── waveformwidget.h / .cpp  QPainter 双通道滚动波形（无第三方绘图库依赖）
    └── schema.sql               SQLite DDL 与索引（缺失时 DbManager 内嵌 DDL 兜底）
```

---

## 7. 模块设计说明

### 7.1 协议层（`protocol.cpp`）
- 帧格式与下位机严格一致：`AA 55 | VER(0x01) | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)`，小端序，CRC16-CCITT；ACK 命令为 `CMD | 0x80`；
- `parseResult()` 按小端原始字节读取 `u32` 并以 `memcpy` 还原 4 字节 `float` 解析 18 B 结果帧（`ts_ms, hr, spo2, pi, quality, valid`）。**不使用 `QDataStream >> float`**：Qt 5 默认 `DoublePrecision` 会把 float 当 8 字节读，导致 `ReadPastEnd`、界面永远停在「等待有效信号」；
- `parseEvents()` 逐字节解析事件，自动兼容旧固件 11 B/新固件 12 B 步长（12 B 含 1 B 保留位），避免错位产生 `16777216`、`4813.5` 等垃圾数值。

### 7.2 串口管理（`serialmanager.cpp`）
- `QSerialPort` 115200 8N1，收发缓冲按 `AA55` 帧头做状态机解帧并校验 CRC16；
- 上行帧 SEQ 去重、ACK 与请求 SEQ 匹配、超时重试；重连时重置去重序号，避免 ACK 帧干扰去重；
- 原始帧日志实时打印 `RX seq=... cmd=0x03 len=18 [HR=.. SP=.. PI=.. Q=.. V=..]`，便于现场定位。

### 7.3 主窗口（`mainwindow.cpp`）
四页签结构见第 4 节；连接后自动完成配置读取、时间同步与上传/采集开启，无需手工逐条发命令。

### 7.4 数据库与 CSV（`dbmanager.cpp`）
见第 5 节；DDL 内嵌兜底，查询统一本地时间格式。

### 7.5 波形控件（`waveformwidget.cpp`）
基于 `QPainter` 自绘红/红外双通道滚动曲线，自动按窗口范围缩放，无第三方依赖。

---

## 8. 从源代码重新构建

需要 Qt Widgets、Qt SerialPort、Qt SQL 三个模块。

**qmake（Qt 5 / Qt 6）**
```bash
cd src
qmake HrSpo2Host.pro
mingw32-make -j4
```

**CMake（Qt 6）**
```bash
cmake -S src -B build
cmake --build build
```

**部署运行库（脱离 Qt Creator 双击运行时）**
```bash
"D:/QT/5.14.2/mingw73_64/bin/windeployqt.exe" HrSpo2Host.exe
copy "D:/QT/5.14.2/mingw73_64/bin/libgcc_s_seh-1.dll" .
copy "D:/QT/5.14.2/mingw73_64/bin/libstdc++-6.dll" .
copy "D:/QT/5.14.2/mingw73_64/bin/libwinpthread-1.dll" .
```

本次交付的 `HrSpo2Host.exe` 与所需 DLL、插件已平铺在同一目录并完成部署验证，解压后可直接运行。

---

## 9. 验证记录与常见问题排查

### 9.1 实测验证要点
- 串口连接后自动读配置、对时、开上传与采集，LCD 顶栏显示北京时间；
- 实时波形正确，每秒稳定解析一条 `cmd=0x03`，HR/SpO₂/PI/QUAL 指标卡正常出值；
- 历史数据与导出 CSV 时间为本地当前时间，HR/SpO₂/PI 两位小数；
- 存储管理事件中文可读，无 `16777216`、`4813.5` 等错位垃圾值。

### 9.2 常见问题

1. **双击 exe 报找不到 `Qt5SerialPort.dll`**：运行库未部署到 exe 同目录，请将随包 DLL/插件与 exe 放在同一目录，或执行 `windeployqt`。
2. **qmake 报 `Cannot find file: xxx.pro`**：工程放在了含中文的路径下，移到纯英文路径。
3. **有波形但指标卡一直「等待有效信号」、历史为空**：确认使用的是本压缩包中的最终 exe；旧版 `parseResult()` 浮点读取错误会导致结果帧全部解析失败。原始帧日志中的 `[HR=.. SP=.. PI=.. Q=.. V=..]` 可直接核对解析结果。
4. **历史/CSV 时间是 1970 年或 Unix 秒**：旧版把上电毫秒数误作 Unix 时间；本版已按 PC 接收时刻入库并以本地时间显示。
5. **存储管理出现巨大异常数值**：旧版按 12 B 切分固件实际 11 B 的事件帧造成错位；本版已兼容两种步长，同时固件已统一为 12 B/条。Flash 中旧错位记录可在存储管理页「清空记录」后重新采集。

---

## 10. 声明

本项目为**教学演示设备，不是医疗器械**；心率、血氧及灌注指数均为经验估算值，不可用于任何临床判断。
