#include "mainwindow.h"
#include "serialmanager.h"
#include "dbmanager.h"
#include "waveformwidget.h"

#include <QTabWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QDateTimeEdit>
#include <QTableView>
#include <QPlainTextEdit>
#include <QComboBox>
#include <QSqlQueryModel>
#include <QStandardItemModel>
#include <QStandardItem>
#include <QFileDialog>
#include <QMessageBox>
#include <QCoreApplication>
#include <QDir>
#include <QSerialPortInfo>
#include <QDataStream>
#include <QHeaderView>
#include <QDateTime>
#include <QGroupBox>
#include <QFrame>
#include <QStatusBar>
#include <functional>

namespace {

void repolish(QWidget *w)
{
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void setAlert(QLabel *label, bool alert)
{
    label->setProperty("state", alert ? "alert" : "normal");
    repolish(label);
}

void setRole(QPushButton *button, const char *role)
{
    button->setProperty("role", role);
}

QFrame *makePageBanner(const QString &title, const QString &subtitle)
{
    auto *f = new QFrame;
    f->setObjectName("pageBanner");
    auto *l = new QHBoxLayout(f);
    l->setContentsMargins(16, 11, 16, 11);
    l->setSpacing(14);
    auto *h1 = new QLabel(title);  h1->setObjectName("h1");
    auto *h2 = new QLabel(subtitle); h2->setObjectName("h2");
    l->addWidget(h1);
    l->addWidget(h2);
    l->addStretch(1);
    return f;
}

QFrame *makeMetricCard(const QString &caption, const QString &unit, const QString &tone,
                       QLabel **value, QLabel **sub)
{
    auto *card = new QFrame;
    card->setObjectName("metricCard");
    card->setProperty("tone", tone);
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(16, 14, 16, 14);
    v->setSpacing(3);

    auto *cap = new QLabel(caption);
    cap->setObjectName("metricCaption");
    *value = new QLabel("--");
    (*value)->setObjectName("metricValue");
    auto *u = new QLabel(unit);
    u->setObjectName("metricUnit");
    *sub = new QLabel("等待有效信号");
    (*sub)->setObjectName("metricSub");

    auto *valRow = new QHBoxLayout;
    valRow->setContentsMargins(0, 0, 0, 0);
    valRow->setSpacing(6);
    valRow->addWidget(*value);
    valRow->addWidget(u, 0, Qt::AlignBottom);
    valRow->addStretch(1);

    v->addWidget(cap);
    v->addLayout(valRow);
    v->addWidget(*sub);
    return card;
}

QString qualityHint(int q)
{
    /* 下位机 quality 为等级：0=无效 1=一般 2=良好 */
    if (q >= 2) return "信号稳定，可用于演示";
    if (q == 1) return "信号一般，请固定手指";
    return "信号无效，请重新放置";
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("便携式心率血氧终端 · 数据管理上位机 V1.1");
    resize(1180, 800);
    setMinimumSize(980, 680);

    m_serial = new SerialManager(this);
    m_db = new DbManager(this);
    QString dbErr;
    const QString dbPath = QCoreApplication::applicationDirPath() + "/hspo2.db";
    if (!m_db->init(dbPath, &dbErr))
        QMessageBox::warning(this, "数据库", "初始化失败：" + dbErr);

    m_tabs = new QTabWidget(this);
    m_tabs->addTab(buildRealtimeTab(), "实时监测");
    m_tabs->addTab(buildHistoryTab(),  "历史数据");
    m_tabs->addTab(buildSettingsTab(), "设备设置");
    m_tabs->addTab(buildStorageTab(),  "存储管理");
    setCentralWidget(m_tabs);
    m_trend->setChannelNames("HR", "SpO2");
    /* 切到历史数据页时自动把时间上限拉到当前时间并刷新，测完直接能看到新记录 */
    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int idx) {
        if (idx == 1) {
            m_dtTo->setDateTime(QDateTime::currentDateTime().addSecs(60));
            refreshHistory();
        } else if (idx == 3) {
            m_storagePage = 0;                 /* 进入存储管理页自动读取第 0 页 */
            readStoragePage(0);
        }
    });

    connect(m_serial, &SerialManager::frameReceived, this, &MainWindow::onFrame);
    connect(m_serial, &SerialManager::ackReceived,   this, &MainWindow::onAck);
    connect(m_serial, &SerialManager::connectionChanged, this, &MainWindow::onConnected);
    connect(m_serial, &SerialManager::logMessage, this, &MainWindow::onLog);

