#include "mainwindow.h"
#include <QApplication>
#include <QSurfaceFormat>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName("LiCONiC StoreX Controller");
    a.setApplicationVersion("1.0");
    a.setOrganizationName("LiCONiC");

    MainWindow w;
    w.show();
    return a.exec();
}
