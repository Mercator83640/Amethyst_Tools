#include "simwindow.h"
#include <QApplication>

int main(int argc, char *argv[])
{
    QApplication a(argc, argv);
    a.setApplicationName("LiCONiC StoreX Simulator");
    a.setApplicationVersion("1.0");
    SimWindow w;
    w.show();
    return a.exec();
}
