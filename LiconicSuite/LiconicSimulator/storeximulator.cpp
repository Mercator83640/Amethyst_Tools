#include "storeximulator.h"
#include <QStringList>
#include <QDebug>

// Délimiteurs protocole V073
static const char     PC_DELIM  = '\r';          // PC → STX
static const QString  STX_DELIM = "\r\n";        // STX → PC

// Durées simulées (ms) pour les opérations mécaniques
static const int DUR_INIT   = 3000;
static const int DUR_IMPORT = 4000;
static const int DUR_EXPORT = 3500;
static const int DUR_PICK   = 2500;
static const int DUR_PLACE  = 2500;
static const int DUR_XFER   = 2000;
static const int DUR_GATE   = 800;
static const int DUR_BCR    = 1500;

StorexImulator::StorexImulator(QObject *parent)
    : QObject(parent)
    , m_serial(new QSerialPort(this))
    , m_commOpen(false)
    , m_opTimer(new QTimer(this))
    , m_opKind(OpNone)
    , m_opSlot(0)
    , m_opLevel(0)
{
    // ── Initialisation des Data Memories (valeurs par défaut doc V073) ────
    m_dm[0]   = 1;      // slot courant
    m_dm[1]   = 1;      // slot position actuelle (lecture)
    m_dm[5]   = 1;      // niveau courant
    m_dm[10]  = 0;      // short access target
    m_dm[15]  = 0;      // short access target (unsigned export)
    m_dm[20]  = 600;    // z-offset handler
    m_dm[21]  = 500;    // dz pick/place stacker
    m_dm[22]  = 42000;  // in-transfer z
    m_dm[23]  = 1925;   // z-pitch
    m_dm[24]  = 42000;  // out-transfer z
    m_dm[25]  = 22;     // nb niveaux par cassette  (réglable : setGeometry)
    m_dm[26]  = 800;    // dz pick/place transfer
    m_dm[27]  = 200;    // BCR z-lift offset
    m_dm[28]  = 800;    // dz out-transfer
    m_dm[29]  = 10;      // nb cassettes             (réglable : setGeometry)
    m_dm[38]  = 50;     // carousel rotation speed
    m_dm[39]  = 25;     // shaker speed
    m_dm[80]  = 70;     // left stacker position
    m_dm[81]  = 940;    // right stacker position
    m_dm[82]  = 3500;   // transfer station position
    m_dm[200] = 0;      // error code

    // Environnement
    m_dm[890] = 370;    // set temp 37.0°C
    m_dm[893] = 900;    // set humidity 90.0%
    m_dm[894] = 500;    // set CO2 5.00%
    m_dm[895] = 0;      // set N2 0.00%
    m_dm[982] = 370;    // actual temp
    m_dm[983] = 900;    // actual humidity
    m_dm[984] = 500;    // actual CO2
    m_dm[985] = 0;      // actual N2

    // ── Flags par défaut ──────────────────────────────────────────────────
    m_flags[1800] = 0;  // (réservé)
    m_flags[1801] = 0;  // handling system active
    m_flags[1807] = 0;  // 2nd transfer sensor
    m_flags[1812] = 0;  // shovel plate sensor (1 = plaque sur la pelle)
    m_flags[1813] = 0;  // transfer station sensor
    m_flags[1814] = 0;  // error flag
    m_flags[1815] = 0;  // plate-ready flag (numéro cité dans le texte du manuel)
    m_flags[1900] = 0;  // reset
    m_flags[1901] = 0;  // gate open
    m_flags[1902] = 0;  // gate close / continue
    m_flags[1903] = 0;  // terminate access
    m_flags[1904] = 0;  // import
    m_flags[1905] = 0;  // export
    m_flags[1906] = 0;  // set plate to xfer
    m_flags[1907] = 0;  // get plate from xfer
    m_flags[1908] = 0;  // pick from stacker
    m_flags[1909] = 0;  // place to stacker
    m_flags[1910] = 0;  // BCR position
    m_flags[1911] = 0;  // shovel sensor activate
    m_flags[1912] = 0;  // swap station position
    m_flags[1913] = 0;  // shaker
    m_flags[1914] = 0;  // plate-ready flag
    m_flags[1915] = 1;  // ready-bit  ← '1' au repos

    // Config RS-232 identique au vrai StoreX (section 1.1)
    m_serial->setBaudRate(QSerialPort::Baud9600);
    m_serial->setDataBits(QSerialPort::Data8);
    m_serial->setParity(QSerialPort::EvenParity);
    m_serial->setStopBits(QSerialPort::OneStop);
    m_serial->setFlowControl(QSerialPort::NoFlowControl);

    // Inventaire de départ : toutes les positions contiennent une plaque
    fillAll(true);

    connect(m_serial, &QSerialPort::readyRead, this, &StorexImulator::onDataReady);
    m_opTimer->setSingleShot(true);
    connect(m_opTimer, &QTimer::timeout, this, &StorexImulator::onOperationFinished);
}

