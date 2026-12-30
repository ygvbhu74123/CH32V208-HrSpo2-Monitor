#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QByteArray>
#include "protocol.h"

class QTabWidget;
class QLabel;
class QPushButton;
class QSpinBox;
class QDateTimeEdit;
class QTableView;
class QPlainTextEdit;
class QComboBox;
class QSqlQueryModel;
class QStandardItemModel;
class SerialManager;
class DbManager;
class WaveformWidget;

class MainWindow : public QMainWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onFrame(const HostProto::Frame &f);
    void onAck(quint8 originalCmd, const QByteArray &payload, bool timeout);
    void onConnected(bool ok);
    void onLog(const QString &text);

    void openSelectedPort();
    void refreshHistory();
    void exportCsv();
    void applyConfig();
    void readConfig();
    void syncTime();
    void startAcq();
    void stopAcq();
    void setUpload(bool on);
    void setControl(bool upload, bool acq);
    void readStoragePage(int page);
    void clearEvents();
    void resetDefault();

private:
    QWidget *buildRealtimeTab();
    QWidget *buildHistoryTab();
    QWidget *buildSettingsTab();
    QWidget *buildStorageTab();
    void showStatus(const QString &text);

    SerialManager *m_serial = nullptr;
    DbManager *m_db = nullptr;

    QTabWidget *m_tabs = nullptr;
    QComboBox *m_portCombo = nullptr;

    /* 实时监测页：数值 + 副标题 + 连接状态 */
    QLabel *m_lblHr = nullptr, *m_lblSpo2 = nullptr, *m_lblPi = nullptr;
    QLabel *m_lblQuality = nullptr, *m_lblConn = nullptr, *m_lblDrift = nullptr;
    QLabel *m_lblFlashCfg = nullptr;
    QLabel *m_connDot = nullptr;
    QLabel *m_lblHrSub = nullptr, *m_lblSpo2Sub = nullptr;
    QLabel *m_lblPiSub = nullptr, *m_lblQualitySub = nullptr;

    WaveformWidget *m_wave = nullptr, *m_trend = nullptr;
    QPlainTextEdit *m_log = nullptr;

    QDateTimeEdit *m_dtFrom = nullptr, *m_dtTo = nullptr;
    QSpinBox *m_sbHrMin = nullptr, *m_sbHrMax = nullptr;
    QSpinBox *m_sbSpo2Min = nullptr, *m_sbSpo2Max = nullptr;
    QTableView *m_tvHistory = nullptr;
    QSqlQueryModel *m_histModel = nullptr;

    QSpinBox *m_sbHrHigh = nullptr, *m_sbSpo2Low = nullptr;

    QTableView *m_tvEvents = nullptr;
    QStandardItemModel *m_eventModel = nullptr;
    QLabel *m_lblStoragePage = nullptr;
    int m_storagePage = 0;
    qint64 m_syncPcSec = 0;
    bool m_acqRunning = true;
    bool m_uploadEnabled = true;
};

#endif // MAINWINDOW_H
