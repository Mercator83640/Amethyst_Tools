#include "mainwindow.h"
#include "ui_mainwindow.h"

#include <QSerialPortInfo>
#include <QGroupBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QPushButton>
#include <QComboBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QCheckBox>
#include <QSplitter>
#include <QTabWidget>
#include <QMessageBox>
#include <QStatusBar>
#include <QToolBar>
#include <QAction>
#include <functional>

// Raccourci findChild – doit être défini avant tout usage
#define W(T, name) findChild<T*>(name)

// ─── Palette sombre ──────────────────────────────────────────
static const char *STYLESHEET = R"(
QMainWindow, QWidget { background:#2b2b2b; color:#dcdcdc; }
QGroupBox {
    border:1px solid #555; border-radius:4px; margin-top:8px;
    font-weight:bold; color:#aad4f5;
}
QGroupBox::title { subcontrol-origin:margin; left:8px; padding:0 4px; }
QPushButton {
    background:#3c3f41; border:1px solid #666; border-radius:3px;
    padding:4px 10px; color:#dcdcdc; min-width:90px;
}
QPushButton:hover  { background:#4c5052; }
QPushButton:pressed{ background:#2d6099; }
QPushButton:disabled{ color:#666; background:#333; }
QPushButton#btnConnect   { background:#2d6b2d; }
QPushButton#btnConnect:hover { background:#3a8a3a; }
QPushButton#btnDisconnect{ background:#7a2d2d; }
QPushButton#btnDisconnect:hover{ background:#9a3a3a; }
QPushButton#btnReset     { background:#7a6000; }
QPushButton#btnImport    { background:#1a5f7a; }
QPushButton#btnExport    { background:#3d5f1a; }
QComboBox, QSpinBox, QDoubleSpinBox {
    background:#3c3f41; border:1px solid #666; border-radius:3px;
    padding:2px 6px; color:#dcdcdc;
}
QLabel { color:#dcdcdc; }
QLabel#lblReadyOn  { color:#44ff44; font-weight:bold; }
QLabel#lblReadyOff { color:#ff4444; font-weight:bold; }
QTabWidget::pane  { border:1px solid #555; }
QTabBar::tab      { background:#3c3f41; border:1px solid #555; padding:4px 12px; color:#aaa; }
QTabBar::tab:selected { background:#2b2b2b; color:#fff; border-bottom:none; }
QStatusBar        { background:#1e1e1e; color:#aaa; font-size:11px; }
QSplitter::handle { background:#444; }
)";

// ─────────────────────────────────────────────────────────────
MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_liconic(new LiconicComm(this))
    , m_pollTimer(new QTimer(this))
{
    ui->setupUi(this);
    setStyleSheet(STYLESHEET);
    setWindowTitle("LiCONiC StoreX Controller  –  V073 Protocol");
    resize(1100, 750);
    setupUi();
    setupConnections();
    refreshSerialPorts();
    setConnectedState(false);
}

MainWindow::~MainWindow()
{
    delete ui;
}

// ═══════════════════════════════════════════════════════════════
//  Construction de l'interface utilisateur
// ═══════════════════════════════════════════════════════════════
void MainWindow::setupUi()
{
    // ── Central widget + splitter ──────────────────────────────
    QSplitter *splitter = new QSplitter(Qt::Vertical, this);
    setCentralWidget(splitter);

    QWidget *topPanel = new QWidget;
    splitter->addWidget(topPanel);

    // Journal RS-232 en bas
    LogWidget *log = new LogWidget;
    log->setObjectName("logWidget");
    splitter->addWidget(log);
    splitter->setSizes({500, 230});

    connect(m_liconic, &LiconicComm::logMessage, log, &LogWidget::appendLog);

    // ── Layout principal du panneau haut ──────────────────────
    QVBoxLayout *mainLayout = new QVBoxLayout(topPanel);
    mainLayout->setSpacing(8);
    mainLayout->setContentsMargins(8,8,8,8);

    // ── LIGNE 1 : connexion ───────────────────────────────────
    QGroupBox *gbConn = new QGroupBox("Connexion RS-232");
    QHBoxLayout *layConn = new QHBoxLayout(gbConn);

    QLabel *lblPort = new QLabel("Port :");
    QComboBox *cbPort = new QComboBox; cbPort->setObjectName("cbPort"); cbPort->setMinimumWidth(100);
    QPushButton *btnRefresh = new QPushButton("⟳");  btnRefresh->setMaximumWidth(30);
    QPushButton *btnConnect    = new QPushButton("Connecter");    btnConnect->setObjectName("btnConnect");
    QPushButton *btnDisconnect = new QPushButton("Déconnecter");  btnDisconnect->setObjectName("btnDisconnect");

    QLabel *lblReady = new QLabel("●  HORS LIGNE");
    lblReady->setObjectName("lblReadyOff");
    m_lblReady = lblReady;

    QCheckBox *chkPoll = new QCheckBox("Polling auto (2 s)"); chkPoll->setObjectName("chkPoll");

    layConn->addWidget(lblPort);
    layConn->addWidget(cbPort);
    layConn->addWidget(btnRefresh);
    layConn->addSpacing(10);
    layConn->addWidget(btnConnect);
    layConn->addWidget(btnDisconnect);
    layConn->addSpacing(20);
    layConn->addWidget(lblReady);
    layConn->addStretch();
    layConn->addWidget(chkPoll);
    mainLayout->addWidget(gbConn);

    // ── Onglets ───────────────────────────────────────────────
    QTabWidget *tabs = new QTabWidget; tabs->setObjectName("tabs");
    mainLayout->addWidget(tabs, 1);

    // ────────────────────────────────────────────────────────
    //  Onglet 1 : Handling
    // ────────────────────────────────────────────────────────
    QWidget *tabHandling = new QWidget;
    QVBoxLayout *layH = new QVBoxLayout(tabHandling);

    // — Position —
    QGroupBox *gbPos = new QGroupBox("Position (slot / niveau)");
    QHBoxLayout *layPos = new QHBoxLayout(gbPos);

    QLabel *lblSlot = new QLabel("Slot (1-9) :");
    QSpinBox *spSlot = new QSpinBox; spSlot->setObjectName("spSlot");
    spSlot->setRange(1, 9); spSlot->setValue(1);

    QLabel *lblLevel = new QLabel("Niveau (1-n) :");
    QSpinBox *spLevel = new QSpinBox; spLevel->setObjectName("spLevel");
    spLevel->setRange(1, 50); spLevel->setValue(1);

    QPushButton *btnSetPos = new QPushButton("Appliquer position");
    btnSetPos->setObjectName("btnSetPos");

    layPos->addWidget(lblSlot); layPos->addWidget(spSlot);
    layPos->addSpacing(16);
    layPos->addWidget(lblLevel); layPos->addWidget(spLevel);
    layPos->addSpacing(16);
    layPos->addWidget(btnSetPos);
    layPos->addStretch();
    layH->addWidget(gbPos);

    // — Commandes système —
    QGroupBox *gbSys = new QGroupBox("Système");
    QHBoxLayout *laySys = new QHBoxLayout(gbSys);

    QPushButton *btnReset      = new QPushButton("Reset");        btnReset->setObjectName("btnReset");
    QPushButton *btnActivate   = new QPushButton("Activer");
    btnActivate->setObjectName("btnActivate");
    QPushButton *btnDeactivate = new QPushButton("Désactiver");   btnDeactivate->setObjectName("btnDeactivate");

    laySys->addWidget(btnReset);
    laySys->addWidget(btnActivate);
    laySys->addWidget(btnDeactivate);
    laySys->addStretch();
    layH->addWidget(gbSys);

    // — Porte —
    QGroupBox *gbGate = new QGroupBox("Porte");
    QHBoxLayout *layGate = new QHBoxLayout(gbGate);
    QPushButton *btnOpenGate  = new QPushButton("Ouvrir porte");  btnOpenGate->setObjectName("btnOpenGate");
    QPushButton *btnCloseGate = new QPushButton("Fermer porte");  btnCloseGate->setObjectName("btnCloseGate");
    QPushButton *btnTerm      = new QPushButton("Terminer accès"); btnTerm->setObjectName("btnTerminate");
    layGate->addWidget(btnOpenGate); layGate->addWidget(btnCloseGate); layGate->addWidget(btnTerm);
    layGate->addStretch();
    layH->addWidget(gbGate);

    // — Transport plaques —
    QGroupBox *gbPlate = new QGroupBox("Transport plaques");
    QGridLayout *layPlate = new QGridLayout(gbPlate);

    QPushButton *btnImport  = new QPushButton("Import (→ incubateur)");  btnImport->setObjectName("btnImport");
    QPushButton *btnExport  = new QPushButton("Export (← incubateur)");  btnExport->setObjectName("btnExport");
    QPushButton *btnToXfer  = new QPushButton("Poser sur station Xfer"); btnToXfer->setObjectName("btnToXfer");
    QPushButton *btnFromXfer= new QPushButton("Prendre de station Xfer");btnFromXfer->setObjectName("btnFromXfer");
    QPushButton *btnPick    = new QPushButton("Pick (stacker→pelle)");   btnPick->setObjectName("btnPick");
    QPushButton *btnPlace   = new QPushButton("Place (pelle→stacker)");  btnPlace->setObjectName("btnPlace");
    QPushButton *btnBCR     = new QPushButton("Position BCR");           btnBCR->setObjectName("btnBCR");

    layPlate->addWidget(btnImport,  0, 0); layPlate->addWidget(btnExport,  0, 1);
    layPlate->addWidget(btnToXfer,  1, 0); layPlate->addWidget(btnFromXfer,1, 1);
    layPlate->addWidget(btnPick,    2, 0); layPlate->addWidget(btnPlace,   2, 1);
    layPlate->addWidget(btnBCR,     3, 0);
    layH->addWidget(gbPlate);

    // — Agitateur + Accès court —
    QGroupBox *gbShaker = new QGroupBox("Agitateur / Accès court");
    QHBoxLayout *layShaker = new QHBoxLayout(gbShaker);

    QPushButton *btnShOn  = new QPushButton("Shaker ON");  btnShOn->setObjectName("btnShOn");
    QPushButton *btnShOff = new QPushButton("Shaker OFF"); btnShOff->setObjectName("btnShOff");

    QLabel *lblShortN = new QLabel("N° plaque :");
    QSpinBox *spShortN = new QSpinBox; spShortN->setObjectName("spShortN");
    spShortN->setRange(1, 9999); spShortN->setValue(1);
    QPushButton *btnShortImport = new QPushButton("Import court");  btnShortImport->setObjectName("btnShortImport");
    QPushButton *btnShortExport = new QPushButton("Export court");  btnShortExport->setObjectName("btnShortExport");

    layShaker->addWidget(btnShOn); layShaker->addWidget(btnShOff);
    layShaker->addSpacing(20);
    layShaker->addWidget(lblShortN); layShaker->addWidget(spShortN);
    layShaker->addWidget(btnShortImport); layShaker->addWidget(btnShortExport);
    layShaker->addStretch();
    layH->addWidget(gbShaker);
    layH->addStretch();

    tabs->addTab(tabHandling, "⚙ Handling");

    // ────────────────────────────────────────────────────────
    //  Onglet 2 : Environnement
    // ────────────────────────────────────────────────────────
    QWidget *tabEnv = new QWidget;
    QGridLayout *layEnv = new QGridLayout(tabEnv);

    auto makeEnvGroup = [&](const QString &title, const QString &unit,
                             double minV, double maxV, double decimals,
                             const QString &labelActObj, const QString &dspObj,
                             const QString &btnObj) -> QGroupBox*
    {
        QGroupBox *gb = new QGroupBox(title);
        QVBoxLayout *l = new QVBoxLayout(gb);

        QHBoxLayout *lActual = new QHBoxLayout;
        QLabel *lblAct = new QLabel("Valeur actuelle :");
        QLabel *lblActVal = new QLabel("--.-"); lblActVal->setObjectName(labelActObj);
        lblActVal->setStyleSheet("font-size:18px; font-weight:bold; color:#aad4f5;");
        QLabel *lblUnit = new QLabel(unit);
        lActual->addWidget(lblAct); lActual->addWidget(lblActVal); lActual->addWidget(lblUnit);
        lActual->addStretch();
        l->addLayout(lActual);

        QHBoxLayout *lSet = new QHBoxLayout;
        QLabel *lblSet = new QLabel("Consigne :");
        QDoubleSpinBox *dsp = new QDoubleSpinBox; dsp->setObjectName(dspObj);
        dsp->setRange(minV, maxV); dsp->setDecimals(decimals == 1 ? 1 : 2);
        dsp->setSuffix(" " + unit); dsp->setSingleStep(decimals == 1 ? 0.5 : 0.05);
        QPushButton *btn = new QPushButton("Appliquer"); btn->setObjectName(btnObj);
        lSet->addWidget(lblSet); lSet->addWidget(dsp); lSet->addWidget(btn);
        lSet->addStretch();
        l->addLayout(lSet);
        return gb;
    };

    QGroupBox *gbTemp = makeEnvGroup("Température", "°C", 4.0, 50.0, 1,
                                      "lblTempActual", "dspTemp", "btnSetTemp");
    QGroupBox *gbHum  = makeEnvGroup("Humidité relative", "% RH", 50.0, 95.0, 1,
                                      "lblHumActual", "dspHum", "btnSetHum");
    QGroupBox *gbCO2  = makeEnvGroup("CO₂", "% vol", 0.0, 20.0, 2,
                                      "lblCO2Actual", "dspCO2", "btnSetCO2");
    QGroupBox *gbN2   = makeEnvGroup("N₂", "% vol", 0.0, 95.0, 1,
                                      "lblN2Actual", "dspN2", "btnSetN2");

    layEnv->addWidget(gbTemp, 0, 0); layEnv->addWidget(gbHum, 0, 1);
    layEnv->addWidget(gbCO2,  1, 0); layEnv->addWidget(gbN2,  1, 1);

    QPushButton *btnReadEnv = new QPushButton("Lire toutes les valeurs");
    btnReadEnv->setObjectName("btnReadEnv");
    layEnv->addWidget(btnReadEnv, 2, 0, 1, 2, Qt::AlignLeft);
    layEnv->setRowStretch(3, 1);

    tabs->addTab(tabEnv, "🌡 Environnement");

    // ────────────────────────────────────────────────────────
    //  Onglet 3 : Capteurs / Statut
    // ────────────────────────────────────────────────────────
    QWidget *tabStatus = new QWidget;
    QVBoxLayout *layStatus = new QVBoxLayout(tabStatus);

    QGroupBox *gbFlags = new QGroupBox("Drapeaux et capteurs");
    QGridLayout *layFlags = new QGridLayout(gbFlags);

    auto makeFlag = [](const QString &lbl, const QString &obj) -> QPair<QLabel*,QLabel*> {
        QLabel *l  = new QLabel(lbl + " :");
        QLabel *v  = new QLabel("?");
        v->setObjectName(obj);
        v->setAlignment(Qt::AlignCenter);
        v->setMinimumWidth(40);
        v->setStyleSheet("background:#1e1e1e; border:1px solid #555; border-radius:3px; padding:2px 6px;");
        return {l, v};
    };

    struct FlagRow { QString label; QString obj; };
    QList<FlagRow> flags = {
        {"Ready (1915)",     "flgReady"},
        {"Error (1814)",     "flgError"},
        {"Handling actif (1801)", "flgHandling"},
        {"Capteur pelle (1812)",  "flgShovel"},
        {"Capteur xfer (1813)",   "flgXfer"},
        {"Plate-Ready (1914)",    "flgPlateReady"},
        {"Pos. swap (1912)",      "flgSwap"},
    };

    for (int i = 0; i < flags.size(); ++i) {
        auto p = makeFlag(flags[i].label, flags[i].obj);
        layFlags->addWidget(p.first,  i, 0);
        layFlags->addWidget(p.second, i, 1);
    }

    QLabel *lblErrCode = new QLabel("Code erreur (DM200) :");
    QLabel *valErrCode = new QLabel("--"); valErrCode->setObjectName("valErrCode");
    valErrCode->setStyleSheet("background:#1e1e1e; border:1px solid #555; border-radius:3px; padding:2px 6px;");
    layFlags->addWidget(lblErrCode, flags.size(), 0);
    layFlags->addWidget(valErrCode, flags.size(), 1);
    layFlags->setColumnStretch(2, 1);

    QPushButton *btnReadAll = new QPushButton("Lire tous les capteurs");
    btnReadAll->setObjectName("btnReadAll");

    layStatus->addWidget(gbFlags);
    layStatus->addWidget(btnReadAll, 0, Qt::AlignLeft);
    layStatus->addStretch();

    tabs->addTab(tabStatus, "📊 Statut");

    // ────────────────────────────────────────────────────────
    //  Onglet 4 : Journal
    // ────────────────────────────────────────────────────────
    QWidget *tabLog = new QWidget;
    QVBoxLayout *layLog = new QVBoxLayout(tabLog);
    QPushButton *btnClearLog = new QPushButton("Effacer le journal");
    btnClearLog->setObjectName("btnClearLog");
    layLog->addWidget(btnClearLog, 0, Qt::AlignLeft);
    // Le log principal est dans le splitter bas ; ici on affiche un rappel
    QLabel *lblLogInfo = new QLabel("Le journal détaillé RS-232 apparaît dans le panneau bas.");
    lblLogInfo->setStyleSheet("color:#888; font-style:italic;");
    layLog->addWidget(lblLogInfo);
    layLog->addStretch();
    tabs->addTab(tabLog, "📋 Journal");

    // ── Status bar ────────────────────────────────────────────
    m_lblStatus = new QLabel("Déconnecté");
    m_lblTemp   = new QLabel("T: --.-°C");
    m_lblHum    = new QLabel("RH: --.-% ");
    m_lblCO2    = new QLabel("CO₂: --.-% ");
    statusBar()->addWidget(m_lblStatus, 1);
    statusBar()->addPermanentWidget(m_lblTemp);
    statusBar()->addPermanentWidget(m_lblHum);
    statusBar()->addPermanentWidget(m_lblCO2);

    // ── Connexions slots ──────────────────────────────────────
    // Connexion
    connect(btnRefresh,    &QPushButton::clicked, this, &MainWindow::onRefreshPorts);
    connect(btnConnect,    &QPushButton::clicked, this, &MainWindow::onConnectClicked);
    connect(btnDisconnect, &QPushButton::clicked, this, &MainWindow::onDisconnectClicked);
    connect(chkPoll,       &QCheckBox::toggled,   this, &MainWindow::onPollToggled);

    // Position
    connect(btnSetPos, &QPushButton::clicked, this, [this](){
        QSpinBox *s = findChild<QSpinBox*>("spSlot");
        QSpinBox *l = findChild<QSpinBox*>("spLevel");
        if (!s || !l) return;
        bool ok1 = m_liconic->setStackerSlot(s->value());
        bool ok2 = m_liconic->setLevel(l->value());
        m_lblStatus->setText(ok1&&ok2 ? QString("Position définie : slot %1 / niv %2").arg(s->value()).arg(l->value())
                                       : "Erreur de position");
    });

    // Système
    connect(btnReset,      &QPushButton::clicked, this, &MainWindow::onResetClicked);
    connect(btnActivate,   &QPushButton::clicked, this, &MainWindow::onActivateClicked);
    connect(btnDeactivate, &QPushButton::clicked, this, &MainWindow::onDeactivateClicked);

    // Porte
    connect(btnOpenGate,  &QPushButton::clicked, this, &MainWindow::onOpenGateClicked);
    connect(btnCloseGate, &QPushButton::clicked, this, &MainWindow::onCloseGateClicked);
    connect(btnTerm,      &QPushButton::clicked, this, &MainWindow::onTerminateAccessClicked);

    // Plaques
    connect(btnImport,   &QPushButton::clicked, this, &MainWindow::onImportClicked);
    connect(btnExport,   &QPushButton::clicked, this, &MainWindow::onExportClicked);
    connect(btnPick,     &QPushButton::clicked, this, &MainWindow::onPickClicked);
    connect(btnPlace,    &QPushButton::clicked, this, &MainWindow::onPlaceClicked);
    connect(btnToXfer,   &QPushButton::clicked, this, [this](){ m_liconic->setPlateToXfer(); });
    connect(btnFromXfer, &QPushButton::clicked, this, [this](){ m_liconic->getPlateFromXfer(); });
    connect(btnBCR,      &QPushButton::clicked, this, [this](){ m_liconic->positionForBCR(); });

    // Shaker
    connect(btnShOn,  &QPushButton::clicked, this, &MainWindow::onShakerOnClicked);
    connect(btnShOff, &QPushButton::clicked, this, &MainWindow::onShakerOffClicked);

    // Accès court
    connect(btnShortImport, &QPushButton::clicked, this, [this](){
        QSpinBox *s = findChild<QSpinBox*>("spShortN");
        if (s) m_liconic->importPlateShort(s->value());
    });
    connect(btnShortExport, &QPushButton::clicked, this, [this](){
        QSpinBox *s = findChild<QSpinBox*>("spShortN");
        if (s) m_liconic->exportPlateShort(s->value());
    });

    // Environnement – les boutons ont été créés dans makeEnvGroup (variables locales
    // au lambda), on les retrouve par objectName via findChild.
    {
        QPushButton *b;
        b = W(QPushButton,"btnSetTemp");  if (b) connect(b, &QPushButton::clicked, this, &MainWindow::onSetTempClicked);
        b = W(QPushButton,"btnSetHum");   if (b) connect(b, &QPushButton::clicked, this, &MainWindow::onSetHumClicked);
        b = W(QPushButton,"btnSetCO2");   if (b) connect(b, &QPushButton::clicked, this, &MainWindow::onSetCO2Clicked);
        b = W(QPushButton,"btnSetN2");    if (b) connect(b, &QPushButton::clicked, this, &MainWindow::onSetN2Clicked);
        b = W(QPushButton,"btnReadEnv");  if (b) connect(b, &QPushButton::clicked, this, [this](){ onPollTimerTimeout(); });
    }

    // Statut
    connect(btnReadAll, &QPushButton::clicked, this, [this](){
        auto updateFlag = [this](const QString &obj, int val){
            QLabel *l = findChild<QLabel*>(obj);
            if (!l) return;
            l->setText(QString::number(val));
            l->setStyleSheet(val == 1
                ? "background:#1a5f1a; border:1px solid #555; border-radius:3px; padding:2px 6px; color:#aaffaa;"
                : "background:#5f1a1a; border:1px solid #555; border-radius:3px; padding:2px 6px; color:#ffaaaa;");
        };
        int v;
        if (m_liconic->readFlag(1915, v)) updateFlag("flgReady", v);
        if (m_liconic->readFlag(1814, v)) updateFlag("flgError", v);
        if (m_liconic->readHandlingStatus(v)) updateFlag("flgHandling", v);
        if (m_liconic->readShovelSensor(v))   updateFlag("flgShovel", v);
        if (m_liconic->readXferSensor(v))     updateFlag("flgXfer", v);
        if (m_liconic->readPlateReadyFlag(v)) updateFlag("flgPlateReady", v);
        if (m_liconic->readSwapPosition(v))   updateFlag("flgSwap", v);
        if (m_liconic->readErrorCode(v)) {
            QLabel *l = findChild<QLabel*>("valErrCode");
            if (l) l->setText(QString("%1").arg(v, 5, 10, QChar('0')));
        }
    });

    // Journal
    connect(btnClearLog, &QPushButton::clicked, this, &MainWindow::onClearLog);
}

// ─── Trouve les widgets créés dans setupUi() ─────────────────

void MainWindow::setupConnections()
{
    connect(m_liconic, &LiconicComm::logMessage,
            this, &MainWindow::onAppendLog);
    connect(m_pollTimer, &QTimer::timeout,
            this, &MainWindow::onPollTimerTimeout);
}

// ─────────────────────────────────────────────────────────────
void MainWindow::refreshSerialPorts()
{
    QComboBox *cb = W(QComboBox, "cbPort");
    if (!cb) return;
    cb->clear();
    for (const QSerialPortInfo &info : QSerialPortInfo::availablePorts())
        cb->addItem(info.portName() + "  " + info.description(), info.portName());
    if (cb->count() == 0)
        cb->addItem("(aucun port détecté)");
}

void MainWindow::setConnectedState(bool connected)
{
    QStringList btns = {"btnReset","btnActivate","btnDeactivate",
                        "btnOpenGate","btnCloseGate","btnTerminate",
                        "btnImport","btnExport","btnPick","btnPlace",
                        "btnToXfer","btnFromXfer","btnBCR","btnBCR",
                        "btnShOn","btnShOff","btnShortImport","btnShortExport",
                        "btnSetPos","btnSetTemp","btnSetHum","btnSetCO2","btnSetN2",
                        "btnReadEnv","btnReadAll"};
    for (const QString &n : btns) {
        if (QPushButton *b = W(QPushButton, n)) b->setEnabled(connected);
    }
    if (QPushButton *b = W(QPushButton, "btnDisconnect")) b->setEnabled(connected);
    if (QPushButton *b = W(QPushButton, "btnConnect"))    b->setEnabled(!connected);
    if (QComboBox  *c = W(QComboBox, "cbPort"))           c->setEnabled(!connected);

    if (!connected) {
        m_lblStatus->setText("Déconnecté");
        setStatusIndicator(false);
        if (m_pollTimer->isActive()) m_pollTimer->stop();
        if (QCheckBox *chk = W(QCheckBox,"chkPoll")) chk->setChecked(false);
    }
}

void MainWindow::setStatusIndicator(bool ready)
{
    QString txt  = ready ? "●  PRÊT" : "●  OCCUPÉ / HORS LIGNE";
    QString style= ready ? "color:#44ff44; font-weight:bold;" : "color:#ff4444; font-weight:bold;";
    m_lblReady->setText(txt);
    m_lblReady->setStyleSheet(style);
}

// ═══════════════════════════════════════════════════════════════
//  Slots
// ═══════════════════════════════════════════════════════════════
void MainWindow::onRefreshPorts()   { refreshSerialPorts(); }
void MainWindow::onClearLog()
{
    if (LogWidget *lw = W(LogWidget, "logWidget")) lw->clear();
}
void MainWindow::onAppendLog(const QString &msg, bool isError)
{
    if (LogWidget *lw = W(LogWidget, "logWidget")) lw->appendLog(msg, isError);
}

void MainWindow::onConnectClicked()
{
    QComboBox *cb = W(QComboBox, "cbPort");
    if (!cb) return;
    QString port = cb->currentData().toString();
    if (port.isEmpty()) port = cb->currentText().trimmed().split(' ').first();

    if (!m_liconic->open(port)) {
        QMessageBox::critical(this, "Erreur", m_liconic->lastError());
        return;
    }
    if (!m_liconic->openComm()) {
        QMessageBox::critical(this, "Erreur protocole",
            "Impossible d'ouvrir la communication (CR→CC).\n"
            "Vérifiez le câblage et que le LiCONiC est sous tension.");
        m_liconic->close();
        return;
    }
    setConnectedState(true);
    m_lblStatus->setText(QString("Connecté sur %1").arg(port));
    onPollTimerTimeout();  // lecture immédiate
}

void MainWindow::onDisconnectClicked()
{
    m_liconic->close();
    setConnectedState(false);
}

void MainWindow::onPollToggled(bool checked)
{
    if (checked && m_liconic->isOpen())
        m_pollTimer->start(2000);
    else
        m_pollTimer->stop();
}

void MainWindow::onPollTimerTimeout()
{
    if (!m_liconic->isOpen()) return;

    bool ready = m_liconic->isReady();
    setStatusIndicator(ready);

    // Lecture environnement
    double temp, hum, co2;
    if (m_liconic->readActualTemp(temp)) {
        if (QLabel *l = W(QLabel,"lblTempActual")) l->setText(QString::number(temp,'f',1));
        m_lblTemp->setText(QString("T: ") + QString::number(temp,'f',1) + QString(" deg C"));
    }
    if (m_liconic->readActualHumidity(hum)) {
        if (QLabel *l = W(QLabel,"lblHumActual")) l->setText(QString::number(hum,'f',1));
        m_lblHum->setText(QString("RH: ") + QString::number(hum,'f',1) + QString("%"));
    }
    if (m_liconic->readActualCO2(co2)) {
        if (QLabel *l = W(QLabel,"lblCO2Actual")) l->setText(QString::number(co2,'f',2));
        m_lblCO2->setText(QString("CO2: ") + QString::number(co2,'f',2) + QString("%"));
    }
    double n2;
    if (m_liconic->readActualN2(n2))
        if (QLabel *l = W(QLabel,"lblN2Actual")) l->setText(QString::number(n2,'f',1));
}

// ─── Handling ────────────────────────────────────────────────
void MainWindow::onResetClicked()
{
    if (m_liconic->reset())
        m_lblStatus->setText("Reset OK – relancer Activer");
    else
        m_lblStatus->setText("Reset : erreur");
}

void MainWindow::onActivateClicked()
{
    if (m_liconic->activateHandling()) {
        m_lblStatus->setText("Handling activé");
        m_liconic->waitReady(20000);
    }
}

void MainWindow::onDeactivateClicked()
{
    m_liconic->deactivateHandling();
    m_lblStatus->setText("Handling désactivé");
}

void MainWindow::onOpenGateClicked()   { m_liconic->openGate();        m_lblStatus->setText("Porte ouverte"); }
void MainWindow::onCloseGateClicked()  { m_liconic->closeGate();       m_lblStatus->setText("Porte fermée");  }
void MainWindow::onTerminateAccessClicked() { m_liconic->terminateAccess(); m_lblStatus->setText("Accès terminé"); }

void MainWindow::onImportClicked()
{
    m_lblStatus->setText("Import en cours…");
    bool ok = m_liconic->importPlate();
    if (ok) { m_liconic->waitReady(); m_lblStatus->setText("Import terminé"); }
    else      m_lblStatus->setText("Import : erreur");
}

void MainWindow::onExportClicked()
{
    m_lblStatus->setText("Export en cours…");
    bool ok = m_liconic->exportPlate();
    if (ok) { m_liconic->waitReady(); m_lblStatus->setText("Export terminé"); }
    else      m_lblStatus->setText("Export : erreur");
}

void MainWindow::onPickClicked()
{
    bool ok = m_liconic->pickFromStacker();
    if (ok) { m_liconic->waitReady(); m_lblStatus->setText("Pick terminé"); }
    else      m_lblStatus->setText("Pick : erreur");
}

void MainWindow::onPlaceClicked()
{
    bool ok = m_liconic->placeToStacker();
    if (ok) { m_liconic->waitReady(); m_lblStatus->setText("Place terminé"); }
    else      m_lblStatus->setText("Place : erreur");
}

void MainWindow::onShakerOnClicked()  { m_liconic->activateShaker(); m_lblStatus->setText("Shaker ON");  }
void MainWindow::onShakerOffClicked() { m_liconic->stopShaker();     m_lblStatus->setText("Shaker OFF"); }

// ─── Environnement ───────────────────────────────────────────
void MainWindow::onSetTempClicked()
{
    if (QDoubleSpinBox *d = W(QDoubleSpinBox,"dspTemp"))
        m_liconic->setOperationTemp(d->value());
}
void MainWindow::onSetHumClicked()
{
    if (QDoubleSpinBox *d = W(QDoubleSpinBox,"dspHum"))
        m_liconic->setOperationHumidity(d->value());
}
void MainWindow::onSetCO2Clicked()
{
    if (QDoubleSpinBox *d = W(QDoubleSpinBox,"dspCO2"))
        m_liconic->setOperationCO2(d->value());
}
void MainWindow::onSetN2Clicked()
{
    if (QDoubleSpinBox *d = W(QDoubleSpinBox,"dspN2"))
        m_liconic->setOperationN2(d->value());
}