StorexImulator::~StorexImulator() { close(); }

bool StorexImulator::open(const QString &portName)
{
    m_serial->setPortName(portName);
    if (!m_serial->open(QIODevice::ReadWrite)) {
        emit logMessage(QString("Erreur ouverture %1 : %2").arg(portName, m_serial->errorString()), true);
        return false;
    }
    emit logMessage(QString("Simulateur en écoute sur %1").arg(portName));
    return true;
}

void StorexImulator::close()
{
    if (m_serial->isOpen()) m_serial->close();
    m_commOpen = false;
}

bool StorexImulator::isOpen() const { return m_serial->isOpen(); }

// ─────────────────────────────────────────────────────────────────────────────
//  Réception RS-232 : accumulation jusqu'au délimiteur CR
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::onDataReady()
{
    m_rxBuf += m_serial->readAll();
    while (true) {
        int pos = m_rxBuf.indexOf(PC_DELIM);
        if (pos < 0) break;
        QString cmd = QString::fromLatin1(m_rxBuf.left(pos)).trimmed();
        m_rxBuf.remove(0, pos + 1);
        if (cmd.isEmpty()) continue;

        m_lastCmd = cmd;
        emit logMessage(QString("RX: %1").arg(cmd));

        QString resp = processCommand(cmd);
        m_lastResp = resp;
        sendResponse(resp);

        emit commandReceived(cmd, resp);
        emit stateChanged();
    }
}

void StorexImulator::sendResponse(const QString &resp)
{
    if (!m_serial->isOpen()) return;
    QByteArray tx = resp.toLatin1() + STX_DELIM.toLatin1();
    m_serial->write(tx);
    m_serial->waitForBytesWritten(200);
    emit logMessage(QString("TX: %1").arg(resp));
}