    m_dtFrom->setDateTime(QDateTime::currentDateTime().addDays(-1));
    m_dtTo->setDateTime(QDateTime::currentDateTime().addSecs(60));
    refreshHistory();

    const auto ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &info : ports)
        m_portCombo->addItem(info.portName() + "  " + info.description(), info.portName());
    showStatus("请选择串口并连接；血氧为估算值，仅用于教学演示，非医疗器械。");
}

MainWindow::~MainWindow() = default;

void MainWindow::showStatus(const QString &text)
{
    statusBar()->showMessage(text, 8000);
}

/* ---------------- 页签 1：实时监测 ---------------- */
QWidget *MainWindow::buildRealtimeTab()
{
    auto *w = new QWidget;
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(12);

    auto *banner = makePageBanner("实时监测", "PPG 波形 · 心率 / 血氧 / 灌注指数");
    auto *pill = new QFrame;
    pill->setObjectName("connPill");
    auto *pillLayout = new QHBoxLayout(pill);
    pillLayout->setContentsMargins(2, 0, 2, 0);
    pillLayout->setSpacing(8);
    m_connDot = new QLabel;
    m_connDot->setObjectName("statusDot");
    m_connDot->setProperty("state", "off");
    m_lblConn = new QLabel("未连接");
    m_lblConn->setObjectName("h2");
    pillLayout->addWidget(m_connDot);
    pillLayout->addWidget(m_lblConn);
    qobject_cast<QHBoxLayout *>(banner->layout())->addWidget(pill);
    root->addWidget(banner);

    auto *metrics = new QHBoxLayout;
    metrics->setSpacing(12);
    metrics->addWidget(makeMetricCard("心率 HR", "bpm", "hr", &m_lblHr, &m_lblHrSub));
    metrics->addWidget(makeMetricCard("血氧 SpO2", "%", "spo2", &m_lblSpo2, &m_lblSpo2Sub));
    metrics->addWidget(makeMetricCard("灌注指数 PI", "%", "pi", &m_lblPi, &m_lblPiSub));
    metrics->addWidget(makeMetricCard("信号质量", "级", "quality", &m_lblQuality, &m_lblQualitySub));
    root->addLayout(metrics);

    auto *scope = new QFrame;
    scope->setObjectName("card");
    auto *sv = new QVBoxLayout(scope);
    sv->setContentsMargins(14, 12, 14, 12);
    sv->setSpacing(8);
    auto *sh = new QHBoxLayout;
    auto *st = new QLabel("PPG 波形"); st->setObjectName("sectionTitle");
    auto *ss = new QLabel("100 Hz · 6 秒滚动窗口 · 高亮 = Red，浅色 = IR");
    ss->setObjectName("sectionHint");
    sh->addWidget(st); sh->addSpacing(10); sh->addWidget(ss); sh->addStretch(1);
    m_wave = new WaveformWidget;
    m_wave->setMinimumHeight(230);
    sv->addLayout(sh);
    sv->addWidget(m_wave, 1);
    root->addWidget(scope, 1);

    auto *logCard = new QFrame;
    logCard->setObjectName("card");
    auto *lv = new QVBoxLayout(logCard);
    lv->setContentsMargins(14, 10, 14, 10);
    lv->setSpacing(6);
    auto *lh = new QHBoxLayout;
    auto *lt = new QLabel("原始帧日志"); lt->setObjectName("sectionTitle");
    auto *ls = new QLabel("最近 500 帧 · AA55 协议原始数据"); ls->setObjectName("sectionHint");
    lh->addWidget(lt); lh->addSpacing(10); lh->addWidget(ls); lh->addStretch(1);
    m_log = new QPlainTextEdit;
    m_log->setObjectName("frameLog");
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(500);
    m_log->setMinimumHeight(84);
    m_log->setMaximumHeight(132);
    lv->addLayout(lh);
    lv->addWidget(m_log);
    root->addWidget(logCard);
    return w;
}

