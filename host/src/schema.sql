-- ============================================================
-- 便携式心率血氧终端 Qt 上位机 SQLite 建表语句
-- 首次运行执行本文件（Qt 中可用 QSqlQuery 逐条执行）
-- 设计原则：measurement 按 1Hz 存；100Hz 原始 PPG 不入库，
--           只在报警时保存前后 10 秒波形快照。
-- ============================================================

PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;

-- 设备信息
CREATE TABLE IF NOT EXISTS device (
    id              INTEGER PRIMARY KEY AUTOINCREMENT,
    name            TEXT    NOT NULL DEFAULT 'CH32V208-HR-SPO2',
    firmware_ver    TEXT    DEFAULT 'V1.0',
    last_sync_time  INTEGER,             -- Unix 秒
    created_at      INTEGER NOT NULL DEFAULT (strftime('%s','now'))
);

-- 测量记录：1Hz
CREATE TABLE IF NOT EXISTS measurement (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER NOT NULL,
    ts          INTEGER NOT NULL,        -- Unix 秒
    hr          REAL,                    -- bpm
    spo2        REAL,                    -- %（估算值）
    pi          REAL,                    -- 灌注指数 %
    quality     INTEGER DEFAULT 0,       -- 0=差 1=一般 2=良好
    valid       INTEGER DEFAULT 1,
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE INDEX IF NOT EXISTS idx_measurement_ts       ON measurement(ts);
CREATE INDEX IF NOT EXISTS idx_measurement_dev_ts   ON measurement(device_id, ts);
CREATE INDEX IF NOT EXISTS idx_measurement_hr       ON measurement(hr);
CREATE INDEX IF NOT EXISTS idx_measurement_spo2     ON measurement(spo2);

-- 事件记录（心率越限/血氧越限/开机/恢复默认）
CREATE TABLE IF NOT EXISTS event (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER NOT NULL,
    ts          INTEGER NOT NULL,
    type        INTEGER NOT NULL,        -- 1=HR_HI 2=SpO2_LO 3=BOOT 4=RESET
    hr          REAL,
    spo2        REAL,
    pi          REAL,
    detail      TEXT,
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE INDEX IF NOT EXISTS idx_event_ts ON event(ts);

-- 报警前后 10 秒波形快照（可选，避免数据库膨胀）
CREATE TABLE IF NOT EXISTS waveform_snapshot (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER NOT NULL,
    ts          INTEGER NOT NULL,
    event_id    INTEGER,
    sample_rate INTEGER DEFAULT 100,
    waveform    BLOB NOT NULL,           -- 打包的 Red/IR 数组，建议小端 uint32 交错
    FOREIGN KEY (device_id) REFERENCES device(id),
    FOREIGN KEY (event_id)  REFERENCES event(id)
);
CREATE INDEX IF NOT EXISTS idx_wave_ts ON waveform_snapshot(ts);

-- 配置快照（每次写阈值/恢复默认保存一份）
CREATE TABLE IF NOT EXISTS config_snapshot (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER NOT NULL,
    ts          INTEGER NOT NULL,
    hr_high     INTEGER,
    spo2_low    INTEGER,
    raw         BLOB,                    -- 原始下位机配置帧
    FOREIGN KEY (device_id) REFERENCES device(id)
);

-- 时间同步日志：记录 PC/MCU 时间与漂移
CREATE TABLE IF NOT EXISTS sync_log (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER NOT NULL,
    pc_time     INTEGER NOT NULL,        -- Unix 秒（下发时刻）
    mcu_time    INTEGER NOT NULL,        -- MCU 回读秒
    drift_ms    INTEGER,                 -- (mcu_time - pc_time) * 1000
    sync_at     INTEGER NOT NULL DEFAULT (strftime('%s','now')),
    FOREIGN KEY (device_id) REFERENCES device(id)
);

-- 原始帧日志：调试窗口使用，可定期清理
CREATE TABLE IF NOT EXISTS frame_log (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id   INTEGER,
    ts          INTEGER NOT NULL DEFAULT (strftime('%s','now')),
    direction   INTEGER,                 -- 0=RX 1=TX
    hex         TEXT
);
CREATE INDEX IF NOT EXISTS idx_frame_ts ON frame_log(ts);

-- 默认设备（Qt 首次初始化后插入）
INSERT OR IGNORE INTO device (id, name, firmware_ver) VALUES (1, 'CH32V208-HR-SPO2', 'V1.0');
