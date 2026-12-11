#ifndef SIMWINDOW_H
#define SIMWINDOW_H

#include <QMainWindow>
#include <QLabel>
#include <QTimer>
#include "storeximulator.h"

class QComboBox;
class QPushButton;
class QTextEdit;
class QSpinBox;
class QDoubleSpinBox;
class QProgressBar;
class QCheckBox;
class QTableWidget;

class SimWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit SimWindow(QWidget *parent = nullptr);
    ~SimWindow();

private slots:
    void onStartClicked();
    void onStopClicked();
    void onRefreshPorts();
    void onStateChanged();
    void onLog(const QString &msg, bool isError = false);
    void onInjectError();
    void onForceReady();
    void onClearLog();
    void onEnvEditFinished();
    void onEnvironmentTick();
    void onGeometryEdited();
    void onXferToggled(bool present);
    void onInventoryChanged();
    void onInventoryCellClicked(int row, int column);

private:
    void buildUi();
    void setRunningState(bool running);
    void updateStatusPanel();

    StorexImulator *m_sim;
    QTimer         *m_envTimer;   // variations lentes de T/RH/CO2

    // Widgets clés (pointeurs gardés pour mise à jour)
    QComboBox    *m_cbPort;
    QPushButton  *m_btnStart;
    QPushButton  *m_btnStop;

    // Panneau état
    QLabel *m_lblReady;
    QLabel *m_lblComm;
    QLabel *m_lblHandling;
    QLabel *m_lblShaker;
    QLabel *m_lblSlot;
    QLabel *m_lblLevel;
    QLabel *m_lblCurrentOp;
    QLabel *m_lblErrCode;
    QLabel *m_lblShovel;

    // Environnement (affichage)
    QLabel *m_lblTempActual;
    QLabel *m_lblHumActual;
    QLabel *m_lblCO2Actual;
    QLabel *m_lblN2Actual;

    // Environnement (consignes éditables directement sur le simulateur)
    QDoubleSpinBox *m_dspTemp;
    QDoubleSpinBox *m_dspHum;
    QDoubleSpinBox *m_dspCO2;
    QDoubleSpinBox *m_dspN2;

    // Géométrie simulée (DM29 / DM25) et station de transfert (1813)
    QSpinBox    *m_spStackers;
    QSpinBox    *m_spLevels;
    QLabel      *m_lblCapacity;
    QCheckBox   *m_chkXfer;

    // Inventaire : une colonne par cassette, niveau 1 en bas
    QTableWidget *m_tblInv;
    QLabel       *m_lblInvCount;

    // Injection d'erreur
    QSpinBox    *m_spErrCode;

    // Journal
    QTextEdit   *m_log;
};

#endif // SIMWINDOW_H