/* ---------------- 页签 2：历史数据 ---------------- */
QWidget *MainWindow::buildHistoryTab()
{
    auto *w = new QWidget;
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(12);

    root->addWidget(makePageBanner("历史数据", "按时间与数值区间筛选，支持趋势查看与 CSV 导出"));

    auto *filter = new QFrame;
    filter->setObjectName("card");
    auto *fl = new QHBoxLayout(filter);
    fl->setContentsMargins(14, 10, 14, 10);
    fl->setSpacing(8);

    m_dtFrom = new QDateTimeEdit;
    m_dtTo = new QDateTimeEdit;
    m_dtFrom->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    m_dtTo->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    m_dtFrom->setCalendarPopup(true);
    m_dtTo->setCalendarPopup(true);
    m_dtFrom->setMinimumWidth(158);
    m_dtTo->setMinimumWidth(158);

    auto *lTime = new QLabel("时间"); lTime->setObjectName("fieldLabel");
    auto *lTo = new QLabel("→");    lTo->setObjectName("fieldLabel");
    fl->addWidget(lTime); fl->addWidget(m_dtFrom); fl->addWidget(lTo); fl->addWidget(m_dtTo);
    fl->addSpacing(10);

    m_sbHrMin = new QSpinBox;   m_sbHrMax = new QSpinBox;
    m_sbSpo2Min = new QSpinBox; m_sbSpo2Max = new QSpinBox;
    m_sbHrMin->setRange(0, 250);   m_sbHrMax->setRange(0, 250);
    m_sbSpo2Min->setRange(0, 100); m_sbSpo2Max->setRange(0, 100);
    m_sbHrMax->setValue(250);      m_sbSpo2Max->setValue(100);
    for (QSpinBox *s : {m_sbHrMin, m_sbHrMax, m_sbSpo2Min, m_sbSpo2Max}) s->setFixedWidth(62);

    auto *lHr = new QLabel("HR"); lHr->setObjectName("fieldLabel");
    auto *lSp = new QLabel("SpO2"); lSp->setObjectName("fieldLabel");
    auto *lTilde1 = new QLabel("~"); lTilde1->setObjectName("fieldLabel");
    auto *lTilde2 = new QLabel("~"); lTilde2->setObjectName("fieldLabel");
    fl->addWidget(lHr); fl->addWidget(m_sbHrMin); fl->addWidget(lTilde1); fl->addWidget(m_sbHrMax);
    fl->addSpacing(10);
    fl->addWidget(lSp); fl->addWidget(m_sbSpo2Min); fl->addWidget(lTilde2); fl->addWidget(m_sbSpo2Max);
    fl->addStretch(1);

    auto *btnQuery = new QPushButton("查询");
    auto *btnExport = new QPushButton("导出 CSV");
    setRole(btnQuery, "primary");
    connect(btnQuery, &QPushButton::clicked, this, &MainWindow::refreshHistory);
    connect(btnExport, &QPushButton::clicked, this, &MainWindow::exportCsv);
    fl->addWidget(btnQuery);
    fl->addWidget(btnExport);
    root->addWidget(filter);

    m_tvHistory = new QTableView;
    m_tvHistory->horizontalHeader()->setStretchLastSection(true);
    m_tvHistory->verticalHeader()->setVisible(false);
    m_tvHistory->setAlternatingRowColors(true);
    root->addWidget(m_tvHistory, 1);

    auto *trendCard = new QFrame;
    trendCard->setObjectName("card");
    auto *tv = new QVBoxLayout(trendCard);
    tv->setContentsMargins(14, 10, 14, 10);
    tv->setSpacing(6);
    auto *th = new QHBoxLayout;
    auto *tt = new QLabel("历史趋势"); tt->setObjectName("sectionTitle");
    auto *ts = new QLabel("心率（高亮）/ 血氧（浅色）"); ts->setObjectName("sectionHint");
    th->addWidget(tt); th->addSpacing(10); th->addWidget(ts); th->addStretch(1);
    m_trend = new WaveformWidget;
    m_trend->setMinimumHeight(150);
    tv->addLayout(th);
    tv->addWidget(m_trend);
    root->addWidget(trendCard);
    return w;
}

