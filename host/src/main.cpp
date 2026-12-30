#include "mainwindow.h"
#include "uitheme.h"
#include <QApplication>
#include <QMetaType>
#include <QFont>
#include <QStyleFactory>

int main(int argc, char *argv[])
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication a(argc, argv);
    qRegisterMetaType<HostProto::Frame>("HostProto::Frame");

    a.setStyle(QStyleFactory::create("Fusion"));
    QFont uiFont("Microsoft YaHei UI", 9);
    a.setFont(uiFont);
    a.setStyleSheet(QString::fromUtf8(kUiTheme));

    MainWindow w;
    w.show();
    return a.exec();
}
