#include "dbmanager.h"
#include <QSqlQuery>
#include <QSqlQueryModel>
#include <QSqlError>
#include <QVariant>
#include <QFile>
#include <QTextStream>
#include <QCoreApplication>
#include <QDir>
#include <QUuid>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QStringConverter>
#endif

#if QT_VERSION < QT_VERSION_CHECK(5, 15, 0)
#define DB_SPLIT_SKIP QString::SkipEmptyParts
#else
#define DB_SPLIT_SKIP Qt::SkipEmptyParts
#endif

DbManager::DbManager(QObject *parent) : QObject(parent)
{
    m_connName = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_db = QSqlDatabase::addDatabase("QSQLITE", m_connName);
}

DbManager::~DbManager()
{
    if (m_db.isOpen()) m_db.close();
    QSqlDatabase::removeDatabase(m_connName);
}

bool DbManager::isOpen() const { return m_db.isOpen(); }

/* 内嵌 DDL：即使构建目录里没有 schema.sql 也能建表，避免部署路径问题 */
static const char *kEmbeddedSchema = R"SQL(
CREATE TABLE IF NOT EXISTS device (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    name TEXT NOT NULL DEFAULT 'CH32V208-HR-SPO2',
    firmware_ver TEXT DEFAULT 'V1.0',
    last_sync_time INTEGER,
    created_at INTEGER NOT NULL DEFAULT (strftime('%s','now'))
);
CREATE TABLE IF NOT EXISTS measurement (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER NOT NULL,
    ts INTEGER NOT NULL,
    hr REAL,
    spo2 REAL,
    pi REAL,
    quality INTEGER DEFAULT 0,
    valid INTEGER DEFAULT 1,
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE INDEX IF NOT EXISTS idx_measurement_ts ON measurement(ts);
CREATE INDEX IF NOT EXISTS idx_measurement_dev_ts ON measurement(device_id, ts);
CREATE INDEX IF NOT EXISTS idx_measurement_hr ON measurement(hr);
CREATE INDEX IF NOT EXISTS idx_measurement_spo2 ON measurement(spo2);
CREATE TABLE IF NOT EXISTS event (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER NOT NULL,
    ts INTEGER NOT NULL,
    type INTEGER NOT NULL,
    hr REAL,
    spo2 REAL,
    pi REAL,
    detail TEXT,
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE INDEX IF NOT EXISTS idx_event_ts ON event(ts);
CREATE TABLE IF NOT EXISTS waveform_snapshot (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER NOT NULL,
    ts INTEGER NOT NULL,
    event_id INTEGER,
    sample_rate INTEGER DEFAULT 100,
    waveform BLOB NOT NULL,
    FOREIGN KEY (device_id) REFERENCES device(id),
    FOREIGN KEY (event_id) REFERENCES event(id)
);
CREATE INDEX IF NOT EXISTS idx_wave_ts ON waveform_snapshot(ts);
CREATE TABLE IF NOT EXISTS config_snapshot (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER NOT NULL,
    ts INTEGER NOT NULL,
    hr_high INTEGER,
    spo2_low INTEGER,
    raw BLOB,
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE TABLE IF NOT EXISTS sync_log (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER NOT NULL,
    pc_time INTEGER NOT NULL,
    mcu_time INTEGER NOT NULL,
    drift_ms INTEGER,
    sync_at INTEGER NOT NULL DEFAULT (strftime('%s','now')),
    FOREIGN KEY (device_id) REFERENCES device(id)
);
CREATE TABLE IF NOT EXISTS frame_log (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    device_id INTEGER,
    ts INTEGER NOT NULL DEFAULT (strftime('%s','now')),
    direction INTEGER,
    hex TEXT
);
CREATE INDEX IF NOT EXISTS idx_frame_ts ON frame_log(ts);
INSERT OR IGNORE INTO device (id, name, firmware_ver) VALUES (1, 'CH32V208-HR-SPO2', 'V1.0');
)SQL";

bool DbManager::init(const QString &dbPath, QString *err)
{
    m_db.setDatabaseName(dbPath);
    if (!m_db.open()) {
        if (err) *err = m_db.lastError().text();
        return false;
    }

    /* 优先读程序目录的 schema.sql，读不到就用内嵌 DDL 兜底 */
    QString sql;
    QString schemaPath = QCoreApplication::applicationDirPath() + "/schema.sql";
    if (!QFile::exists(schemaPath)) schemaPath = "schema.sql";
    QFile f(schemaPath);
    if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        sql = QString::fromUtf8(f.readAll());
        f.close();
    } else {
        sql = QString::fromUtf8(kEmbeddedSchema);
    }

    QSqlQuery q(m_db);
    for (const QString &stmt : sql.split(';', DB_SPLIT_SKIP)) {
        const QString s = stmt.trimmed();
        if (s.isEmpty() || s.startsWith("--")) continue;
        if (!q.exec(s)) {
            if (err) *err = q.lastError().text() + " @ " + s.left(80);
            return false;
        }
    }
    /* 清理旧版本以“上电毫秒/1000”误写入的时间戳记录（远小于 2001 年 Unix 秒） */
    q.exec("DELETE FROM measurement WHERE ts < 1000000000");
    return true;
}

QString DbManager::buildWhere(const Filter &f, QVariantList &params) const
{
    QStringList cond;
    cond << "device_id = 1";
    if (f.from.isValid()) { cond << "ts >= ?"; params << f.from.toSecsSinceEpoch(); }
    if (f.to.isValid())   { cond << "ts <= ?"; params << f.to.toSecsSinceEpoch(); }
    if (f.hrMin >= 0)     { cond << "hr >= ?";  params << f.hrMin; }
    if (f.hrMax >= 0)     { cond << "hr <= ?";  params << f.hrMax; }
    if (f.spo2Min >= 0)   { cond << "spo2 >= ?";params << f.spo2Min; }
    if (f.spo2Max >= 0)   { cond << "spo2 <= ?";params << f.spo2Max; }
    return cond.join(" AND ");
}

bool DbManager::insertMeasurement(qint64 tsSec, float hr, float spo2, float pi,
                                  int quality, int valid, quint64 deviceId)
{
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO measurement(device_id,ts,hr,spo2,pi,quality,valid) "
              "VALUES(?,?,?,?,?,?,?)");
    q.addBindValue(QVariant::fromValue(deviceId));
    q.addBindValue(tsSec); q.addBindValue(hr); q.addBindValue(spo2);
    q.addBindValue(pi);    q.addBindValue(quality); q.addBindValue(valid);
    return q.exec();
}