/* ---------------- 页签 3：设备设置 ---------------- */
QWidget *MainWindow::buildSettingsTab()
{
    auto *w = new QWidget;
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(12);

    root->addWidget(makePageBanner("设备设置", "串口连接 · 报警阈值 · 采集控制与时间同步"));

    auto *portBox = new QGroupBox("串口连接  ·  115200 8N1");
    auto *portLayout = new QHBoxLayout(portBox);
    portLayout->setSpacing(10);
    m_portCombo = new QComboBox;
    auto *btnRefresh = new QPushButton("刷新端口");
    auto *btnOpen = new QPushButton("连接");
    auto *btnClose = new QPushButton("断开");
    setRole(btnOpen, "primary");
    connect(btnOpen, &QPushButton::clicked, this, &MainWindow::openSelectedPort);
    connect(btnClose, &QPushButton::clicked, m_serial, &SerialManager::closePort);
    connect(btnRefresh, &QPushButton::clicked, this, [this] {
        const QString current = m_portCombo->currentData().toString();
        m_portCombo->clear();
        for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts()) {
            m_portCombo->addItem(info.portName() + "  " + info.description(), info.portName());
        }
        const int idx = m_portCombo->findData(current);
        if (idx >= 0) m_portCombo->setCurrentIndex(idx);
        showStatus("已刷新串口列表");
    });
    portLayout->addWidget(new QLabel("端口"));
    portLayout->addWidget(m_portCombo, 1);
    portLayout->addWidget(btnRefresh);
    portLayout->addWidget(btnOpen);
    portLayout->addWidget(btnClose);
    root->addWidget(portBox);

    auto *cfgBox = new QGroupBox("报警阈值  ·  写入 W25Q32（A/B 双备份 + CRC16）");
    auto *cfgLayout = new QFormLayout(cfgBox);
    m_sbHrHigh = new QSpinBox;  m_sbHrHigh->setRange(30, 200);  m_sbHrHigh->setValue(120);
    m_sbSpo2Low = new QSpinBox; m_sbSpo2Low->setRange(70, 100); m_sbSpo2Low->setValue(94);
    m_sbHrHigh->setFixedWidth(120);
    m_sbSpo2Low->setFixedWidth(120);
    cfgLayout->addRow("心率上限 bpm", m_sbHrHigh);
    cfgLayout->addRow("血氧下限 %", m_sbSpo2Low);
    auto *btnApply = new QPushButton("下发并保存");
    auto *btnRead = new QPushButton("读取下位机配置");
    setRole(btnApply, "primary");
    connect(btnApply, &QPushButton::clicked, this, &MainWindow::applyConfig);
    connect(btnRead,  &QPushButton::clicked, this, &MainWindow::readConfig);
    auto *cfgBtns = new QHBoxLayout;
    cfgBtns->addWidget(btnApply); cfgBtns->addWidget(btnRead); cfgBtns->addStretch(1);
    cfgLayout->addRow(cfgBtns);
    root->addWidget(cfgBox);

    auto *ctlBox = new QGroupBox("采集与时钟");
    auto *ctlLayout = new QGridLayout(ctlBox);
    ctlLayout->setHorizontalSpacing(10);
    ctlLayout->setVerticalSpacing(10);
    auto *btnStart = new QPushButton("开始采集");
    auto *btnStop  = new QPushButton("停止采集");
    auto *btnUploadOn  = new QPushButton("开启上传");
    auto *btnUploadOff = new QPushButton("关闭上传");
    auto *btnSync = new QPushButton("时间同步");
    setRole(btnStart, "success");
    setRole(btnStop, "danger");
    setRole(btnSync, "primary");
    for (QPushButton *b : {btnStart, btnStop, btnUploadOn, btnUploadOff, btnSync})
        b->setFixedWidth(150);
    m_lblDrift = new QLabel("上次同步：无");
    m_lblDrift->setObjectName("h2");
    connect(btnStart, &QPushButton::clicked, this, &MainWindow::startAcq);
    connect(btnStop,  &QPushButton::clicked, this, &MainWindow::stopAcq);
    connect(btnUploadOn,  &QPushButton::clicked, this, [this]{ setUpload(true); });
    connect(btnUploadOff, &QPushButton::clicked, this, [this]{ setUpload(false); });
    connect(btnSync, &QPushButton::clicked, this, &MainWindow::syncTime);
    ctlLayout->addWidget(btnStart, 0, 0); ctlLayout->addWidget(btnStop, 0, 1);
    ctlLayout->addWidget(btnUploadOn, 1, 0); ctlLayout->addWidget(btnUploadOff, 1, 1);
    ctlLayout->addWidget(btnSync, 2, 0);  ctlLayout->addWidget(m_lblDrift, 2, 1);
    root->addWidget(ctlBox);

    auto *note = new QLabel("说明：血氧值由经验公式估算，仅用于教学演示，非医疗器械。");
    note->setObjectName("sectionHint");
    root->addWidget(note);
    root->addStretch(1);
    return w;
}

