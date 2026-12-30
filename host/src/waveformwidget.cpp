#include "waveformwidget.h"
#include <QPainter>
#include <QPainterPath>
#include <QPointF>
#include <QFont>
#include <algorithm>

WaveformWidget::WaveformWidget(QWidget *parent)
    : QWidget(parent), m_a(CAPACITY, 0.0), m_b(CAPACITY, 0.0)
{
    setMinimumHeight(180);
}

void WaveformWidget::appendSample(quint32 red, quint32 ir)
{
    appendValues(double(red), double(ir));
}

void WaveformWidget::appendValues(double a, double b)
{
    m_a[m_head] = a;
    m_b[m_head] = b;
    m_head = (m_head + 1) % CAPACITY;
    if (m_count < CAPACITY) ++m_count;
    update();
}

void WaveformWidget::clear()
{
    std::fill(m_a.begin(), m_a.end(), 0.0);
    std::fill(m_b.begin(), m_b.end(), 0.0);
    m_head = 0;
    m_count = 0;
    update();
}

void WaveformWidget::setChannelNames(const QString &a, const QString &b)
{
    m_nameA = a;
    m_nameB = b;
    update();
}

static void drawChannel(QPainter &p, const QVector<double> &buf, int capacity,
                        int head, int count, const QRect &r, const QColor &color)
{
    if (count < 2) return;

    double lo = buf[(head - count + capacity) % capacity];
    double hi = lo;
    for (int i = 0; i < count; ++i) {
        const double v = buf[(head - count + i + capacity) % capacity];
        lo = qMin(lo, v);
        hi = qMax(hi, v);
    }
    if (hi - lo < 1e-6) hi = lo + 1.0;
    const double pad = (hi - lo) * 0.10;
    lo -= pad;
    hi += pad;

    QVector<QPointF> pts;
    pts.reserve(count);
    for (int i = 0; i < count; ++i) {
        const double v = buf[(head - count + i + capacity) % capacity];
        /* 最新点固定在右侧，已有数据始终铺满整个绘图区 */
        const double x = r.right() - double(count - 1 - i) / double(count - 1) * r.width();
        const double y = r.bottom() - (v - lo) / (hi - lo) * r.height();
        pts.append(QPointF(x, y));
    }

    QPainterPath path;
    path.moveTo(pts.first());
    for (int i = 1; i < pts.size(); ++i) path.lineTo(pts.at(i));

    p.setBrush(Qt::NoBrush);   /* 避免沿用上一条曲线留下的画刷导致路径被填充 */
    for (int pass = 0; pass < 3; ++pass) {
        QColor c = color;
        c.setAlpha(pass == 0 ? 38 : (pass == 1 ? 105 : 255));
        p.setPen(QPen(c, pass == 0 ? 6.0 : (pass == 1 ? 3.0 : 1.3),
                      Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
    }

    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(pts.last(), 3.2, 3.2);
    p.setBrush(Qt::NoBrush);
}

void WaveformWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    /* 示波器底色与边框 */
    p.fillRect(rect(), QColor("#0b1623"));
    QRect r = rect().adjusted(14, 26, -14, -12);

    /* 网格 */
    p.setPen(QPen(QColor("#1c3145"), 1));
    for (int i = 1; i < 5; ++i) {
        const int y = r.top() + r.height() * i / 5;
        p.drawLine(QPoint(r.left(), y), QPoint(r.right(), y));
    }
    for (int i = 1; i < 8; ++i) {
        const int x = r.left() + r.width() * i / 8;
        p.drawLine(QPoint(x, r.top()), QPoint(x, r.bottom()));
    }
    p.setPen(QPen(QColor("#29465f"), 1));
    p.drawRect(r);

    const QColor red("#ff5b6e");
    const QColor cyan("#38d9f5");
    drawChannel(p, m_a, CAPACITY, m_head, m_count, r, red);
    drawChannel(p, m_b, CAPACITY, m_head, m_count, r, cyan);

    /* 顶部图例 + 当前值 */
    QFont f = p.font();
    f.setPointSize(8);
    p.setFont(f);
    const int lastIdx = m_count > 0 ? (m_head - 1 + CAPACITY) % CAPACITY : 0;
    const QString aVal = m_count > 0 ? QString::number(m_a.at(lastIdx), 'f', 0) : "--";
    const QString bVal = m_count > 0 ? QString::number(m_b.at(lastIdx), 'f', 0) : "--";

    int x = rect().left() + 14;
    const int y = rect().top() + 16;
    p.setPen(Qt::NoPen);
    p.setBrush(red);
    p.drawEllipse(QPoint(x + 4, y), 4, 4);
    p.setPen(red);
    p.drawText(x + 12, y + 4, QString("%1  %2").arg(m_nameA, aVal));
    x += 150;
    p.setPen(Qt::NoPen);
    p.setBrush(cyan);
    p.drawEllipse(QPoint(x + 4, y), 4, 4);
    p.setPen(cyan);
    p.drawText(x + 12, y + 4, QString("%1  %2").arg(m_nameB, bVal));
}
