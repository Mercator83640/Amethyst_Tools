#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QTimer>
#include <QLabel>
#include "liconiccomm.h"
#include "logwidget.h"

namespace Ui { class MainWindow; }

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow();

private slots:
    // Connexion
    void onConnectClicked();
    void onDisconnectClicked();
    void onRefreshPorts();

    // Commandes handling
    void onResetClicked();
    void onActivateClicked();
    void onDeactivateClicked();
    void onOpenGateClicked();
    void onCloseGateClicked();
    void onTerminateAccessClicked();
    void onImportClicked();
    void onExportClicked();
    void onPickClicked();
    void onPlaceClicked();
    void onShakerOnClicked();
    void onShakerOffClicked();

    // Consignes environnement
    void onSetTempClicked();
    void onSetHumClicked();
    void onSetCO2Clicked();
    void onSetN2Clicked();

    // Polling automatique
    void onPollTimerTimeout();
    void onPollToggled(bool checked);

    // Log
    void onAppendLog(const QString &msg, bool isError);
    void onClearLog();

private:
    void setupUi();
    void setupConnections();
    void refreshSerialPorts();
    void setConnectedState(bool connected);
    void setStatusIndicator(bool ready);
    void runWithReady(std::function<bool()> action, const QString &actionName);

    Ui::MainWindow *ui;
    LiconicComm    *m_liconic;
    QTimer         *m_pollTimer;

    // Indicateurs status bar
    QLabel *m_lblStatus;
    QLabel *m_lblReady;
    QLabel *m_lblTemp;
    QLabel *m_lblHum;
    QLabel *m_lblCO2;
};

#endif // MAINWINDOW_H