/* ---------------- 页签 4：存储管理 ---------------- */
QWidget *MainWindow::buildStorageTab()
{
    auto *w = new QWidget;
    auto *root = new QVBoxLayout(w);
    root->setContentsMargins(18, 14, 18, 14);
    root->setSpacing(12);

    root->addWidget(makePageBanner("存储管理", "下位机报警记录与阈值配置（保存在 W25Q32 芯片）"));

    auto *cfgCard = new QFrame;
    cfgCard->setObjectName("card");
    auto *cf = new QHBoxLayout(cfgCard);
    cf->setContentsMargins(14, 12, 14, 12);
    m_lblFlashCfg = new QLabel("当前阈值：未读取（连接后自动读取）");
    m_lblFlashCfg->setObjectName("sectionTitle");
    auto *hint = new QLabel("配置双备份保存 · 掉电不丢失");
    hint->setObjectName("sectionHint");
    cf->addWidget(m_lblFlashCfg); cf->addSpacing(12); cf->addWidget(hint); cf->addStretch(1);
    root->addWidget(cfgCard);

    auto *btnBox = new QHBoxLayout;
    btnBox->setSpacing(8);
    auto *btnRead = new QPushButton("刷新当前页");
    auto *btnPrev = new QPushButton("上一页");
    auto *btnNext = new QPushButton("下一页");
    auto *btnClear = new QPushButton("清空记录");
    auto *btnReset = new QPushButton("恢复默认阈值");
    setRole(btnRead, "primary");
    setRole(btnClear, "danger");
    setRole(btnReset, "danger");
    m_lblStoragePage = new QLabel("第 0 页");
    m_lblStoragePage->setObjectName("sectionHint");
    connect(btnRead,  &QPushButton::clicked, this, [this]{ readStoragePage(m_storagePage); });
    connect(btnPrev,  &QPushButton::clicked, this, [this]{
        if (m_storagePage > 0) readStoragePage(m_storagePage - 1);
        else showStatus("已经是第一页");
    });
    connect(btnNext,  &QPushButton::clicked, this, [this]{ readStoragePage(m_storagePage + 1); });
    connect(btnClear, &QPushButton::clicked, this, &MainWindow::clearEvents);
    connect(btnReset, &QPushButton::clicked, this, &MainWindow::resetDefault);
    btnBox->addWidget(btnRead); btnBox->addWidget(btnPrev); btnBox->addWidget(btnNext);
    btnBox->addSpacing(8); btnBox->addWidget(m_lblStoragePage);
    btnBox->addStretch(1);
    btnBox->addWidget(btnClear); btnBox->addWidget(btnReset);
    root->addLayout(btnBox);

    m_eventModel = new QStandardItemModel(0, 5, this);
    m_eventModel->setHorizontalHeaderLabels({"时间", "事件", "心率 (bpm)", "血氧 (%)", "PI (%)"});
    m_tvEvents = new QTableView;
    m_tvEvents->setModel(m_eventModel);
    m_tvEvents->horizontalHeader()->setStretchLastSection(true);
    m_tvEvents->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_tvEvents->verticalHeader()->setVisible(false);
    m_tvEvents->setAlternatingRowColors(true);
    m_tvEvents->setEditTriggers(QAbstractItemView::NoEditTriggers);
    root->addWidget(m_tvEvents, 1);

    auto *note = new QLabel(
        "说明：这里列出下位机触发报警时自动保存的记录（每页 8 条）。\n"
        "· 时间：触发报警时的北京时间；显示“未对时”的记录产生于连接上位机对时之前，清空记录后重新采集即恢复正常。\n"
        "· 事件：心率过高 / 血氧过低，阈值在“设备设置”页修改并写入下位机。\n"
        "· PI 为灌注指数（%），数值越低表示末梢血流越弱。");
    note->setObjectName("sectionHint");
    note->setWordWrap(true);
    root->addWidget(note);
    return w;
}

