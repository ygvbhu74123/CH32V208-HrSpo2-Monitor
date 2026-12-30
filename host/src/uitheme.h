#ifndef UI_THEME_H
#define UI_THEME_H

/* 统一主题：浅色仪表盘 + 深色示波器。
 * 界面元素只依赖 objectName / 动态属性，换配色只需修改这段 QSS。 */
static const char *kUiTheme = R"(
QMainWindow, QDialog {
    background: #f3f6fb;
}
QWidget { color: #1e293b; }

/* ---- 顶部条 / 卡片 ---- */
QFrame#pageBanner, QFrame#card, QFrame#metricCard, QGroupBox {
    background: #ffffff;
    border: 1px solid #e2e8f0;
    border-radius: 12px;
}
QFrame#pageBanner { border-left: 4px solid #2563eb; }
QLabel#h1 { font-size: 19px; font-weight: 700; color: #0f172a; }
QLabel#h2 { font-size: 12px; color: #64748b; }
QLabel#sectionTitle { font-size: 14px; font-weight: 600; color: #1e293b; }
QLabel#sectionHint { font-size: 11px; color: #94a3b8; }
QLabel#fieldLabel { font-size: 12px; color: #64748b; }

/* ---- 连接状态胶囊 ---- */
QFrame#connPill {
    background: #eef2f7;
    border: 1px solid #e2e8f0;
    border-radius: 14px;
    padding: 2px 10px;
}
QFrame#connPill[state="on"] { background: #e8f8ef; border-color: #bbf7d0; }
QFrame#connPill[state="off"] { background: #f1f5f9; border-color: #e2e8f0; }
QFrame#connPill QLabel { color: #64748b; font-size: 12px; }
QFrame#connPill[state="on"] QLabel { color: #15803d; }
QLabel#statusDot { min-width: 10px; max-width: 10px; min-height: 10px; max-height: 10px;
                   border-radius: 5px; background: #94a3b8; }
QLabel#statusDot[state="on"] { background: #22c55e; }
QLabel#statusDot[state="off"] { background: #94a3b8; }

/* ---- 指标卡 ---- */
QFrame#metricCard { padding: 2px; }
QFrame#metricCard[tone="hr"]      { border-top: 3px solid #ef4444; }
QFrame#metricCard[tone="spo2"]    { border-top: 3px solid #06b6d4; }
QFrame#metricCard[tone="pi"]      { border-top: 3px solid #8b5cf6; }
QFrame#metricCard[tone="quality"] { border-top: 3px solid #10b981; }
QLabel#metricCaption { font-size: 12px; color: #64748b; }
QLabel#metricValue { font-size: 34px; font-weight: 700; color: #0f172a; }
QLabel#metricValue[state="alert"] { color: #ef4444; }
QLabel#metricUnit { font-size: 12px; color: #94a3b8; padding-bottom: 6px; }
QLabel#metricSub { font-size: 11px; color: #94a3b8; }

/* ---- 页签 ---- */
QTabWidget::pane {
    border: 1px solid #e2e8f0;
    border-radius: 12px;
    background: #f3f6fb;
    top: -1px;
    margin-top: 10px;
}
QTabBar::tab {
    background: transparent;
    color: #64748b;
    padding: 9px 20px;
    margin-right: 6px;
    border-radius: 8px;
    font-size: 13px;
    min-width: 96px;
}
QTabBar::tab:selected {
    background: #ffffff;
    color: #1d4ed8;
    font-weight: 600;
    border: 1px solid #e2e8f0;
}
QTabBar::tab:hover:!selected { background: #e8eef7; }

/* ---- 按钮 ---- */
QPushButton {
    background: #ffffff;
    border: 1px solid #d6dfea;
    border-radius: 8px;
    padding: 8px 14px;
    color: #334155;
    min-height: 18px;
}
QPushButton:hover { background: #f1f5f9; border-color: #a9b9cd; }
QPushButton:pressed { background: #e2e8f0; }
QPushButton[role="primary"] {
    background: #2563eb; border-color: #2563eb; color: #ffffff; font-weight: 600;
}
QPushButton[role="primary"]:hover { background: #1d4ed8; border-color: #1d4ed8; }
QPushButton[role="success"] {
    background: #0ea371; border-color: #0ea371; color: #ffffff; font-weight: 600;
}
QPushButton[role="success"]:hover { background: #059669; }
QPushButton[role="danger"] { color: #dc2626; border-color: #fecaca; }
QPushButton[role="danger"]:hover { background: #fef2f2; }

/* ---- 输入控件 ---- */
QComboBox, QSpinBox, QDateTimeEdit, QLineEdit {
    background: #ffffff;
    border: 1px solid #d6dfea;
    border-radius: 8px;
    padding: 6px 8px;
    min-height: 20px;
    selection-background-color: #2563eb;
}
QComboBox:focus, QSpinBox:focus, QDateTimeEdit:focus { border-color: #2563eb; }
QComboBox::drop-down { border: 0; width: 22px; }
QSpinBox::up-button, QSpinBox::down-button { width: 16px; }

/* ---- 表格 / 分组 ---- */
QTableView {
    background: #ffffff;
    alternate-background-color: #f8fafc;
    border: 1px solid #e2e8f0;
    border-radius: 10px;
    gridline-color: #eef2f7;
    selection-background-color: #dbeafe;
    selection-color: #1e293b;
}
QHeaderView::section {
    background: #f8fafc;
    border: 0;
    border-bottom: 1px solid #e2e8f0;
    padding: 8px;
    color: #475569;
    font-weight: 600;
}
QGroupBox {
    font-weight: 600;
    color: #334155;
    margin-top: 12px;
    padding-top: 16px;
}
QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 6px; color: #475569; }

/* ---- 原始帧日志（示波器风格） ---- */
QPlainTextEdit#frameLog {
    background: #0b1623;
    color: #93c5fd;
    border: 1px solid #1e3448;
    border-radius: 8px;
    font-family: Consolas, 'Courier New';
    font-size: 11px;
}
QStatusBar { background: #ffffff; color: #64748b; border-top: 1px solid #e2e8f0; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 0; }
QScrollBar::handle:vertical { background: #cbd5e1; border-radius: 5px; min-height: 30px; }
QScrollBar::handle:vertical:hover { background: #94a3b8; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar:horizontal { background: transparent; height: 10px; }
QScrollBar::handle:horizontal { background: #cbd5e1; border-radius: 5px; min-width: 30px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
)";

#endif // UI_THEME_H
