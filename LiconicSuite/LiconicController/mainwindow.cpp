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
#include <QApplication>
#include <QSettings>
#include <QSignalBlocker>
#include <QClipboard>
#include <QDateTime>
#include <QFileDialog>
#include <QStandardPaths>
#include <QFile>
#include <QTextStream>
#include <QDir>
#include <functional>

// Raccourci findChild – doit être défini avant tout usage
#define W(T, name) findChild<T*>(name)

// Délais d'attente du Ready-Bit (ms). L'attente s'arrête dès que le drapeau
// d'erreur (RD 1814) passe à 1, voir LiconicComm::waitReady().
static const int MOVE_TIMEOUT_MS     = 60000;   // mouvement de plaque
static const int ACTIVATE_TIMEOUT_MS = 60000;   // initialisation (ST 1801)

// Géométrie par défaut tant que rien n'est enregistré (DM25 vaut 22 par défaut)
static const int DEFAULT_LEVELS_PER_STACKER = 22;
static const int DEFAULT_STACKER_COUNT      = 2;

// Boutons dont l'effet dépend de l'adresse cassette / niveau : bloqués si le
// nombre de nests par hotel configuré (L) ne correspond pas à DM25.
static const char *ADDRESS_BUTTONS[] = {
    "btnSetPos", "btnImport", "btnExport", "btnPick", "btnPlace",
    "btnToXfer", "btnFromXfer", "btnBCR", "btnShortImport", "btnShortExport"
};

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

    // Le journal est alimenté par MainWindow::onAppendLog (setupConnections).
    // Ne pas connecter aussi logMessage -> appendLog ici : chaque ligne
    // apparaissait en double.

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
    // N (numéro linéaire, convention Amethyst) <-> cassette / niveau :
    //   cassette = (N - 1) div L + 1  -> DM0
    //   niveau   = (N - 1) mod L + 1  -> DM5   (niveau 1 = bas)
    //   L = NbNestPerHotel
    QGroupBox *gbPos = new QGroupBox("Position (N ↔ hotel / nest)");
    QGridLayout *layPos = new QGridLayout(gbPos);

    QLabel *lblIndex = new QLabel("Position N :");
    QSpinBox *spIndex = new QSpinBox; spIndex->setObjectName("spIndex");
    spIndex->setMinimumWidth(70);
    spIndex->setToolTip("Numéro linéaire de la position (1 = bas de l'hotel 1).\n"
                        "hotel = (N − 1) div L + 1 ; nest = (N − 1) mod L + 1");
    m_spIndex = spIndex;

    QLabel *lblSlot = new QLabel("Hotel (DM0) :");
    QSpinBox *spSlot = new QSpinBox; spSlot->setObjectName("spSlot");
    m_spSlot = spSlot;

    QLabel *lblLevel = new QLabel("Nest (DM5) :");
    QSpinBox *spLevel = new QSpinBox; spLevel->setObjectName("spLevel");
    spLevel->setToolTip("Nest dans l'hotel, 1 = bas");
    m_spLevel = spLevel;

    QPushButton *btnSetPos = new QPushButton("Appliquer position");
    btnSetPos->setObjectName("btnSetPos");
    btnSetPos->setToolTip("Écrit DM0 et DM5 (positionne le carrousel) sans déplacer de plaque.\n"
                          "Les boutons de transport écrivent eux-mêmes DM0 / DM5 avant d'agir.");

    QLabel *lblLevelsCfg = new QLabel("Nests / hotel (L = NbNestPerHotel) :");
    QSpinBox *spLevelsCfg = new QSpinBox; spLevelsCfg->setObjectName("spLevelsCfg");
    spLevelsCfg->setRange(1, 200);
    m_spLevelsCfg = spLevelsCfg;

    QLabel *lblStackersCfg = new QLabel("Nb hotels :");
    QSpinBox *spStackersCfg = new QSpinBox; spStackersCfg->setObjectName("spStackersCfg");
    spStackersCfg->setRange(1, 99);
    m_spStackersCfg = spStackersCfg;

    m_lblAddrInfo = new QLabel("StoreX : non connecté");
    m_lblAddrInfo->setObjectName("lblAddrInfo");
    m_lblAddrInfo->setWordWrap(true);

    layPos->addWidget(lblIndex,       0, 0); layPos->addWidget(spIndex,       0, 1);
    layPos->addWidget(lblSlot,        0, 2); layPos->addWidget(spSlot,        0, 3);
    layPos->addWidget(lblLevel,       0, 4); layPos->addWidget(spLevel,       0, 5);
    layPos->addWidget(btnSetPos,      0, 6);
    layPos->addWidget(lblLevelsCfg,   1, 0, 1, 3, Qt::AlignRight);
    layPos->addWidget(spLevelsCfg,    1, 3);
    layPos->addWidget(lblStackersCfg, 1, 4); layPos->addWidget(spStackersCfg, 1, 5);
    layPos->addWidget(m_lblAddrInfo,  2, 0, 1, 8);
    layPos->setColumnStretch(7, 1);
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
    btnCloseGate->setToolTip("ST 1902 : ferme la porte. En « Handshake Mode », c'est aussi le\n"
                             "« continue access » à envoyer après un Import / Export (manuel §1.5).");
    layGate->addWidget(btnOpenGate); layGate->addWidget(btnCloseGate); layGate->addWidget(btnTerm);
    layGate->addStretch();
    layH->addWidget(gbGate);

    // — Transport plaques : cycles complets —
    // ST 1904 / ST 1905 font tout le trajet entre la cassette et la station de
    // transfert (manuel §1.3.2). Aucune autre commande n'est à envoyer ensuite.
    QGroupBox *gbPlate = new QGroupBox("Transport plaques – cycles complets (hotel ↔ station de transfert)");
    QGridLayout *layPlate = new QGridLayout(gbPlate);

    QPushButton *btnImport  = new QPushButton("Import : station → hotel (ST 1904)");  btnImport->setObjectName("btnImport");
    QPushButton *btnExport  = new QPushButton("Export : hotel → station (ST 1905)");  btnExport->setObjectName("btnExport");
    btnImport->setToolTip("Prend la plaque sur la station de transfert et la range à la position affichée.");
    btnExport->setToolTip("Sort la plaque de la position affichée et la pose sur la station de transfert.\n"
                          "Refusé si une plaque est déjà sur la station (RD 1813 = 1).");

    layPlate->addWidget(btnImport, 0, 0); layPlate->addWidget(btnExport, 0, 1);
    layH->addWidget(gbPlate);

    // — Transport plaques : mouvements élémentaires —
    // À utiliser seulement en manuel / dépannage : chacun ne fait qu'une moitié
    // de cycle et suppose l'état de la pelle indiqué.
    QGroupBox *gbManual = new QGroupBox("Mouvements élémentaires de la pelle (manuel / dépannage)");
    QGridLayout *layManual = new QGridLayout(gbManual);

    QPushButton *btnPick    = new QPushButton("Pick : hotel → pelle (ST 1908)");    btnPick->setObjectName("btnPick");
    QPushButton *btnPlace   = new QPushButton("Place : pelle → hotel (ST 1909)");   btnPlace->setObjectName("btnPlace");
    QPushButton *btnToXfer  = new QPushButton("Set : pelle → station (ST 1906)");      btnToXfer->setObjectName("btnToXfer");
    QPushButton *btnFromXfer= new QPushButton("Get : station → pelle (ST 1907)");      btnFromXfer->setObjectName("btnFromXfer");
    QPushButton *btnBCR     = new QPushButton("Position BCR (ST 1910)");               btnBCR->setObjectName("btnBCR");
    btnToXfer->setToolTip("Suppose une plaque sur la pelle (après un Pick).\n"
                          "Inutile après un Export : la plaque est déjà sur la station.");
    btnPlace->setToolTip("Suppose une plaque sur la pelle (après un Get ou un Pick).");

    layManual->addWidget(btnPick,   0, 0); layManual->addWidget(btnToXfer, 0, 1);
    layManual->addWidget(btnFromXfer,1, 0); layManual->addWidget(btnPlace, 1, 1);
    layManual->addWidget(btnBCR,    2, 0);
    layH->addWidget(gbManual);

    // — Agitateur + Accès court —
    QGroupBox *gbShaker = new QGroupBox("Agitateur / Accès court");
    QHBoxLayout *layShaker = new QHBoxLayout(gbShaker);

    QPushButton *btnShOn  = new QPushButton("Shaker ON");  btnShOn->setObjectName("btnShOn");
    QPushButton *btnShOff = new QPushButton("Shaker OFF"); btnShOff->setObjectName("btnShOff");

    QLabel *lblShortN = new QLabel("N° plaque (numérotation automate) :");
    QSpinBox *spShortN = new QSpinBox; spShortN->setObjectName("spShortN");
    spShortN->setRange(1, 9999); spShortN->setValue(1);
    spShortN->setToolTip("Commandes courtes WR DM10 / WR DM15 (manuel §1.3.4) : la conversion est faite\n"
                         "par l'automate avec DM25 × DM29 et son mode de numérotation (flag 1604).");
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
        {"Plate-Ready (1914, tableau §1.3.1)", "flgPlateReady"},
        {"Plate-Ready (1815, texte §1.3.1)",   "flgPlateReady1815"},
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

    QPushButton *btnReadConfig = new QPushButton("Lire la configuration (DM / flags)");
    btnReadConfig->setObjectName("btnReadConfig");
    btnReadConfig->setToolTip("Lecture seule (RD) des Data Memories DM0 à DM50, DM80 à DM82,\n"
                              "DM200, tables de cassettes DM230 à DM260, environnement et flags\n"
                              "de configuration. Rien n'est écrit sur le StoreX.\n"
                              "Le relevé est écrit dans le journal, copié dans le presse-papiers\n"
                              "et enregistré dans un fichier texte (Documents par défaut).");

    QHBoxLayout *layStatusBtns = new QHBoxLayout;
    layStatusBtns->addWidget(btnReadAll);
    layStatusBtns->addWidget(btnReadConfig);
    layStatusBtns->addStretch();

    layStatus->addWidget(gbFlags);
    layStatus->addLayout(layStatusBtns);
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

    // Position : géométrie enregistrée, puis synchronisation N <-> cassette / niveau
    loadAddressingSettings();
    applyAddressingConfig();
    connect(spIndex,       QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onIndexChanged);
    connect(spSlot,        QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onSlotLevelChanged);
    connect(spLevel,       QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onSlotLevelChanged);
    connect(spLevelsCfg,   QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onAddressingConfigChanged);
    connect(spStackersCfg, QOverload<int>::of(&QSpinBox::valueChanged), this, &MainWindow::onAddressingConfigChanged);

    // « Appliquer position » : DM0 + DM5 seulement (positionne le carrousel)
    connect(btnSetPos, &QPushButton::clicked, this, [this](){
        runPlateMove("Positionnement", [](){ return true; });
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
    connect(btnToXfer,   &QPushButton::clicked, this, [this](){
        // Poser sur une station occupée = collision : même garde que l'Export
        if (!xferStationFree("Set (ST 1906)")) return;
        runPlateMove("Set pelle → station (ST 1906)", [this](){ return m_liconic->setPlateToXfer(); });
    });
    connect(btnFromXfer, &QPushButton::clicked, this, [this](){
        if (!confirmXferHasPlate("Get (ST 1907)")) return;
        runPlateMove("Get station → pelle (ST 1907)", [this](){ return m_liconic->getPlateFromXfer(); });
    });
    connect(btnBCR,      &QPushButton::clicked, this, [this](){
        runPlateMove("Position BCR (ST 1910)", [this](){ return m_liconic->positionForBCR(); });
    });

    // Shaker
    connect(btnShOn,  &QPushButton::clicked, this, &MainWindow::onShakerOnClicked);
    connect(btnShOff, &QPushButton::clicked, this, &MainWindow::onShakerOffClicked);

    // Accès court
    connect(btnShortImport, &QPushButton::clicked, this, [this](){
        QSpinBox *s = findChild<QSpinBox*>("spShortN");
        if (!s) return;
        const int n = s->value();
        if (!confirmXferHasPlate("Import court")) return;
        runWithReady([this, n](){ return m_liconic->importPlateShort(n); },
                     QString("Import court plaque %1 (WR DM10)").arg(n));
    });
    connect(btnShortExport, &QPushButton::clicked, this, [this](){
        QSpinBox *s = findChild<QSpinBox*>("spShortN");
        if (!s) return;
        const int n = s->value();
        if (!xferStationFree("Export court")) return;
        runWithReady([this, n](){ return m_liconic->exportPlateShort(n); },
                     QString("Export court plaque %1 (WR DM15)").arg(n));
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
        // Le manuel cite 1914 dans le tableau et 1815 dans le texte : on affiche les deux
        if (m_liconic->readFlag(1815, v))     updateFlag("flgPlateReady1815", v);
        if (m_liconic->readSwapPosition(v))   updateFlag("flgSwap", v);
        if (m_liconic->readErrorCode(v)) {
            QLabel *l = findChild<QLabel*>("valErrCode");
            if (l) l->setText(QString("%1").arg(v, 5, 10, QChar('0')));
        }
    });

    // Relevé de configuration : lecture seule, pour identifier le contenu des
    // DM sur une machine dont le plan mémoire diffère du manuel (ex. DM29 = 800
    // sur un STX220). Libellés et valeurs par défaut : manuel V7.12 (2020) §1.3,
    // qui complète la V073.
    connect(btnReadConfig, &QPushButton::clicked, this, [this](){
        static const QMap<int, QString> dmLabels = {
            {0,   "hotel demandé (consigne carrousel ; négatif = adressage par CCT)"},
            {1,   "position actuelle du carrousel"},
            {2,   "accès accepté (AccV, §2.1.2)"},
            {5,   "nest demandé"},
            {10,  "commande courte Import / Export"},
            {15,  "commande courte Export"},
            {20,  "z-offset du handler (défaut 600)"},
            {21,  "dz pick/place dans l'hotel (défaut 500)"},
            {22,  "z de la station de transfert, entrée (défaut ~42000)"},
            {23,  "pas en z entre nests (défaut 1925)"},
            {24,  "z de la station de transfert, sortie (= DM22)"},
            {25,  "nombre max. de nests par hotel (défaut 22)"},
            {26,  "dz pick/place à la station de transfert (défaut 800)"},
            {27,  "offset z de lecture code-barres (défaut ~200)"},
            {28,  "dz pick/place à la station de sortie (défaut 800)"},
            {29,  "nombre de cassettes (« Number of Cassettes », V7.12 §1.3.3)"},
            {35,  "z-offset du carrousel droit (STX1000)"},
            {38,  "vitesse de rotation du carrousel (défaut 50)"},
            {39,  "vitesse de l'agitateur (défaut 25)"},
            {41,  "STP1000 : hauteur de transfert au TPM"},
            {42,  "STP1000 : hauteur niveau haut (Mother Plate)"},
            {43,  "STP1000 : hauteur niveau bas (Daughter Plate)"},
            {46,  "nombre de positions du carrousel (V7.12)"},
            {47,  "offset z du carrousel haut, option bi-level (défaut 12400)"},
            {48,  "nests du carrousel bas, option bi-level (défaut 22)"},
            {80,  "handler : position hotel gauche (défaut ~70)"},
            {81,  "handler : position hotel droit (défaut ~940)"},
            {82,  "handler : position station de transfert (défaut ~3500)"},
            {200, "code d'erreur de handling (§1.4)"},
            {890, "consigne température (1/10 °C)"},
            {893, "consigne humidité (1/10 % RH)"},
            {894, "consigne CO2 (1/100 %)"},
            {895, "consigne N2 / O2 (1/100 %)"},
            {896, "consigne N2 / O2, option O2 + N2 (1/100 %)"},
            {982, "température actuelle (1/10 °C)"},
            {983, "humidité actuelle (1/10 % RH)"},
            {984, "CO2 actuel (1/100 %)"},
            {985, "N2 / O2 actuel (1/100 %)"},
            {986, "N2 / O2 actuel, option O2 + N2 (1/100 %)"},
        };
        static const QList<QPair<int, QString>> flagLabels = {
            {1200, "communication bidirectionnelle (défaut 0 ; 1 = messages spontanés)"},
            {1201, "envoi de l'avancement du handling <SPX> (défaut 0)"},
            {1213, "envoi des données climatiques <CxD> (défaut 0)"},
            {1214, "envoi des changements de capteurs plaque <SNX> (défaut 0)"},
            {1215, "envoi des changements d'état système <SYX> (défaut 0)"},
            {1600, "Auto-End-Access (défaut 1)"},
            {1601, "Gate Mode 1 : attente derrière la porte (défaut 0)"},
            {1602, "Gate Mode 2 : fermeture après délai (défaut 0)"},
            {1603, "Gate Mode 3 : jamais de fermeture auto (défaut 0)"},
            {1604, "numérotation verticale des commandes courtes (défaut 1)"},
            {1607, "stations d'entrée / sortie permutées"},
            {1610, "Handshake Mode (défaut 0)"},
            {1611, "Plate Trace : arrêt sur erreur de plaque"},
            {1612, "Wait Plate : attente à la station de transfert"},
            {1613, "Plate Verify : arrêt à la station pour lecture code-barres"},
            {1701, "porte utilisateur verrouillée (option)"},
            {1702, "alarme LED / buzzer"},
            {1801, "handling activé"},
            {1807, "2e capteur de la station de transfert"},
            {1808, "capteur de présence plaque dans la cassette"},
            {1811, "contact de la porte utilisateur"},
            {1812, "plaque sur la pelle"},
            {1813, "plaque sur la station de transfert"},
            {1814, "drapeau d'erreur"},
            {1815, "Plate-Ready (V7.12)"},
            {1912, "station swap tournée"},
            {1913, "agitateur"},
            {1914, "Plate-Ready (tableau V073)"},
            {1915, "Ready"},
        };

        QList<int> dms;
        for (int dm = 0; dm <= 50; ++dm) dms << dm;
        dms << 80 << 81 << 82 << 200;
        for (int dm = 230; dm <= 260; ++dm) dms << dm;   // CTT + 10 premières entrées CCT
        dms << 890 << 893 << 894 << 895 << 896
            << 982 << 983 << 984 << 985 << 986;

        // Tables de configuration des cassettes (V7.12 §1.3.5, firmware 7.1 et +)
        //   DM230..DM250 : types de cassette (pas) ; DM251.. : une entrée par
        //   position du carrousel, octet haut = type, octet bas = nombre de nests.
        auto dmLabel = [](int dm, int value, bool ok) -> QString {
            if (dmLabels.contains(dm))
                return dmLabels.value(dm);
            if (dm >= 230 && dm <= 250)
                return QString("CTT : pas du type de cassette %1").arg(dm - 230);
            if (dm >= 251 && dm <= 499) {
                QString t = QString("CCT : position carrousel %1").arg(dm - 250);
                if (ok && value > 0)
                    t += QString(" → type %1, %2 nests").arg(value >> 8).arg(value & 0xFF);
                return t;
            }
            return "(non documenté)";
        };

        m_lblStatus->setText("Lecture de la configuration…");
        m_lblStatus->repaint();
        QApplication::setOverrideCursor(Qt::WaitCursor);

        QStringList report;
        report << QString("=== Relevé de configuration StoreX – %1 – port %2 ===")
                      .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"),
                           m_liconic->portName());
        report << QString("Configuration LiconicController : %1 hotels × %2 nests")
                      .arg(m_spStackersCfg->value()).arg(m_spLevelsCfg->value());
        report << "--- Data Memories (RD DMn) ---";
        for (int dm : dms) {
            int v = 0;
            const bool ok = m_liconic->readDM(dm, v);
            const QString val = ok ? QString("%1").arg(v, 5, 10, QChar('0'))
                                   : QString("illisible (%1)").arg(m_liconic->lastRawResponse());
            report << QString("DM%1 = %2   %3")
                          .arg(dm, -4)
                          .arg(val)
                          .arg(dmLabel(dm, v, ok));
        }
        report << "--- Flags (RD n) ---";
        for (const auto &f : flagLabels) {
            int v = 0;
            const bool ok = m_liconic->readFlag(f.first, v);
            const QString val = ok ? QString::number(v)
                                   : QString("illisible (%1)").arg(m_liconic->lastRawResponse());
            report << QString("%1 = %2   %3").arg(f.first).arg(val).arg(f.second);
        }
        report << "=== Fin du relevé ===";

        QApplication::restoreOverrideCursor();

        for (const QString &line : report)
            onAppendLog(line, false);
        QApplication::clipboard()->setText(report.join("\n"));

        // Enregistrement dans un fichier texte, à envoyer tel quel
        const QString defaultName = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
            .filePath(QString("Liconic_configuration_%1.txt")
                          .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss")));
        const QString fileName = QFileDialog::getSaveFileName(
            this, "Enregistrer le relevé de configuration", defaultName,
            "Fichier texte (*.txt)");

        if (fileName.isEmpty()) {
            m_lblStatus->setText("Configuration lue : relevé dans le journal et copié dans le "
                                 "presse-papiers (non enregistré)");
            return;
        }
        QFile f(fileName);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate)) {
            failAction(QString("Impossible d'enregistrer %1 : %2").arg(fileName, f.errorString()));
            return;
        }
        QTextStream ts(&f);
        ts.setCodec("UTF-8");
        ts.setGenerateByteOrderMark(true);      // accents lisibles dans le Bloc-notes
        for (const QString &line : report)
            ts << line << "\n";               // \n -> CR LF sous Windows (mode Text)
        f.close();

        onAppendLog(QString("Relevé enregistré : %1").arg(QDir::toNativeSeparators(fileName)), false);
        m_lblStatus->setText(QString("Relevé enregistré : %1 (aussi copié dans le presse-papiers)")
                                 .arg(QDir::toNativeSeparators(fileName)));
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
    m_connected = connected;
    if (!connected) {
        m_machineLevels   = 0;
        m_machineStackers = 0;
    }

    QStringList btns = {"btnReset","btnActivate","btnDeactivate",
                        "btnOpenGate","btnCloseGate","btnTerminate",
                        "btnImport","btnExport","btnPick","btnPlace",
                        "btnToXfer","btnFromXfer","btnBCR","btnBCR",
                        "btnShOn","btnShOff","btnShortImport","btnShortExport",
                        "btnSetPos","btnSetTemp","btnSetHum","btnSetCO2","btnSetN2",
                        "btnReadEnv","btnReadAll","btnReadConfig"};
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

    // Doit rester en dernier : re-désactive les boutons de mouvement si la
    // géométrie configurée ne correspond pas à celle de l'automate.
    updateAddressingState();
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
    readMachineGeometry();  // DM25 / DM29 comparés à la géométrie configurée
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
    m_lblStatus->setText("Initialisation du handling…");
    m_lblStatus->repaint();

    if (!m_liconic->activateHandling()) {
        failAction(QString("Activer : commande refusée (réponse : %1)")
                       .arg(m_liconic->lastRawResponse()));
        return;
    }

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ready = m_liconic->waitReady(ACTIVATE_TIMEOUT_MS);
    QApplication::restoreOverrideCursor();
    setStatusIndicator(ready);

    if (ready)
        m_lblStatus->setText("Handling activé");
    else
        reportHandlingError("Activer");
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
    if (!confirmXferHasPlate("Import")) return;
    runPlateMove("Import (ST 1904)", [this](){ return m_liconic->importPlate(); });
}

void MainWindow::onExportClicked()
{
    // Erreur 13 du manuel : Export alors qu'une plaque est déjà sur la station
    if (!xferStationFree("Export")) return;
    if (!runPlateMove("Export (ST 1905)", [this](){ return m_liconic->exportPlate(); }))
        return;

    // ST 1905 est un cycle complet : la plaque est maintenant sur la station de
    // transfert et la pelle est vide. Ne PAS envoyer ST 1906 ensuite.
    int xfer = 0;
    if (m_liconic->readXferSensor(xfer) && xfer == 1)
        m_lblStatus->setText(m_lblStatus->text() + " – plaque sur la station de transfert");
    else
        failAction("Export terminé, mais aucune plaque détectée sur la station de transfert "
                   "(RD 1813 = 0) : emplacement vide ?");
}

void MainWindow::onPickClicked()
{
    runPlateMove("Pick hotel → pelle (ST 1908)", [this](){ return m_liconic->pickFromStacker(); });
}

void MainWindow::onPlaceClicked()
{
    runPlateMove("Place pelle → hotel (ST 1909)", [this](){ return m_liconic->placeToStacker(); });
}

// ─── Séquences communes ──────────────────────────────────────
// Ready-Bit à 1 -> action -> attente du Ready-Bit -> lecture de l'erreur.
// Bloquant (comme avant) : aucun événement n'est traité pendant l'attente,
// donc aucun second clic ne peut s'intercaler dans la séquence.
bool MainWindow::runWithReady(std::function<bool()> action, const QString &actionName)
{
    if (!m_liconic->isOpen())
        return false;

    // Manuel §1.2.5 : une commande ne peut être envoyée que si RD 1915 = 1
    if (!m_liconic->isReady()) {
        setStatusIndicator(false);
        reportHandlingError(actionName + " refusé");
        return false;
    }

    // Handling non activé (RD 1801 = 0) : l'automate refuse le mouvement (E0 sur
    // le simulateur). On le dit clairement avant d'envoyer quoi que ce soit.
    // « Envoyer quand même » reste possible, au cas où un StoreX réel ne
    // maintiendrait pas ce drapeau à 1 après l'activation.
    int handling = 0;
    if (m_liconic->readHandlingStatus(handling) && handling == 0) {
        QMessageBox box(QMessageBox::Warning, "Handling non activé",
                        "Le StoreX indique que le handling n'est pas activé (RD 1801 = 0).\n\n"
                        "Cliquez « Activer » et attendez « Handling activé » avant de "
                        "déplacer une plaque.",
                        QMessageBox::NoButton, this);
        QPushButton *btnCancel = box.addButton("Annuler", QMessageBox::RejectRole);
        QPushButton *btnSend   = box.addButton("Envoyer quand même", QMessageBox::AcceptRole);
        btnSend->setObjectName("btnSendAnyway");
        btnCancel->setObjectName("btnCancelSend");
        box.setDefaultButton(btnCancel);
        box.exec();
        if (box.clickedButton() != btnSend) {
            failAction(actionName + " annulé : handling non activé (RD 1801 = 0) – cliquez Activer");
            return false;
        }
    }

    m_lblStatus->setText(actionName + " en cours…");
    m_lblStatus->repaint();

    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool sent  = action();
    const bool ready = sent && m_liconic->waitReady(MOVE_TIMEOUT_MS);
    QApplication::restoreOverrideCursor();

    if (!sent) {
        failAction(QString("%1 : commande refusée (réponse : %2)")
                       .arg(actionName, m_liconic->lastRawResponse()));
        return false;
    }

    setStatusIndicator(ready);
    if (!ready) {
        reportHandlingError(actionName);
        return false;
    }

    m_lblStatus->setText(actionName + " terminé");
    return true;
}

// Écrit DM0 / DM5 d'après les champs affichés puis lance la commande : la
// position envoyée est toujours celle qui est à l'écran (séquence STX_DoPlate
// du manuel, §1.5).
bool MainWindow::runPlateMove(const QString &actionName, std::function<bool()> command)
{
    if (m_addressingMismatch) {
        failAction(actionName + " refusé : nombre de nests par hotel configuré différent de DM25");
        return false;
    }

    const int slot  = m_spSlot->value();
    const int level = m_spLevel->value();
    const QString name = QString("%1 [N=%2 : hotel %3 / nest %4]")
                             .arg(actionName)
                             .arg(m_spIndex->value())
                             .arg(slot)
                             .arg(level);

    return runWithReady([this, slot, level, command]() {
        return m_liconic->setStackerSlot(slot)
            && m_liconic->setLevel(level)
            && command();
    }, name);
}

// Lit RD 1814 et DM200 et affiche la cause (manuel §1.4)
void MainWindow::reportHandlingError(const QString &actionName)
{
    int flag = 0;
    int code = 0;
    const bool okFlag = m_liconic->readErrorFlag(flag);
    const bool okCode = m_liconic->readErrorCode(code);

    QString msg;
    if (okFlag && flag == 1) {
        const QString codeTxt = okCode ? QString("%1").arg(code, 5, 10, QChar('0'))
                                       : QString("?");
        const QString cause   = okCode ? LiconicComm::handlingErrorText(code)
                                       : QString("DM200 illisible");
        msg = QString("%1 : ERREUR %2 – %3. Faire Reset puis Activer.")
                  .arg(actionName, codeTxt, cause);
    } else if (okFlag) {
        msg = QString("%1 : StoreX non prêt (RD 1915 = 0), sans erreur signalée (RD 1814 = 0)")
                  .arg(actionName);
    } else {
        msg = QString("%1 : pas de réponse du StoreX").arg(actionName);
    }
    failAction(msg);
}

void MainWindow::failAction(const QString &msg)
{
    m_lblStatus->setText(msg);
    onAppendLog(msg, true);
}

// ─── Station de transfert (RD 1813) ──────────────────────────
// Avant de poser une plaque sur la station : elle doit être libre.
bool MainWindow::xferStationFree(const QString &actionName)
{
    int xfer = 0;
    if (!m_liconic->readXferSensor(xfer)) {
        failAction(QString("%1 refusé : capteur de la station de transfert illisible (RD 1813)")
                       .arg(actionName));
        return false;
    }
    if (xfer == 1) {
        failAction(QString("%1 refusé : une plaque est déjà sur la station de transfert "
                           "(RD 1813 = 1). Retirez-la d'abord.").arg(actionName));
        return false;
    }
    return true;
}

// Avant de prendre une plaque sur la station : simple confirmation si le
// capteur ne voit rien (le manuel ne documente pas d'erreur dédiée).
bool MainWindow::confirmXferHasPlate(const QString &actionName)
{
    int xfer = 0;
    if (m_liconic->readXferSensor(xfer) && xfer == 1)
        return true;

    return QMessageBox::question(this, actionName,
               "Aucune plaque détectée sur la station de transfert (RD 1813 = 0).\n"
               "Envoyer la commande quand même ?",
               QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
}

// ─── Adressage : N <-> cassette / niveau ─────────────────────
void MainWindow::loadAddressingSettings()
{
    QSettings st("ADRETEK", "LiconicController");
    const int levels   = st.value("addressing/levelsPerStacker", DEFAULT_LEVELS_PER_STACKER).toInt();
    const int stackers = st.value("addressing/stackerCount",     DEFAULT_STACKER_COUNT).toInt();

    QSignalBlocker b1(m_spLevelsCfg);
    QSignalBlocker b2(m_spStackersCfg);
    m_spLevelsCfg->setValue(levels);       // borné par la plage du champ
    m_spStackersCfg->setValue(stackers);
}

void MainWindow::saveAddressingSettings()
{
    QSettings st("ADRETEK", "LiconicController");
    st.setValue("addressing/levelsPerStacker", m_spLevelsCfg->value());
    st.setValue("addressing/stackerCount",     m_spStackersCfg->value());
}

// Applique L et le nombre de cassettes aux plages des champs ; N est conservé
// (c'est la référence côté Amethyst), cassette / niveau sont recalculés.
void MainWindow::applyAddressingConfig()
{
    const int levels   = m_spLevelsCfg->value();
    const int stackers = m_spStackersCfg->value();
    const int capacity = levels * stackers;

    {
        QSignalBlocker b1(m_spIndex);
        QSignalBlocker b2(m_spSlot);
        QSignalBlocker b3(m_spLevel);
        const int n = qBound(1, m_spIndex->value(), capacity);
        m_spIndex->setRange(1, capacity);
        m_spSlot->setRange(1, stackers);
        m_spLevel->setRange(1, levels);
        m_spIndex->setValue(n);
    }
    if (QSpinBox *s = W(QSpinBox, "spShortN"))
        s->setRange(1, capacity);

    onIndexChanged();
}

void MainWindow::onIndexChanged()
{
    int slot  = 1;
    int level = 1;
    if (!LiconicComm::addressFromIndex(m_spIndex->value(), m_spLevelsCfg->value(),
                                       m_spStackersCfg->value(), slot, level))
        return;

    QSignalBlocker b1(m_spSlot);
    QSignalBlocker b2(m_spLevel);
    m_spSlot->setValue(slot);
    m_spLevel->setValue(level);
}

void MainWindow::onSlotLevelChanged()
{
    QSignalBlocker b(m_spIndex);
    m_spIndex->setValue(LiconicComm::indexFromAddress(m_spSlot->value(), m_spLevel->value(),
                                                      m_spLevelsCfg->value()));
}

void MainWindow::onAddressingConfigChanged()
{
    applyAddressingConfig();
    saveAddressingSettings();
    updateAddressingState();
}

// Lit la géométrie déclarée par l'automate. Une valeur illisible ou nulle
// (ancien firmware, simulateur) est traitée comme « non lue ».
void MainWindow::readMachineGeometry()
{
    int v = 0;
    m_machineLevels   = (m_liconic->readMaxLevels(v)    && v > 0) ? v : 0;
    m_machineStackers = (m_liconic->readStackerCount(v) && v > 0) ? v : 0;

    updateAddressingState();
    onAppendLog(m_lblAddrInfo->text(), m_addressingMismatch);
}

// Seul DM25 (nests par hotel) est contrôlé, et bloque les mouvements en cas
// d'écart : avec un L faux, la conversion de N désignerait un autre
// emplacement sans aucune erreur de l'automate.
// DM29 est affiché à titre d'information : le manuel le donne comme nombre de
// cassettes (§1.3.1), mais un STX220 réel renvoie 800. Un nombre d'hotels
// configuré trop grand n'est pas dangereux : l'automate répond erreur 11.
void MainWindow::updateAddressingState()
{
    const int levels   = m_spLevelsCfg->value();
    const int stackers = m_spStackersCfg->value();
    const bool levelsKnown   = m_machineLevels   > 0;
    const bool stackersKnown = m_machineStackers > 0;

    m_addressingMismatch = m_connected && levelsKnown && m_machineLevels != levels;

    const QString dm29 = stackersKnown ? QString::number(m_machineStackers) : QString("?");
    const bool dm29Differs = stackersKnown && m_machineStackers != stackers;
    const QString dm29Info = dm29Differs
        ? QString(" DM29 = %1 ≠ %2 hotels configurés : DM29 ignoré, vérifiez le nombre "
                  "d'hotels sur la machine.").arg(dm29).arg(stackers)
        : QString(" DM29 = %1.").arg(dm29);

    QString text;
    QString style;
    if (!m_connected) {
        text  = "StoreX : non connecté";
        style = "color:#888;";
    } else if (m_addressingMismatch) {
        text  = QString("INCOHÉRENT – StoreX : %1 nests par hotel (DM25), configuré : %2. "
                        "Mouvements de plaque bloqués.")
                    .arg(m_machineLevels).arg(levels) + dm29Info;
        style = "color:#ff4444; font-weight:bold;";
    } else if (levelsKnown && !dm29Differs) {
        text  = QString("StoreX : %1 nests par hotel (DM25) – conforme à la configuration "
                        "(%2 hotels × %1 nests).").arg(levels).arg(stackers) + dm29Info;
        style = "color:#44ff44;";
    } else if (levelsKnown) {
        text  = QString("StoreX : %1 nests par hotel (DM25) – conforme.").arg(levels) + dm29Info;
        style = "color:#ffaa33;";
    } else {
        text  = QString("StoreX : DM25 illisible – nombre de nests par hotel NON vérifié, "
                        "contrôlez L à la main.") + dm29Info;
        style = "color:#ffaa33; font-weight:bold;";
    }
    m_lblAddrInfo->setText(text);
    m_lblAddrInfo->setStyleSheet(style);

    for (const char *name : ADDRESS_BUTTONS) {
        if (QPushButton *b = W(QPushButton, name))
            b->setEnabled(m_connected && !m_addressingMismatch);
    }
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