/* ---------------- 收帧处理 ---------------- */
void MainWindow::onFrame(const HostProto::Frame &f)
{
    using namespace HostProto;
    if (f.cmd == CmdPpgBatch) {
        PpgBatch b;
        if (parsePpg(f.payload, b))
            for (const PpgSample &s : b.samples) m_wave->appendSample(s.red, s.ir);
        return;
    }
    if (f.cmd == CmdResult) {
        ResultData r;
        if (!parseResult(f.payload, r)) return;
        const bool valid = (r.valid != 0);

        const bool hrAlert = valid && r.hr > m_sbHrHigh->value();
        m_lblHr->setText(valid ? QString::number(r.hr, 'f', 0) : "--");
        m_lblHrSub->setText(valid
                            ? QString("阈值 %1 bpm · %2").arg(m_sbHrHigh->value())
                              .arg(hrAlert ? "越限" : "正常")
                            : "未检出稳定脉搏峰");
        setAlert(m_lblHr, hrAlert);

        const bool spoAlert = valid && r.spo2 < m_sbSpo2Low->value();
        m_lblSpo2->setText(valid ? QString::number(r.spo2, 'f', 0) : "--");
        m_lblSpo2Sub->setText(valid
                              ? QString("阈值 %1 % · %2").arg(m_sbSpo2Low->value())
                                .arg(spoAlert ? "越限" : "正常")
                              : "待脉搏稳定后计算");
        setAlert(m_lblSpo2, spoAlert);

        /* 即使 valid=0 也显示实测 PI 与质量等级，便于定位是灌注不足还是峰检测失败 */
        const int q = int(r.quality);
        const bool lowPi = (r.pi < 0.10f);
        m_lblPi->setText(QString::number(r.pi, 'f', 2));
        m_lblPiSub->setText(lowPi ? "PI 偏低，请调整手指位置/力度"
                                  : (r.pi < 0.5f ? "灌注偏低，请调整手指位置" : "灌注正常"));
        m_lblQuality->setText(valid ? QString("%1 级").arg(q) : "0 级");
        m_lblQualitySub->setText(valid ? qualityHint(q)
                                       : (lowPi ? "灌注不足，未检出脉搏"
                                                : "无规律脉搏峰，请保持手指静止"));

        if (valid) {
            m_trend->appendValues(double(r.hr), double(r.spo2));
            /* 入库时间用 PC 接收时刻：下位机 ts_ms 是上电毫秒数，不是 Unix 时间，
               直接 /1000 会得到 1970 年附近的时间戳，历史查询永远筛不出来 */
            m_db->insertMeasurement(QDateTime::currentSecsSinceEpoch(),
                                    r.hr, r.spo2, r.pi, r.quality, r.valid);
        }
        return;
    }
    if (f.cmd == CmdAlarmEvent) {
        const auto events = parseEvents(f.payload);
        for (const EventRecord &e : events) {
            /* 未对时（时间戳 < 2020 年）用 PC 当前时间入库，避免存下 1970 年的记录 */
            const qint64 ts = (e.tsSec >= 1577836800U)
                                  ? qint64(e.tsSec)
                                  : QDateTime::currentSecsSinceEpoch();
            m_db->insertEvent(ts, e.type, e.hrX10 / 10.0f,
                              e.spo2X10 / 10.0f, e.piX100 / 100.0f, "下位机推送");
        }
        showStatus(QString("收到 %1 条报警事件").arg(events.size()));
    }
}

