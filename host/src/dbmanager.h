#ifndef DBMANAGER_H
#define DBMANAGER_H

#include <QObject>
#include <QSqlDatabase>
#include <QDateTime>
#include <QPointF>
#include <QVector>

class QSqlQueryModel;

/* ============================================================
 * SQLite 数据访问层，表结构见 schema.sql
 * 测量记录按 1Hz 存；100Hz 原始 PPG 只在波形控件里滚动显示
 * ============================================================ */
class DbManager : public QObject
{
    Q_OBJECT
public:
    struct Filter {
        QDateTime from;
        QDateTime to;
        int hrMin = -1, hrMax = -1;
        int spo2Min = -1, spo2Max = -1;
    };

    explicit DbManager(QObject *parent = nullptr);
    ~DbManager() override;

    bool init(const QString &dbPath, QString *err = nullptr);
    bool isOpen() const;

    bool insertMeasurement(qint64 tsSec, float hr, float spo2, float pi,
                           int quality, int valid, quint64 deviceId = 1);
    bool insertEvent(qint64 tsSec, int type, float hr, float spo2, float pi,
                     const QString &detail = QString(), quint64 deviceId = 1);
    bool insertSyncLog(qint64 pcTime, qint64 mcuTime, qint64 driftMs, quint64 deviceId = 1);
    bool insertConfigSnapshot(quint16 hrHigh, quint8 spo2Low, const QByteArray &raw,
                              quint64 deviceId = 1);
    bool appendFrameLog(int direction, const QByteArray &raw, quint64 deviceId = 1);
    void purgeFrameLogs(int keepHours = 24);

    QSqlQueryModel *measurementModel(const Filter &f, QObject *parent = nullptr);
    QVector<QPointF> trend(const QString &column, const Filter &f, int limit = 600);
    bool exportCsv(const QString &path, const Filter &f, QString *err = nullptr);

private:
    QString buildWhere(const Filter &f, QVariantList &params) const;
    QSqlDatabase m_db;
    QString m_connName;
};

#endif // DBMANAGER_H