// ─────────────────────────────────────────────────────────────────────────────
//  Cœur du simulateur : interprétation des commandes V073
// ─────────────────────────────────────────────────────────────────────────────
QString StorexImulator::processCommand(const QString &raw)
{
    QStringList parts = raw.trimmed().split(' ', QString::SkipEmptyParts);
    if (parts.isEmpty()) return "E1";

    QString verb = parts[0].toUpper();

    // ── Gestion de session (section 1.2.3) ───────────────────────────────
    if (verb == "CR") {
        m_commOpen = true;
        return "CC";
    }
    if (verb == "CQ") {
        m_commOpen = false;
        return "CF";
    }

    // Toutes les autres commandes nécessitent une session ouverte
    if (!m_commOpen) return "E1";

    // ── ST (Set flag) ────────────────────────────────────────────────────
    if (verb == "ST") {
        if (parts.size() < 2) return "E1";
        int flag = parts[1].toInt();

        // Reset système
        if (flag == 1900) {
            m_flags[1815] = 0;
            m_flags[1914] = 0;
            m_flags[1814] = 0;
            m_dm[200]     = 0;
            m_flags[1915] = 1;
            return "OK";
        }

        // Initialisation handling
        if (flag == 1801) {
            if (m_flags[1915] == 0) {            // occupé
                emit logMessage("[SIM] Activation refusée (E0) : StoreX occupé ou en erreur, faire Reset d'abord", true);
                return "E0";
            }
            startOperation(DUR_INIT, "Initialisation handling");
            m_flags[1801] = 1;
            return "OK";
        }

        // Ouverture porte
        if (flag == 1901) {
            startOperation(DUR_GATE, "Ouverture porte");
            m_flags[1901] = 1; m_flags[1902] = 0;
            return "OK";
        }
        // Fermeture porte / continue
        if (flag == 1902) {
            startOperation(DUR_GATE, "Fermeture porte");
            m_flags[1902] = 1; m_flags[1901] = 0;
            return "OK";
        }
        // Terminer accès
        if (flag == 1903) {
            m_flags[1901] = 0; m_flags[1902] = 0;
            return "OK";
        }

        // Import : station de transfert → cassette
        if (flag == 1904) {
            if (!m_flags[1801]) {
                emit logMessage("[SIM] Import refusé (E0) : handling non activé, envoyer ST 1801 (Activer)", true);
                return "E0";
            }
            if (!checkStackerAddress()) return "OK";   // erreur 11 / 12 levée
            beginImport(m_dm[0], m_dm[5], QString("Import hotel=%1 nest=%2")
                                              .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // Export : cassette → station de transfert
        if (flag == 1905) {
            if (!m_flags[1801]) {
                emit logMessage("[SIM] Export refusé (E0) : handling non activé, envoyer ST 1801 (Activer)", true);
                return "E0";
            }
            if (!checkStackerAddress()) return "OK";   // erreur 11 / 12 levée
            beginExport(m_dm[0], m_dm[5], QString("Export hotel=%1 nest=%2")
                                              .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // Set plate to xfer : pelle → station de transfert
        if (flag == 1906) {
            if (m_flags[1812] == 0)
                setError(16, "Set refusé : aucune plaque sur la pelle");
            else if (m_flags[1813] == 1)
                setError(13, "Set refusé : station de transfert déjà occupée");
            else startOperation(DUR_XFER, "Pose plaque sur station Xfer", OpSet);
            return "OK";
        }
        // Get plate from xfer : station de transfert → pelle
        if (flag == 1907) {
            if (m_flags[1812] == 1)
                setError(15, "Get refusé : une plaque est déjà sur la pelle");
            else startOperation(DUR_XFER, "Prise plaque depuis station Xfer", OpGet);
            return "OK";
        }
        // Pick from stacker : cassette → pelle
        if (flag == 1908) {
            if (!checkStackerAddress()) return "OK";   // erreur 11 / 12 levée
            if (m_flags[1812] == 1)
                setError(15, "Pick refusé : une plaque est déjà sur la pelle");
            else startOperation(DUR_PICK, QString("Pick hotel=%1 nest=%2")
                                    .arg(m_dm[0]).arg(m_dm[5]), OpPick, m_dm[0], m_dm[5]);
            return "OK";
        }
        // Place to stacker : pelle → cassette
        if (flag == 1909) {
            if (!checkStackerAddress()) return "OK";   // erreur 11 / 12 levée
            if (m_flags[1812] == 0)
                setError(16, "Place refusé : aucune plaque sur la pelle");
            else if (isOccupied(m_dm[0], m_dm[5]))
                setError(1, QString("Place refusé : hotel %1 / nest %2 déjà occupé")
                                .arg(m_dm[0]).arg(m_dm[5]));
            else startOperation(DUR_PLACE, QString("Place hotel=%1 nest=%2")
                                    .arg(m_dm[0]).arg(m_dm[5]), OpPlace, m_dm[0], m_dm[5]);
            return "OK";
        }
        // BCR position
        if (flag == 1910) {
            startOperation(DUR_BCR, "Positionnement BCR");
            return "OK";
        }
        // Shovel sensor activate (unités HT) : le flag 1812 reflète maintenant la
        // présence réelle d'une plaque sur la pelle, l'activation n'y touche plus
        if (flag == 1911) {
            return "OK";
        }
        // Shaker ON
        if (flag == 1913) {
            m_flags[1913] = 1;
            return "OK";
        }
        // Auto-end-access flag
        if (flag == 1600) { m_flags[1600] = 1; return "OK"; }
        // Vertical mode
        if (flag == 1604) { m_flags[1604] = 1; return "OK"; }
        // Swap station
        if (flag == 1912) { m_flags[1912] = 1; return "OK"; }

        // Flag inconnu
        return "E0";
    }

    // ── RS (Reset flag) ──────────────────────────────────────────────────
    if (verb == "RS") {
        if (parts.size() < 2) return "E1";
        int flag = parts[1].toInt();

        if (flag == 1801) { m_flags[1801] = 0; return "OK"; }
        if (flag == 1505) { /* reset water low alarm */ return "OK"; }
        if (flag == 1600) { m_flags[1600] = 0; return "OK"; }
        if (flag == 1604) { m_flags[1604] = 0; return "OK"; }
        if (flag == 1912) { m_flags[1912] = 0; return "OK"; }
        if (flag == 1913) { m_flags[1913] = 0; return "OK"; }  // shaker off

        return "E0";
    }

    // ── RD (Read flag or DM) ─────────────────────────────────────────────
    if (verb == "RD") {
        if (parts.size() < 2) return "E1";

        // RD DM<n>
        if (parts[1].toUpper().startsWith("DM")) {
            bool ok;
            int dm = parts[1].mid(2).toInt(&ok);
            if (!ok) return "E0";
            if (!m_dm.contains(dm)) {
                // DM non initialisé → retourner 0 (valeur par défaut)
                return QString("%1").arg(0, 5, 10, QChar('0'));
            }
            return QString("%1").arg(m_dm[dm], 5, 10, QChar('0'));
        }

        // RD <flag>
        bool ok;
        int flag = parts[1].toInt(&ok);
        if (!ok) return "E1";
        if (!m_flags.contains(flag)) return "E0";
        return QString::number(m_flags[flag]);
    }

    // ── WR DM<n> <value>  ────────────────────────────────────────────────
    if (verb == "WR") {
        if (parts.size() < 3) return "E1";
        if (!parts[1].toUpper().startsWith("DM")) return "E1";

        bool ok1, ok2;
        int dm    = parts[1].mid(2).toInt(&ok1);
        int value = parts[2].toInt(&ok2);
        if (!ok1 || !ok2) return "E1";

        // Pas de contrôle de plage à l'écriture : un WR répond toujours OK
        // (manuel §1.2.3). DM0 / DM5 sont comparés à la géométrie (DM29 / DM25)
        // au moment du mouvement, voir checkStackerAddress().
        // Le PC modifie lui-même la géométrie : même traitement que depuis l'UI.
        if (dm == 25)
            setGeometry(value, stackerCount());
        else if (dm == 29)
            setGeometry(levelsPerStacker(), value);
        else
            m_dm[dm] = value;

        // Commandes courtes (manuel §1.3.4) : plaques numérotées de 1 à DM25 × DM29
        // WR DM10 n → short import (+) ou export (-) ; WR DM15 n → short export
        if ((dm == 10 && value != 0) || (dm == 15 && value > 0)) {
            const bool isImport = (dm == 10 && value > 0);
            const int  n        = qAbs(value);
            int slot = 0, level = 0;
            if (!addressFromPlateNumber(n, slot, level))
                setError(12, QString("commande courte refusée : plaque %1 hors capacité (1..%2)")
                                 .arg(n).arg(levelsPerStacker() * stackerCount()));
            else if (isImport)
                beginImport(slot, level, QString("Short Import plaque %1 (hotel=%2 nest=%3)")
                                             .arg(n).arg(slot).arg(level));
            else
                beginExport(slot, level, QString("Short Export plaque %1 (hotel=%2 nest=%3)")
                                             .arg(n).arg(slot).arg(level));
        }

        // Synchroniser les valeurs "actual" ≈ "set" pour la simulation
        static const QMap<int,int> setToActual = {
            {890,982},{893,983},{894,984},{895,985}
        };
        if (setToActual.contains(dm))
            m_dm[setToActual[dm]] = value;

        return "OK";
    }

    return "E1";   // commande inconnue
}

// ─────────────────────────────────────────────────────────────────────────────
//  Simulation d'opérations mécaniques (ready-bit à 0 pendant la durée)
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::startOperation(int durationMs, const QString &opName,
                                    OpKind kind, int slot, int level)
{
    m_flags[1915] = 0;   // busy
    m_currentOp   = opName;
    m_opKind      = kind;
    m_opSlot      = slot;
    m_opLevel     = level;
    emit logMessage(QString("[SIM] Début : %1 (%2 ms)").arg(opName).arg(durationMs));
    emit stateChanged();
    m_opTimer->start(durationMs);
}

void StorexImulator::onOperationFinished()
{
    m_flags[1915] = 1;   // ready
    m_flags[1914] = 1;   // plate-ready flag (section 1.3.1)

    applyOperation();    // inventaire, pelle (1812), station de transfert (1813)

    emit logMessage(QString("[SIM] Fin : %1 → Ready").arg(m_currentOp));
    m_currentOp.clear();
    emit stateChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Injection manuelle d'erreur depuis l'UI
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::injectError(int dm200code)
{
    setError(dm200code, "injectée à la main depuis le simulateur");
}

// Erreur de handling : drapeau 1814 à 1, Ready-Bit bloqué à 0 jusqu'à ST 1900
void StorexImulator::setError(int code, const QString &reason)
{
    m_opTimer->stop();
    m_opKind      = OpNone;     // l'opération en cours n'aboutit pas
    m_flags[1814] = 1;   // error flag
    m_flags[1915] = 0;   // not ready (reste bloqué jusqu'à ST 1900)
    m_dm[200]     = code;
    // La cause est écrite en clair : le code seul ne suffit pas toujours
    // (ex. code 1 utilisé ici pour « emplacement occupé », faute de code dédié)
    QString msg = QString("[SIM] Erreur : DM200 = %1").arg(code, 5, 10, QChar('0'));
    if (!reason.isEmpty())
        msg += QString(" – ") + reason;
    emit logMessage(msg, true);
    emit stateChanged();
}

// Vérifie DM0 (cassette) et DM5 (niveau) par rapport à la géométrie simulée.
// Hors plage : erreur 11 (Stacker Slot Error) ou 12 (Remote Access Level Error).
bool StorexImulator::checkStackerAddress()
{
    const int slot  = m_dm.value(0, 0);
    const int level = m_dm.value(5, 0);
    if (slot < 1 || slot > stackerCount()) {
        setError(11, QString("hotel %1 hors géométrie (1..%2)").arg(slot).arg(stackerCount()));
        return false;
    }
    if (level < 1 || level > levelsPerStacker()) {
        setError(12, QString("nest %1 hors géométrie (1..%2)").arg(level).arg(levelsPerStacker()));
        return false;
    }
    return true;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Inventaire : départ et fin des mouvements de plaque
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::beginImport(int slot, int level, const QString &opName)
{
    if (m_flags[1812] == 1) {
        setError(15, "Import refusé : une plaque est déjà sur la pelle");
        return;
    }
    // Ranger une plaque dans un emplacement occupé est une erreur interne
    // (manuel §1.4), sans code dédié : code 1, General Handling Error.
    if (m_flags[1813] == 1 && isOccupied(slot, level)) {
        setError(1, QString("Import refusé : hotel %1 / nest %2 déjà occupé")
                        .arg(slot).arg(level));
        return;
    }
    startOperation(DUR_IMPORT, opName, OpImport, slot, level);
}

void StorexImulator::beginExport(int slot, int level, const QString &opName)
{
    if (m_flags[1812] == 1) {
        setError(15, "Export refusé : une plaque est déjà sur la pelle");
        return;
    }
    if (m_flags[1813] == 1) {            // manuel §1.4, erreur 13
        setError(13, "Export refusé : station de transfert déjà occupée");
        return;
    }
    startOperation(DUR_EXPORT, opName, OpExport, slot, level);
}

// Effet de l'opération terminée. Un mouvement sur un emplacement vide (ou une
// station vide) se déroule normalement mais ne déplace rien, comme sur la
// machine : c'est au PC de le constater avec les capteurs.
void StorexImulator::applyOperation()
{
    const int  key     = posKey(m_opSlot, m_opLevel);
    const OpKind kind  = m_opKind;
    m_opKind = OpNone;

    switch (kind) {
    case OpImport:
        if (m_flags[1813] == 1 && !m_occupied.contains(key)) {
            m_occupied.insert(key);
            m_flags[1813] = 0;
            emit inventoryChanged();
        } else {
            emit logMessage("[SIM] Import : station de transfert vide, aucune plaque rangée", true);
        }
        break;
    case OpExport:
        if (m_occupied.remove(key)) {
            m_flags[1813] = 1;
            emit inventoryChanged();
        } else {
            emit logMessage("[SIM] Export : emplacement vide, aucune plaque sortie", true);
        }
        break;
    case OpPick:
        if (m_occupied.remove(key)) {
            m_flags[1812] = 1;
            emit inventoryChanged();
        } else {
            emit logMessage("[SIM] Pick : emplacement vide, la pelle reste vide", true);
        }
        break;
    case OpPlace:
        m_occupied.insert(key);
        m_flags[1812] = 0;
        emit inventoryChanged();
        break;
    case OpSet:
        m_flags[1812] = 0;
        m_flags[1813] = 1;
        break;
    case OpGet:
        if (m_flags[1813] == 1) {
            m_flags[1813] = 0;
            m_flags[1812] = 1;
        } else {
            emit logMessage("[SIM] Get : station de transfert vide, la pelle reste vide", true);
        }
        break;
    case OpNone:
        break;
    }
}

// Numéro de plaque des commandes courtes → cassette / niveau (manuel §1.3.4).
// Mode vertical par défaut ; horizontal si le flag 1604 a été remis à 0.
bool StorexImulator::addressFromPlateNumber(int n, int &slot, int &level) const
{
    const int levels   = levelsPerStacker();
    const int stackers = stackerCount();
    if (n < 1 || n > levels * stackers)
        return false;
    if (m_flags.value(1604, 1) == 1) {
        slot  = (n - 1) / levels + 1;
        level = (n - 1) % levels + 1;
    } else {
        level = (n - 1) / stackers + 1;
        slot  = (n - 1) % stackers + 1;
    }
    return true;
}

bool StorexImulator::isOccupied(int slot, int level) const
{
    return m_occupied.contains(posKey(slot, level));
}

void StorexImulator::setOccupied(int slot, int level, bool occupied)
{
    if (slot < 1 || slot > stackerCount() || level < 1 || level > levelsPerStacker())
        return;
    if (occupied) m_occupied.insert(posKey(slot, level));
    else          m_occupied.remove(posKey(slot, level));
    emit logMessage(QString("[SIM] Inventaire : hotel %1 / nest %2 %3 à la main")
                        .arg(slot).arg(level).arg(occupied ? "rempli" : "vidé"));
    emit inventoryChanged();
}

void StorexImulator::fillAll(bool occupied)
{
    m_occupied.clear();
    if (occupied) {
        for (int slot = 1; slot <= stackerCount(); ++slot)
            for (int level = 1; level <= levelsPerStacker(); ++level)
                m_occupied.insert(posKey(slot, level));
    }
    emit logMessage(QString("[SIM] Inventaire : %1").arg(occupied ? "toutes les positions remplies"
                                                                 : "toutes les positions vidées"));
    emit inventoryChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Géométrie et station de transfert (pilotées depuis l'UI)
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::setGeometry(int levelsPerStacker, int stackerCount)
{
    const int oldLevels   = m_dm.value(25, 0);
    const int oldStackers = m_dm.value(29, 0);
    m_dm[25] = qMax(1, levelsPerStacker);
    m_dm[29] = qMax(1, stackerCount);
    emit logMessage(QString("[SIM] Géométrie : %1 hotels × %2 nests = %3 positions (DM29 / DM25)")
                        .arg(m_dm[29]).arg(m_dm[25]).arg(m_dm[29] * m_dm[25]));

    // Géométrie modifiée : l'inventaire repart plein. Inchangée : on le garde.
    if (m_dm[25] != oldLevels || m_dm[29] != oldStackers)
        fillAll(true);
    else
        emit inventoryChanged();
    emit stateChanged();
}

void StorexImulator::setXferPlate(bool present)
{
    m_flags[1813] = present ? 1 : 0;
    emit logMessage(QString("[SIM] Station de transfert : plaque %1 à la main")
                        .arg(present ? "posée" : "retirée"));
    emit stateChanged();
}

void StorexImulator::setReady(bool r)
{
    m_flags[1915] = r ? 1 : 0;
    emit stateChanged();
}