bool DbManager::insertEvent(qint64 tsSec, int type, float hr, float spo2, float pi,
                            const QString &detail, quint64 deviceId)
{
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO event(device_id,ts,type,hr,spo2,pi,detail) VALUES(?,?,?,?,?,?,?)");
    q.addBindValue(QVariant::fromValue(deviceId));
    q.addBindValue(tsSec); q.addBindValue(type); q.addBindValue(hr);
    q.addBindValue(spo2);  q.addBindValue(pi);   q.addBindValue(detail);
    return q.exec();
}

bool DbManager::insertSyncLog(qint64 pcTime, qint64 mcuTime, qint64 driftMs, quint64 deviceId)
{
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO sync_log(device_id,pc_time,mcu_time,drift_ms) VALUES(?,?,?,?)");
    q.addBindValue(QVariant::fromValue(deviceId));
    q.addBindValue(pcTime); q.addBindValue(mcuTime); q.addBindValue(driftMs);
    return q.exec();
}

bool DbManager::insertConfigSnapshot(quint16 hrHigh, quint8 spo2Low,
                                     const QByteArray &raw, quint64 deviceId)
{
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO config_snapshot(device_id,ts,hr_high,spo2_low,raw) "
              "VALUES(?,?,?,?,?)");
    q.addBindValue(QVariant::fromValue(deviceId));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(hrHigh); q.addBindValue(spo2Low); q.addBindValue(raw);
    return q.exec();
}

