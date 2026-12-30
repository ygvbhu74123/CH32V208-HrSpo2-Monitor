#ifndef WAVEFORMWIDGET_H
#define WAVEFORMWIDGET_H

#include <QWidget>
#include <QVector>
#include <QColor>
#include <QString>

/* 无第三方依赖的双通道滚动曲线控件，用 QPainter 直接画。
 * 深色示波器风格：红色 = 通道 A，青色 = 通道 B。 */
class WaveformWidget : public QWidget
{
    Q_OBJECT
public:
    explicit WaveformWidget(QWidget *parent = nullptr);

    void appendSample(quint32 red, quint32 ir);   /* PPG 原始值 */
    void appendValues(double a, double b);        /* 通用双通道（趋势曲线） */
    void clear();
    void setChannelNames(const QString &a, const QString &b);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    static const int CAPACITY = 600;
    QVector<double> m_a, m_b;
    int m_head = 0;
    int m_count = 0;
    QString m_nameA = "RED";
    QString m_nameB = "IR";
};

#endif // WAVEFORMWIDGET_H