void MainWindow::onAck(quint8 originalCmd, const QByteArray &payload, bool timeout)
{
    using namespace HostProto;
    if (timeout) { showStatus("命令超时（已重发 3 次）"); return; }

    switch (originalCmd) {
    case CmdDevInfo:
        showStatus("设备信息：" + QString::fromUtf8(payload));
        break;
    case CmdReadCfg: {
        quint16 hi = 0; quint8 lo = 0;
        if (parseConfig(payload, hi, lo)) {
            m_sbHrHigh->setValue(hi);
            m_sbSpo2Low->setValue(lo);
            m_lblFlashCfg->setText(QString("W25Q32 配置：HR上限 %1 / SpO2下限 %2")
                                   .arg(hi).arg(lo));
            showStatus("已读取下位机配置");
        }
        break;
    }
    case CmdTimeSync: {
        if (payload.size() < 4) break;
        QDataStream ds(payload);
        ds.setByteOrder(QDataStream::LittleEndian);
        quint32 mcu = 0; ds >> mcu;
        const qint64 drift = qint64(mcu) - m_syncPcSec;
        m_lblDrift->setText(QString("上次同步 %1 · 漂移 %2 ms")
                            .arg(QDateTime::fromSecsSinceEpoch(m_syncPcSec).toString("HH:mm:ss"))
                            .arg(drift * 1000));
        m_db->insertSyncLog(m_syncPcSec, mcu, drift * 1000);
        showStatus(QString("时间同步完成，漂移 %1 ms").arg(drift * 1000));
        break;
    }
    case CmdReadStorage: {
        const auto events = parseEvents(payload);
        m_eventModel->removeRows(0, m_eventModel->rowCount());   /* 分页替换，不再累加 */
        for (const EventRecord &e : events) {
            const int row = m_eventModel->rowCount();
            m_eventModel->insertRow(row);

            /* 时间：下位机对时后写入的是 Unix 秒；未对时的旧记录只有开机秒数（如 10），
               直接显示会变成 1970 年，因此标明“未对时” */
            QString timeText;
            if (e.tsSec >= 1577836800U)   /* 2020-01-01 之后才认为是有效 Unix 时间 */
                timeText = QDateTime::fromSecsSinceEpoch(qint64(e.tsSec)).toString("yyyy-MM-dd HH:mm:ss");
            else if (e.tsSec > 0)
                timeText = QString("未对时（开机 %1 秒）").arg(e.tsSec);
            else
                timeText = "未对时";

            QString typeText;
            switch (e.type) {
            case 1: typeText = "心率过高"; break;
            case 2: typeText = "血氧过低"; break;
            case 3: typeText = "开机记录"; break;
            case 4: typeText = "恢复默认"; break;
            default: typeText = QString("其他 (%1)").arg(int(e.type)); break;
            }

            m_eventModel->setItem(row, 0, new QStandardItem(timeText));
            m_eventModel->setItem(row, 1, new QStandardItem(typeText));
            m_eventModel->setItem(row, 2, new QStandardItem(QString::number(e.hrX10 / 10.0, 'f', 1)));
            m_eventModel->setItem(row, 3, new QStandardItem(QString::number(e.spo2X10 / 10.0, 'f', 1)));
            m_eventModel->setItem(row, 4, new QStandardItem(QString::number(e.piX100 / 100.0, 'f', 2)));
        }
        if (m_lblStoragePage)
            m_lblStoragePage->setText(QString("第 %1 页 · 本页 %2 条").arg(m_storagePage).arg(events.size()));
        if (events.isEmpty()) showStatus("本页没有记录：可能已到最后一页，或还没有产生报警事件");
        else showStatus(QString("已读取第 %1 页，共 %2 条报警记录").arg(m_storagePage).arg(events.size()));
        break;
    }
    case CmdWriteCfg:
        m_db->insertConfigSnapshot(quint16(m_sbHrHigh->value()), quint8(m_sbSpo2Low->value()),
                                   payload);
        showStatus("配置已写入并回读确认");
        break;
    case CmdClearEvents:
        m_eventModel->removeRows(0, m_eventModel->rowCount());
        showStatus("事件日志已清空");
        break;
    case CmdResetDefault:
        m_sbHrHigh->setValue(120);
        m_sbSpo2Low->setValue(94);
        showStatus("已恢复默认配置");
        break;
    case CmdControl:
        if (payload.size() >= 4) {
            showStatus(QString("下位机状态：ID=0x%1 传感器=%2 FIFO=%3 采集=%4")
                       .arg(quint8(payload.at(0)), 2, 16, QChar('0'))
                       .arg(quint8(payload.at(1)) ? "OK" : "ERR")
                       .arg(quint8(payload.at(2)))
                       .arg(quint8(payload.at(3)) ? "开" : "关"));
        } else {
            showStatus("控制命令已执行");
        }
        break;
    default:
        break;
    }
}

void MainWindow::onConnected(bool ok)
{
    m_lblConn->setText(ok ? "已连接" : "未连接");
    m_connDot->setProperty("state", ok ? "on" : "off");
    if (QFrame *pill = qobject_cast<QFrame *>(m_lblConn->parentWidget())) {
        pill->setProperty("state", ok ? "on" : "off");
        repolish(pill);
    }
    repolish(m_connDot);
    if (ok) {
        m_serial->send(HostProto::CmdDevInfo);
        readConfig();
        syncTime();   /* 连接即自动对时，下位机 LCD 时钟与事件时间戳随之生效 */
        /* 连接/重连后把界面上的采集与上传状态同步给下位机，避免下位机停留在旧开关状态 */
        setControl(m_uploadEnabled, m_acqRunning);
        if (m_tabs && m_tabs->currentIndex() == 3) {   /* 正在看存储管理页则顺手刷新 */
            m_storagePage = 0;
            readStoragePage(0);
        }
    }
}

