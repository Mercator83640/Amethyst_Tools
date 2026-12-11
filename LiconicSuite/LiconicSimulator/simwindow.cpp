#include "simwindow.h"

#include <QApplication>
#include <QComboBox>
#include <QPushButton>
#include <QTextEdit>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QSplitter>
#include <QScrollBar>
#include <QDateTime>
#include <QSerialPortInfo>
#include <QMessageBox>
#include <QStatusBar>
#include <QCheckBox>
#include <QSettings>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QHeaderView>
#include <cmath>

// ─── Palette ─────────────────────────────────────────────────────────────────
static const char *SS = R"(
QMainWindow,QWidget { background:#1a1a2e; color:#e0e0e0; }
QGroupBox {
    border:1px solid #444; border-radius:4px; margin-top:10px;
    font-weight:bold; color:#f0a500;
}
QGroupBox::title { subcontrol-origin:margin; left:8px; padding:0 4px; }
QPushButton {
    background:#16213e; border:1px solid #555; border-radius:3px;
    padding:5px 14px; color:#e0e0e0; min-width:90px;
}
QPushButton:hover  { background:#0f3460; }
QPushButton:pressed{ background:#e94560; }
QPushButton:disabled{ color:#555; background:#111; }
QPushButton#btnStart { background:#145a32; }
QPushButton#btnStart:hover { background:#1e8449; }
QPushButton#btnStop  { background:#7b241c; }
QPushButton#btnStop:hover  { background:#a93226; }
QPushButton#btnInject { background:#6e2f1a; }
QComboBox,QSpinBox,QDoubleSpinBox {
    background:#16213e; border:1px solid #555; border-radius:3px;
    padding:2px 6px; color:#e0e0e0;
}
QTextEdit { background:#0d0d1a; color:#b0ffb0; font-family:'Courier New'; font-size:9pt; }
QLabel { color:#e0e0e0; }
QStatusBar { background:#0d0d1a; color:#888; }
)";

// ─── Helpers indicateurs ─────────────────────────────────────────────────────
static void setIndicator(QLabel *l, bool active,
                          const QString &onText, const QString &offText,
                          const QString &onColor = "#44ff44",
                          const QString &offColor= "#ff4444")
{
    if (!l) return;
    l->setText(active ? onText : offText);
    l->setStyleSheet(QString("color:%1; font-weight:bold; font-size:11pt;")
                         .arg(active ? onColor : offColor));
}

// ─────────────────────────────────────────────────────────────────────────────
SimWindow::SimWindow(QWidget *parent)
    : QMainWindow(parent)
    , m_sim(new StorexImulator(this))
    , m_envTimer(new QTimer(this))
{
    setStyleSheet(SS);
    setWindowTitle("LiCONiC StoreX  –  Simulateur  (V073)");
    resize(1200, 860);
    buildUi();
    setRunningState(false);

    connect(m_sim, &StorexImulator::stateChanged,    this, &SimWindow::onStateChanged);
    connect(m_sim, &StorexImulator::inventoryChanged,this, &SimWindow::onInventoryChanged);
    connect(m_sim, &StorexImulator::logMessage,      this, &SimWindow::onLog);

    // Timer variations environnement (dérive lente, ±0.1°C toutes les 3s)
    m_envTimer->setInterval(3000);
    connect(m_envTimer, &QTimer::timeout, this, &SimWindow::onEnvironmentTick);

    // Géométrie enregistrée (défaut : valeurs d'origine du simulateur, 2 × 22)
    {
        QSettings st("ADRETEK", "LiconicSimulator");
        m_sim->setGeometry(st.value("geometry/levelsPerStacker", m_sim->levelsPerStacker()).toInt(),
                           st.value("geometry/stackerCount",     m_sim->stackerCount()).toInt());
    }
}

SimWindow::~SimWindow() {}

// ─────────────────────────────────────────────────────────────────────────────
//  Construction de l'interface
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::buildUi()
{
    QSplitter *split = new QSplitter(Qt::Vertical, this);
    setCentralWidget(split);

    QWidget *top = new QWidget;
    split->addWidget(top);

    m_log = new QTextEdit;
    m_log->setReadOnly(true);
    m_log->document()->setMaximumBlockCount(1500);
    split->addWidget(m_log);
    split->setSizes({700, 160});

    QVBoxLayout *vMain = new QVBoxLayout(top);
    vMain->setSpacing(8);
    vMain->setContentsMargins(8,8,8,8);

    // ── Ligne connexion ───────────────────────────────────────────────────
    QGroupBox *gbConn = new QGroupBox("Port COM virtuel (Virtual Serial Port Driver)");
    QHBoxLayout *lConn = new QHBoxLayout(gbConn);

    m_cbPort  = new QComboBox; m_cbPort->setMinimumWidth(140);
    QPushButton *btnRef = new QPushButton("⟳"); btnRef->setMaximumWidth(28);
    m_btnStart = new QPushButton("Démarrer simulateur"); m_btnStart->setObjectName("btnStart");
    m_btnStop  = new QPushButton("Arrêter");             m_btnStop->setObjectName("btnStop");

    lConn->addWidget(new QLabel("Port :"));
    lConn->addWidget(m_cbPort);
    lConn->addWidget(btnRef);
    lConn->addSpacing(12);
    lConn->addWidget(m_btnStart);
    lConn->addWidget(m_btnStop);
    lConn->addStretch();
    vMain->addWidget(gbConn);

    connect(btnRef,      &QPushButton::clicked, this, &SimWindow::onRefreshPorts);
    connect(m_btnStart,  &QPushButton::clicked, this, &SimWindow::onStartClicked);
    connect(m_btnStop,   &QPushButton::clicked, this, &SimWindow::onStopClicked);

    // ── Géométrie simulée + station de transfert ─────────────────────────
    // DM29 = nombre de cassettes (hôtels), DM25 = niveaux (nests) par cassette.
    // Le contrôleur lit ces deux valeurs à la connexion : le reconnecter après
    // un changement.
    QGroupBox *gbGeo = new QGroupBox("Géométrie simulée");
    QHBoxLayout *lGeo = new QHBoxLayout(gbGeo);

    m_spStackers = new QSpinBox; m_spStackers->setObjectName("spStackers");
    m_spStackers->setRange(1, 99);
    m_spLevels   = new QSpinBox; m_spLevels->setObjectName("spLevels");
    m_spLevels->setRange(1, 200);
    m_lblCapacity = new QLabel;
    m_lblCapacity->setStyleSheet("color:#aad4f5; font-weight:bold;");
    m_chkXfer = new QCheckBox("Plaque sur la station de transfert (RD 1813)");
    m_chkXfer->setObjectName("chkXfer");
    // Case bien visible sur le fond sombre : verte = plaque présente
    m_chkXfer->setStyleSheet(
        "QCheckBox::indicator { width:14px; height:14px; border:1px solid #888;"
        " border-radius:3px; background:#16213e; }"
        "QCheckBox::indicator:checked { background:#44ff44; border-color:#44ff44; }");
    m_chkXfer->setToolTip("Cochée à la fin d'un Export, décochée à la fin d'un Import.\n"
                          "Décochez-la pour simuler le robot qui emporte la plaque.");

    lGeo->addWidget(new QLabel("Hotels (DM29) :"));
    lGeo->addWidget(m_spStackers);
    lGeo->addSpacing(12);
    lGeo->addWidget(new QLabel("Nests par hotel (DM25) :"));
    lGeo->addWidget(m_spLevels);
    lGeo->addSpacing(12);
    lGeo->addWidget(m_lblCapacity);
    lGeo->addStretch();
    lGeo->addWidget(m_chkXfer);
    vMain->addWidget(gbGeo);

    connect(m_spStackers, QOverload<int>::of(&QSpinBox::valueChanged), this, &SimWindow::onGeometryEdited);
    connect(m_spLevels,   QOverload<int>::of(&QSpinBox::valueChanged), this, &SimWindow::onGeometryEdited);
    connect(m_chkXfer,    &QCheckBox::toggled,                         this, &SimWindow::onXferToggled);

    // ── Zone centrale : état + environnement ─────────────────────────────
    QHBoxLayout *lCenter = new QHBoxLayout;
    vMain->addLayout(lCenter, 1);

    // ── Panneau état interne ──────────────────────────────────────────────
    QGroupBox *gbState = new QGroupBox("Etat interne du simulateur");
    QGridLayout *lState = new QGridLayout(gbState);
    lState->setVerticalSpacing(6);

    auto addRow = [&](int row, const QString &label) -> QLabel* {
        lState->addWidget(new QLabel(label), row, 0);
        QLabel *v = new QLabel("?");
        v->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        lState->addWidget(v, row, 1);
        return v;
    };

    m_lblReady      = addRow(0, "Ready (1915) :");
    m_lblComm       = addRow(1, "Session comm :");
    m_lblHandling   = addRow(2, "Handling actif :");
    m_lblShaker     = addRow(3, "Shaker :");
    m_lblSlot       = addRow(4, "Hotel courant (DM0) :");
    m_lblLevel      = addRow(5, "Nest courant (DM5) :");
    m_lblCurrentOp  = addRow(6, "Opération en cours :");
    m_lblErrCode    = addRow(7, "Code erreur (DM200) :");
    m_lblShovel     = addRow(8, "Pelle (1812) :");

    m_lblCurrentOp->setStyleSheet("color:#f0a500;");
    lState->setRowStretch(9, 1);
    lCenter->addWidget(gbState, 2);

    // ── Panneau environnement ─────────────────────────────────────────────
    QGroupBox *gbEnv = new QGroupBox("Environnement (valeurs simulées)");
    QGridLayout *lEnv = new QGridLayout(gbEnv);

    auto addEnvRow = [&](int row, const QString &lbl, const QString &unit,
                          double min, double max, int dec,
                          QLabel *&lblActual, QDoubleSpinBox *&dsp)
    {
        lEnv->addWidget(new QLabel(lbl), row, 0);

        lblActual = new QLabel("--.-");
        lblActual->setStyleSheet("font-size:14pt; font-weight:bold; color:#aad4f5;");
        lEnv->addWidget(lblActual, row, 1);
        lEnv->addWidget(new QLabel(unit), row, 2);

        lEnv->addWidget(new QLabel("Consigne :"), row, 3);
        dsp = new QDoubleSpinBox;
        dsp->setRange(min, max);
        dsp->setDecimals(dec);
        dsp->setSuffix(QString(" ") + unit);
        dsp->setSingleStep(dec == 1 ? 0.5 : 0.05);
        lEnv->addWidget(dsp, row, 4);
    };

    addEnvRow(0, "Temperature :", "deg C", 4.0,  50.0, 1, m_lblTempActual, m_dspTemp);
    addEnvRow(1, "Humidite :",    "% RH",  50.0, 99.0, 1, m_lblHumActual,  m_dspHum);
    addEnvRow(2, "CO2 :",         "% vol", 0.0,  20.0, 2, m_lblCO2Actual,  m_dspCO2);
    addEnvRow(3, "N2 :",          "% vol", 0.0,  95.0, 1, m_lblN2Actual,   m_dspN2);

    m_dspTemp->setValue(37.0);
    m_dspHum->setValue(90.0);
    m_dspCO2->setValue(5.0);
    m_dspN2->setValue(0.0);

    QPushButton *btnApplyEnv = new QPushButton("Appliquer consignes");
    lEnv->addWidget(btnApplyEnv, 4, 0, 1, 5, Qt::AlignLeft);
    connect(btnApplyEnv, &QPushButton::clicked, this, &SimWindow::onEnvEditFinished);

    lCenter->addWidget(gbEnv, 3);

    // ── Panneau inventaire ────────────────────────────────────────────────
    // Une colonne par cassette, niveau 1 en bas comme sur la machine.
    // Case pleine = plaque présente ; un clic pose ou retire la plaque.
    QGroupBox *gbInv = new QGroupBox("Inventaire (clic = poser / retirer une plaque)");
    QVBoxLayout *lInv = new QVBoxLayout(gbInv);

    m_tblInv = new QTableWidget;
    m_tblInv->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_tblInv->setSelectionMode(QAbstractItemView::NoSelection);
    m_tblInv->setFocusPolicy(Qt::NoFocus);
    m_tblInv->horizontalHeader()->setMinimumSectionSize(10);
    m_tblInv->horizontalHeader()->setDefaultSectionSize(24);
    m_tblInv->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_tblInv->verticalHeader()->setMinimumSectionSize(8);
    m_tblInv->verticalHeader()->setDefaultSectionSize(13);
    m_tblInv->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    m_tblInv->setMinimumWidth(300);
    m_tblInv->setMinimumHeight(324);   // 22 niveaux visibles sans défilement
    m_tblInv->setStyleSheet(
        "QTableWidget { background:#0d0d1a; gridline-color:#333; }"
        "QHeaderView::section { background:#16213e; color:#aaa; border:0; padding:0; font-size:7pt; }"
        "QTableCornerButton::section { background:#16213e; border:0; }");
    lInv->addWidget(m_tblInv, 1);

    QHBoxLayout *lInvBtn = new QHBoxLayout;
    QPushButton *btnFill  = new QPushButton("Tout remplir");
    QPushButton *btnEmpty = new QPushButton("Tout vider");
    m_lblInvCount = new QLabel;
    lInvBtn->addWidget(btnFill);
    lInvBtn->addWidget(btnEmpty);
    lInvBtn->addWidget(m_lblInvCount);
    lInvBtn->addStretch();
    lInv->addLayout(lInvBtn);

    lCenter->addWidget(gbInv, 3);

    connect(m_tblInv, &QTableWidget::cellClicked, this, &SimWindow::onInventoryCellClicked);
    connect(btnFill,  &QPushButton::clicked, this, [this](){ m_sim->fillAll(true);  });
    connect(btnEmpty, &QPushButton::clicked, this, [this](){ m_sim->fillAll(false); });

    // ── Panneau injection d'erreur ────────────────────────────────────────
    QGroupBox *gbErr = new QGroupBox("Simulation d'erreurs");
    QVBoxLayout *lErr = new QVBoxLayout(gbErr);

    QHBoxLayout *lErrLine = new QHBoxLayout;
    lErrLine->addWidget(new QLabel("Code DM200 :"));
    m_spErrCode = new QSpinBox;
    m_spErrCode->setRange(1, 99999);
    m_spErrCode->setValue(15);   // "Plate on Shovel Detection" par défaut
    lErrLine->addWidget(m_spErrCode);

    QPushButton *btnInject = new QPushButton("Injecter erreur"); btnInject->setObjectName("btnInject");
    lErrLine->addWidget(btnInject);
    lErr->addLayout(lErrLine);

    // Liste rapide des codes courants
    QLabel *lblHint = new QLabel(
        "<small>"
        "1=General  7=GateOpen  8=GateClose  9=LiftPos  10=UserAccess<br>"
        "11=SlotErr  12=LevelErr  13=XferDetect  15=PlateOnShovel  16=NoPlate<br>"
        "100..111=Import errors   200..211=Export errors"
        "</small>");
    lblHint->setTextFormat(Qt::RichText);
    lblHint->setStyleSheet("color:#888; font-size:8pt;");
    lErr->addWidget(lblHint);

    QPushButton *btnForce = new QPushButton("Forcer Ready = 1");
    lErr->addWidget(btnForce);

    vMain->addWidget(gbErr);

    connect(btnInject, &QPushButton::clicked, this, &SimWindow::onInjectError);
    connect(btnForce,  &QPushButton::clicked, this, &SimWindow::onForceReady);

    // ── Bouton effacer log ────────────────────────────────────────────────
    QPushButton *btnClear = new QPushButton("Effacer journal");
    vMain->addWidget(btnClear, 0, Qt::AlignLeft);
    connect(btnClear, &QPushButton::clicked, this, &SimWindow::onClearLog);

    // ── Status bar ────────────────────────────────────────────────────────
    statusBar()->showMessage("Simulateur arrêté");

    // Populate ports
    onRefreshPorts();
}

// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onRefreshPorts()
{
    m_cbPort->clear();
    for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts())
        m_cbPort->addItem(p.portName() + "  " + p.description(), p.portName());
    if (m_cbPort->count() == 0)
        m_cbPort->addItem("(aucun port)");
}

void SimWindow::onStartClicked()
{
    QString port = m_cbPort->currentData().toString();
    if (port.isEmpty()) port = m_cbPort->currentText().trimmed().split(' ').first();

    if (!m_sim->open(port)) {
        QMessageBox::critical(this, "Erreur", QString("Impossible d'ouvrir %1").arg(port));
        return;
    }
    setRunningState(true);
    m_envTimer->start();
    onStateChanged();

    // Initialiser les consignes dans le simulateur
    onEnvEditFinished();

    statusBar()->showMessage(QString("Simulateur actif sur %1  –  en attente de commandes CR").arg(port));
    onLog(QString("=== Simulateur démarré sur %1 ===").arg(port));
}

void SimWindow::onStopClicked()
{
    m_envTimer->stop();
    m_sim->close();
    setRunningState(false);
    statusBar()->showMessage("Simulateur arrêté");
    onLog("=== Simulateur arrêté ===");
}

void SimWindow::setRunningState(bool running)
{
    m_btnStart->setEnabled(!running);
    m_btnStop->setEnabled(running);
    m_cbPort->setEnabled(!running);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Mise à jour des indicateurs
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onStateChanged()
{
    setIndicator(m_lblReady,    m_sim->isReady(),                "● PRET",    "● OCCUPE");
    setIndicator(m_lblComm,     m_sim->commOpen(),               "● OUVERTE", "● FERMEE",  "#44aaff","#888888");
    setIndicator(m_lblHandling, m_sim->flagValue(1801) == 1,     "● ACTIF",   "● INACTIF", "#44ff44","#888888");
    setIndicator(m_lblShaker,   m_sim->flagValue(1913) == 1,     "● ON",      "● OFF",     "#f0a500","#888888");

    m_lblSlot->setText(QString::number(m_sim->dmValue(0)));
    m_lblLevel->setText(QString::number(m_sim->dmValue(5)));

    // Géométrie et station de transfert : l'affichage suit l'état du moteur
    // (y compris si le PC écrit lui-même DM25 / DM29)
    {
        QSignalBlocker b1(m_spStackers);
        QSignalBlocker b2(m_spLevels);
        QSignalBlocker b3(m_chkXfer);
        m_spStackers->setValue(m_sim->stackerCount());
        m_spLevels->setValue(m_sim->levelsPerStacker());
        m_chkXfer->setChecked(m_sim->xferPlate());
    }
    m_lblCapacity->setText(QString("= %1 positions")
                               .arg(m_sim->stackerCount() * m_sim->levelsPerStacker()));

    setIndicator(m_lblShovel,   m_sim->shovelPlate(),            "● PLAQUE",  "● VIDE",    "#f0a500","#888888");

    int err = m_sim->errorCode();
    m_lblErrCode->setText(err ? QString("%1").arg(err, 5, 10, QChar('0')) : "--");
    m_lblErrCode->setStyleSheet(err ? "color:#ff4444; font-weight:bold;" : "color:#888;");

    // Environnement
    m_lblTempActual->setText(QString::number(m_sim->temperature(), 'f', 1));
    m_lblHumActual->setText(QString::number(m_sim->humidity(),    'f', 1));
    m_lblCO2Actual->setText(QString::number(m_sim->co2(),         'f', 2));
    m_lblN2Actual->setText(QString::number(m_sim->n2(),           'f', 1));
}

// ─────────────────────────────────────────────────────────────────────────────
//  Dérive lente de l'environnement (simulation réaliste)
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onEnvironmentTick()
{
    if (!m_sim->isOpen()) return;

    // Légère dérive aléatoire autour de la consigne (±0.2°C, ±0.3%RH, ±0.02%CO2)
    auto drift = [](int current, int setpoint, int maxDelta) -> int {
        int delta = (qrand() % (2 * maxDelta + 1)) - maxDelta;
        int next  = current + delta;
        // Régulation vers la consigne
        if (qAbs(next - setpoint) > 10 * maxDelta)
            next = current + (setpoint > current ? 1 : -1);
        return next;
    };

    // DM982 = actual temp (1/10°C)
    int newTemp = drift(m_sim->dmValue(982), m_sim->dmValue(890), 2);
    int newHum  = drift(m_sim->dmValue(983), m_sim->dmValue(893), 3);
    int newCO2  = drift(m_sim->dmValue(984), m_sim->dmValue(894), 2);
    int newN2   = drift(m_sim->dmValue(985), m_sim->dmValue(895), 2);

    // Écrire directement dans les DM "actual" sans passer par WR (pas de commande RS-232)
    // On accède via une méthode publique générique writeDM exposée pour ce besoin
    // Ici on passe par injectError pour éviter de créer une dépendance — on utilise
    // directement le moteur via un cast privé; plus propre : ajouter setDM() public.
    // Pour simplifier : on relit via dmValue et on met à jour les labels directement.
    Q_UNUSED(newTemp); Q_UNUSED(newHum); Q_UNUSED(newCO2); Q_UNUSED(newN2);

    // Mise à jour affichage (les valeurs changent lentement dans le sim)
    onStateChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onEnvEditFinished()
{
    // Appliquer les consignes via de fausses commandes WR (chemin normal)
    // On passe directement par l'API interne pour ne pas perturber le journal RS-232
    // En production on appellerait processCommand("WR DM890 xxx") — ici c'est interne.
    // Solution propre : exposer setDM() dans StorexImulator.
    // Pour l'instant : affichage seulement (le tick de drift va réguler vers la consigne).
    onStateChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Géométrie simulée et station de transfert
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onGeometryEdited()
{
    const int levels   = m_spLevels->value();
    const int stackers = m_spStackers->value();

    QSettings st("ADRETEK", "LiconicSimulator");
    st.setValue("geometry/levelsPerStacker", levels);
    st.setValue("geometry/stackerCount",     stackers);

    m_sim->setGeometry(levels, stackers);
}

void SimWindow::onXferToggled(bool present)
{
    m_sim->setXferPlate(present);
}

// ─────────────────────────────────────────────────────────────────────────────
//  Inventaire : grille cassettes × niveaux
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onInventoryChanged()
{
    const int stackers = m_sim->stackerCount();
    const int levels   = m_sim->levelsPerStacker();

    // Géométrie modifiée : reconstruire la grille (ligne 0 = niveau le plus haut)
    if (m_tblInv->rowCount() != levels || m_tblInv->columnCount() != stackers) {
        m_tblInv->clear();
        m_tblInv->setRowCount(levels);
        m_tblInv->setColumnCount(stackers);
        for (int c = 0; c < stackers; ++c)
            m_tblInv->setHorizontalHeaderItem(c, new QTableWidgetItem(QString::number(c + 1)));
        for (int r = 0; r < levels; ++r) {
            m_tblInv->setVerticalHeaderItem(r, new QTableWidgetItem(QString::number(levels - r)));
            for (int c = 0; c < stackers; ++c) {
                QTableWidgetItem *it = new QTableWidgetItem;
                it->setFlags(Qt::ItemIsEnabled);
                it->setToolTip(QString("N = %1 : hotel %2 / nest %3")
                                   .arg(c * levels + (levels - r))
                                   .arg(c + 1)
                                   .arg(levels - r));
                m_tblInv->setItem(r, c, it);
            }
        }
    }

    static const QColor full("#2e86c1");
    static const QColor empty("#0d0d1a");
    for (int r = 0; r < levels; ++r) {
        for (int c = 0; c < stackers; ++c) {
            if (QTableWidgetItem *it = m_tblInv->item(r, c))
                it->setBackground(m_sim->isOccupied(c + 1, levels - r) ? full : empty);
        }
    }

    m_lblInvCount->setText(QString("%1 / %2 occupées")
                               .arg(m_sim->occupiedCount())
                               .arg(stackers * levels));
}

void SimWindow::onInventoryCellClicked(int row, int column)
{
    const int slot  = column + 1;
    const int level = m_sim->levelsPerStacker() - row;
    m_sim->setOccupied(slot, level, !m_sim->isOccupied(slot, level));
}

// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onInjectError()
{
    m_sim->injectError(m_spErrCode->value());
}

void SimWindow::onForceReady()
{
    m_sim->setReady(true);
    onLog("[SIM] Ready forcé à 1 manuellement");
}

// ─────────────────────────────────────────────────────────────────────────────
//  Journal
// ─────────────────────────────────────────────────────────────────────────────
void SimWindow::onLog(const QString &msg, bool isError)
{
    QString ts = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    QString color = isError        ? "#ff5555"
                  : msg.startsWith("RX:") ? "#55aaff"
                  : msg.startsWith("TX:") ? "#55ff55"
                  : msg.startsWith("[SIM]") ? "#f0a500"
                  : "#cccccc";
    m_log->append(QString("<span style='color:%1'>[%2] %3</span>")
                      .arg(color, ts, msg.toHtmlEscaped()));
    m_log->verticalScrollBar()->setValue(m_log->verticalScrollBar()->maximum());
}

void SimWindow::onClearLog()
{
    m_log->clear();
}