bool DbManager::appendFrameLog(int direction, const QByteArray &raw, quint64 deviceId)
{
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO frame_log(device_id,ts,direction,hex) VALUES(?,?,?,?)");
    q.addBindValue(QVariant::fromValue(deviceId));
    q.addBindValue(QDateTime::currentSecsSinceEpoch());
    q.addBindValue(direction);
    q.addBindValue(QString::fromLatin1(raw.toHex(' ')));
    return q.exec();
}

void DbManager::purgeFrameLogs(int keepHours)
{
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM frame_log WHERE ts < ?");
    q.addBindValue(QDateTime::currentSecsSinceEpoch() - qint64(keepHours) * 3600);
    q.exec();
}

QSqlQueryModel *DbManager::measurementModel(const Filter &f, QObject *parent)
{
    QVariantList params;
    const QString where = buildWhere(f, params);
    QSqlQuery q(m_db);
    q.prepare("SELECT strftime('%Y-%m-%d %H:%M:%S', ts, 'unixepoch', 'localtime') AS '时间', "
              "printf('%.2f', hr) AS '心率bpm', "
              "printf('%.2f', spo2) AS '血氧%', "
              "printf('%.2f', pi) AS 'PI%', "
              "quality AS '质量', valid AS '有效' "
              "FROM measurement WHERE " + where + " ORDER BY ts DESC LIMIT 5000");
    for (const QVariant &v : params) q.addBindValue(v);
    if (!q.exec()) return nullptr;
    auto *model = new QSqlQueryModel(parent);
    model->setQuery(q);
    model->setHeaderData(0, Qt::Horizontal, "时间");
    return model;
}

QVector<QPointF> DbManager::trend(const QString &column, const Filter &f, int limit)
{
    QVector<QPointF> out;
    if (column != "hr" && column != "spo2" && column != "pi") return out;
    QVariantList params;
    const QString where = buildWhere(f, params);
    QSqlQuery q(m_db);
    q.prepare("SELECT ts, " + column + " FROM measurement WHERE " + where +
              " ORDER BY ts ASC LIMIT ?");
    for (const QVariant &v : params) q.addBindValue(v);
    q.addBindValue(limit);
    if (!q.exec()) return out;
    while (q.next()) {
        bool okTs = false, okVal = false;
        qint64 ts = q.value(0).toLongLong(&okTs);
        double v = q.value(1).toDouble(&okVal);
        if (okTs && okVal) out.append(QPointF(double(ts), v));
    }
    return out;
}

bool DbManager::exportCsv(const QString &path, const Filter &f, QString *err)
{
    QVariantList params;
    const QString where = buildWhere(f, params);
    QSqlQuery q(m_db);
    q.prepare("SELECT ts,hr,spo2,pi,quality,valid FROM measurement WHERE " +
              where + " ORDER BY ts ASC");
    for (const QVariant &v : params) q.addBindValue(v);
    if (!q.exec()) { if (err) *err = q.lastError().text(); return false; }

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        if (err) *err = file.errorString();
        return false;
    }
    QTextStream ts(&file);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    ts.setEncoding(QStringConverter::Utf8);
#else
    ts.setCodec("UTF-8");
#endif
    ts << "time,hr_bpm,spo2_pct,pi_pct,quality,valid\n";
    while (q.next()) {
        /* 时间是 Unix 秒：导出成与界面一致的本地可读时间；数值统一保留两位小数 */
        const QDateTime dt = QDateTime::fromSecsSinceEpoch(q.value(0).toLongLong());
        ts << dt.toString("yyyy-MM-dd HH:mm:ss") << ','
           << QString::number(q.value(1).toDouble(), 'f', 2) << ','
           << QString::number(q.value(2).toDouble(), 'f', 2) << ','
           << QString::number(q.value(3).toDouble(), 'f', 2) << ','
           << q.value(4).toInt() << ','
           << q.value(5).toInt() << '\n';
    }
    file.close();
    return true;
}