void MainWindow::onLog(const QString &text)
{
    m_log->appendPlainText(QDateTime::currentDateTime().toString("HH:mm:ss.zzz") + "  " + text);
}

/* ---------------- 命令下发 ---------------- */
static QByteArray lePayload(std::function<void(QDataStream&)> fill)
{
    QByteArray p;
    QDataStream ds(&p, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    fill(ds);
    return p;
}

void MainWindow::openSelectedPort()
{
    const QString name = m_portCombo->currentData().toString();
    if (name.isEmpty()) { showStatus("没有可用串口"); return; }
    m_serial->openPort(name);
}

void MainWindow::applyConfig()
{
    QByteArray p = lePayload([this](QDataStream &ds){
        ds << quint16(m_sbHrHigh->value()) << quint8(m_sbSpo2Low->value());
    });
    m_serial->send(HostProto::CmdWriteCfg, p);
}

void MainWindow::readConfig()
{
    m_serial->send(HostProto::CmdReadCfg);
}

void MainWindow::syncTime()
{
    m_syncPcSec = QDateTime::currentSecsSinceEpoch();
    QByteArray p = lePayload([this](QDataStream &ds){ ds << quint32(m_syncPcSec); });
    m_serial->send(HostProto::CmdTimeSync, p);
}

void MainWindow::setControl(bool upload, bool acq)
{
    m_uploadEnabled = upload;
    m_acqRunning = acq;
    QByteArray p = lePayload([this](QDataStream &ds){
        ds << quint8(m_uploadEnabled ? 1 : 0) << quint8(m_acqRunning ? 1 : 0);
    });
    m_serial->send(HostProto::CmdControl, p);
}

void MainWindow::startAcq()  { setControl(m_uploadEnabled, true); }
void MainWindow::stopAcq()   { setControl(m_uploadEnabled, false); }
void MainWindow::setUpload(bool on) { setControl(on, m_acqRunning); }

void MainWindow::readStoragePage(int page)
{
    if (page < 0) return;
    m_storagePage = page;
    QByteArray p = lePayload([page](QDataStream &ds){
        ds << quint16(page) << quint8(8);
    });
    m_serial->send(HostProto::CmdReadStorage, p);
}

void MainWindow::clearEvents()
{
    if (QMessageBox::question(this, "确认", "确定清空 W25Q32 中的全部事件日志？") == QMessageBox::Yes)
        m_serial->send(HostProto::CmdClearEvents);
}

void MainWindow::resetDefault()
{
    if (QMessageBox::question(this, "确认", "确定恢复默认阈值 120 / 94 并写入 Flash？") == QMessageBox::Yes)
        m_serial->send(HostProto::CmdResetDefault);
}

/* ---------------- 历史查询与导出 ---------------- */
void MainWindow::refreshHistory()
{
    DbManager::Filter f;
    f.from = m_dtFrom->dateTime();
    f.to = m_dtTo->dateTime();
    f.hrMin = m_sbHrMin->value();   f.hrMax = m_sbHrMax->value();
    f.spo2Min = m_sbSpo2Min->value(); f.spo2Max = m_sbSpo2Max->value();

    delete m_histModel;
    m_histModel = m_db->measurementModel(f, this);
    if (m_histModel) m_tvHistory->setModel(m_histModel);

    auto hr = m_db->trend("hr", f);
    auto sp = m_db->trend("spo2", f);
    m_trend->clear();
    const int n = qMin(hr.size(), sp.size());
    for (int i = 0; i < n; ++i) m_trend->appendValues(hr.at(i).y(), sp.at(i).y());
}

void MainWindow::exportCsv()
{
    const QString path = QFileDialog::getSaveFileName(this, "导出 CSV", "measurement.csv",
                                                       "CSV (*.csv)");
    if (path.isEmpty()) return;
    DbManager::Filter f;
    f.from = m_dtFrom->dateTime();
    f.to = m_dtTo->dateTime();
    f.hrMin = m_sbHrMin->value();   f.hrMax = m_sbHrMax->value();
    f.spo2Min = m_sbSpo2Min->value(); f.spo2Max = m_sbSpo2Max->value();
    QString err;
    if (m_db->exportCsv(path, f, &err)) showStatus("已导出：" + path);
    else QMessageBox::warning(this, "导出失败", err);
}
