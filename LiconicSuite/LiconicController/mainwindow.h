#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QTimer>
#include <QLabel>
#include <functional>
#include "liconiccomm.h"
#include "logwidget.h"

class QSpinBox;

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

    // Adressage : N <-> cassette / niveau
    void onIndexChanged();
    void onSlotLevelChanged();
    void onAddressingConfigChanged();

private:
    void setupUi();
    void setupConnections();
    void refreshSerialPorts();
    void setConnectedState(bool connected);
    void setStatusIndicator(bool ready);

    // Séquence commune : Ready-Bit à 1 -> action -> attente Ready -> erreur
    bool runWithReady(std::function<bool()> action, const QString &actionName);
    // Idem, en écrivant d'abord DM0 / DM5 d'après les champs affichés
    bool runPlateMove(const QString &actionName, std::function<bool()> command);
    void reportHandlingError(const QString &actionName);
    void failAction(const QString &msg);

    // Station de transfert (RD 1813)
    bool xferStationFree(const QString &actionName);
    bool confirmXferHasPlate(const QString &actionName);

    // Adressage
    void loadAddressingSettings();
    void saveAddressingSettings();
    void applyAddressingConfig();
    void readMachineGeometry();
    void updateAddressingState();

    Ui::MainWindow *ui;
    LiconicComm    *m_liconic;
    QTimer         *m_pollTimer;

    // Indicateurs status bar
    QLabel *m_lblStatus;
    QLabel *m_lblReady;
    QLabel *m_lblTemp;
    QLabel *m_lblHum;
    QLabel *m_lblCO2;

    // Adressage
    QSpinBox *m_spIndex       = nullptr;   // N (numéro linéaire, 1-based)
    QSpinBox *m_spSlot        = nullptr;   // cassette -> DM0
    QSpinBox *m_spLevel       = nullptr;   // niveau   -> DM5
    QSpinBox *m_spLevelsCfg   = nullptr;   // L = NbNestPerHotel
    QSpinBox *m_spStackersCfg = nullptr;   // nombre de cassettes
    QLabel   *m_lblAddrInfo   = nullptr;   // comparaison avec DM25 / DM29

    bool m_connected          = false;
    int  m_machineLevels      = 0;         // DM25 (0 = non lu)
    int  m_machineStackers    = 0;         // DM29 (0 = non lu)
    bool m_addressingMismatch = false;     // config != automate -> mouvements bloqués
};

#endif // MAINWINDOW_H
