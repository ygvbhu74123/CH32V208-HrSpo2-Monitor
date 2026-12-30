# 上位机源代码说明（HrSpo2Host · Qt 心率血氧数据管理终端）

- **最终可执行文件**：`HrSpo2Host.exe`（Windows x64，Qt 5.14.2 + MinGW 7.3 构建，同目录已部署全部运行库与插件，可独立双击运行）
- **对应压缩包**：`HrSpo2Host上位机_源代码与exe.zip`
- **功能**：串口连接下位机、实时双通道 PPG 波形与指标卡、历史数据查询与 CSV 导出、报警阈值配置、时间同步、W25Q32 事件存储管理

---

## 1. 压缩包目录结构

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

> 压缩包中不含 `Makefile*`、`.qmake.stash`、`.pro.user`、`*.o`、`moc_*`、`object_script.*`、`release/`、旧版 exe 备份、`hspo2.db`、`measurement.csv` 等中间文件或运行期数据。首次运行会在 exe 同目录自动生成 `hspo2.db`。

---

## 2. 运行方法

1. 解压 `HrSpo2Host上位机_源代码与exe.zip`。
2. 双击 `HrSpo2Host.exe`（所需 DLL 与插件已与 exe 同目录部署，无需安装 Qt）。
3. 在「设备设置」页选择 CH340/USB-TTL 对应的 COM 口（115200 8N1），点击连接；连接成功后自动读配置、自动对时、开启上传与采集。
4. 「实时监测」页查看 PPG 波形、HR/SpO₂/PI/QUAL 指标卡；「历史数据」页按时间筛选并导出 CSV；「存储管理」页读取/清空 W25Q32 事件并恢复默认阈值。
5. 上位机不参与实时测量与报警判定，拔掉串口后下位机仍能独立工作。

> 工程路径请使用**纯英文目录**。MinGW 版 qmake 5.14 不能正确解析含中文的路径，否则会报 `Cannot find file: xxx.pro`。

---

## 3. 从源代码重新构建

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

## 4. 模块设计说明

### 4.1 协议层（`protocol.cpp`）
- 帧格式与下位机严格一致：`AA 55 | VER(0x01) | CMD | SEQ(2) | LEN(2) | PAYLOAD | CRC16(2)`，小端序，CRC16-CCITT；ACK 命令为 `CMD | 0x80`。
- `parseResult()` 按小端原始字节读取 `u32` 并以 `memcpy` 还原 4 字节 `float` 解析 18 B 结果帧（`ts_ms, hr, spo2, pi, quality, valid`）。**不使用 `QDataStream >> float`**：Qt 5 默认 `DoublePrecision` 会把 float 当 8 字节读，导致 `ReadPastEnd`、界面永远停在「等待有效信号」。
- `parseEvents()` 逐字节解析事件，自动兼容旧固件 11 B/新固件 12 B 步长（12 B 含 1 B 保留位），避免错位产生 `16777216`、`4813.5` 等垃圾数值。

### 4.2 串口管理（`serialmanager.cpp`）
- `QSerialPort` 115200 8N1，收发缓冲按 `AA55` 帧头做状态机解帧并校验 CRC16；
- 上行帧 SEQ 去重、ACK 与请求 SEQ 匹配、超时重试；重连时重置去重序号，避免 ACK 帧干扰去重；
- 原始帧日志实时打印 `RX seq=... cmd=0x03 len=18 [HR=.. SP=.. PI=.. Q=.. V=..]`，便于现场定位。

### 4.3 主窗口（`mainwindow.cpp`）
- **实时监测**：双通道滚动波形、四张指标卡（HR / SpO₂ / PI / QUAL），连接后自动下发时间同步与 `upload=1, acq=1`；
- **历史数据**：按时间范围筛选 SQLite 记录，切页自动刷新并把时间上限更新到当前时刻；数值统一两位小数，时间显示 `yyyy-MM-dd HH:mm:ss` 本地时间；
- **设备设置**：串口选择、连接/断开、报警阈值下发与回读、采集/上传开关、时间同步、恢复默认；
- **存储管理**：读取 W25Q32 事件分页、清空事件日志、恢复默认阈值；表格列「时间 / 事件 / 心率 / 血氧 / PI」，事件类型中文映射（心率过高 / 血氧过低 / 开机记录 / 恢复默认），未对时记录显示「未对时（开机 N 秒）」；连接或切页自动读取第 0 页。

### 4.4 数据库与 CSV（`dbmanager.cpp`）
- 建表 DDL 内嵌兜底，不依赖外部 `schema.sql` 是否存在；
- 测量入库时间使用 **PC 接收时刻**（而非下位机上电毫秒数），启动时清理历史错误时间戳脏数据；
- 历史查询用 SQLite `strftime('%Y-%m-%d %H:%M:%S', ts, 'unixepoch', 'localtime')` 与 `printf('%.2f', ...)`；
- CSV 表头 `time,hr_bpm,spo2_pct,pi_pct,quality,valid`，时间为本地 `yyyy-MM-dd HH:mm:ss`，HR/SpO₂/PI 固定保留两位小数。

### 4.5 波形控件（`waveformwidget.cpp`）
基于 `QPainter` 自绘红/红外双通道滚动曲线，自动按窗口范围缩放，无第三方依赖。

---

## 5. 常见问题排查

1. **双击 exe 报找不到 `Qt5SerialPort.dll`**：运行库未部署到 exe 同目录，请将随包 DLL/插件与 exe 放在同一目录，或执行 `windeployqt`。
2. **qmake 报 `Cannot find file: xxx.pro`**：工程放在了含中文的路径下，移到纯英文路径。
3. **有波形但指标卡一直「等待有效信号」、历史为空**：确认使用的是本压缩包中的最终 exe；旧版 `parseResult()` 浮点读取错误会导致结果帧全部解析失败。原始帧日志中的 `[HR=.. SP=.. PI=.. Q=.. V=..]` 可直接核对解析结果。
4. **历史/CSV 时间是 1970 年或 Unix 秒**：旧版把上电毫秒数误作 Unix 时间；本版已按 PC 接收时刻入库并以本地时间显示。
5. **存储管理出现巨大异常数值**：旧版按 12 B 切分固件实际 11 B 的事件帧造成错位；本版已兼容两种步长，同时固件已统一为 12 B/条。Flash 中旧错位记录可在存储管理页「清空记录」后重新采集。

---

## 6. 声明

本项目为**教学演示设备，不是医疗器械**；心率、血氧及灌注指数均为经验估算值，不可用于任何临床判断。
