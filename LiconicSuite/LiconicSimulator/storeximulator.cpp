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
    m_dm[25]  = 22;     // nb niveaux
    m_dm[26]  = 800;    // dz pick/place transfer
    m_dm[27]  = 200;    // BCR z-lift offset
    m_dm[28]  = 800;    // dz out-transfer
    m_dm[29]  = 2;      // nb stackers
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
    m_flags[1812] = 0;  // shovel plate sensor
    m_flags[1813] = 0;  // transfer station sensor
    m_flags[1814] = 0;  // error flag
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
            if (m_flags[1915] == 0) return "E0"; // occupé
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

        // Import
        if (flag == 1904) {
            if (!m_flags[1801]) return "E0";
            startOperation(DUR_IMPORT, QString("Import slot=%1 lvl=%2")
                               .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // Export
        if (flag == 1905) {
            if (!m_flags[1801]) return "E0";
            startOperation(DUR_EXPORT, QString("Export slot=%1 lvl=%2")
                               .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // Set plate to xfer
        if (flag == 1906) {
            startOperation(DUR_XFER, "Pose plaque sur station Xfer");
            return "OK";
        }
        // Get plate from xfer
        if (flag == 1907) {
            startOperation(DUR_XFER, "Prise plaque depuis station Xfer");
            return "OK";
        }
        // Pick from stacker
        if (flag == 1908) {
            startOperation(DUR_PICK, QString("Pick stacker slot=%1 lvl=%2")
                               .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // Place to stacker
        if (flag == 1909) {
            startOperation(DUR_PLACE, QString("Place stacker slot=%1 lvl=%2")
                               .arg(m_dm[0]).arg(m_dm[5]));
            return "OK";
        }
        // BCR position
        if (flag == 1910) {
            startOperation(DUR_BCR, "Positionnement BCR");
            return "OK";
        }
        // Shovel sensor activate
        if (flag == 1911) {
            m_flags[1812] = 1;  // capteur activé
            QTimer::singleShot(2000, this, [this](){
                m_flags[1812] = 0;
                emit stateChanged();
            });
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

        // Validation légère des plages
        if (dm == 0 && (value < 0 || value > 9))  return "E0"; // slot
        if (dm == 5 && (value < 0 || value > 200)) return "E0"; // level

        m_dm[dm] = value;

        // WR DM10 n → short import (+) ou export (-)
        if (dm == 10) {
            if (value > 0) {
                startOperation(DUR_IMPORT, QString("Short Import plaque %1").arg(value));
            } else if (value < 0) {
                startOperation(DUR_EXPORT, QString("Short Export plaque %1").arg(-value));
            }
        }
        // WR DM15 n → short export (unsigned)
        if (dm == 15 && value > 0) {
            startOperation(DUR_EXPORT, QString("Short Export (unsigned) plaque %1").arg(value));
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
void StorexImulator::startOperation(int durationMs, const QString &opName)
{
    m_flags[1915] = 0;   // busy
    m_currentOp   = opName;
    emit logMessage(QString("[SIM] Début : %1 (%2 ms)").arg(opName).arg(durationMs));
    emit stateChanged();
    m_opTimer->start(durationMs);
}

void StorexImulator::onOperationFinished()
{
    m_flags[1915] = 1;   // ready
    m_flags[1914] = 1;   // plate-ready flag (section 1.3.1)
    emit logMessage(QString("[SIM] Fin : %1 → Ready").arg(m_currentOp));
    m_currentOp.clear();
    emit stateChanged();
}

// ─────────────────────────────────────────────────────────────────────────────
//  Injection manuelle d'erreur depuis l'UI
// ─────────────────────────────────────────────────────────────────────────────
void StorexImulator::injectError(int dm200code)
{
    m_opTimer->stop();
    m_flags[1814] = 1;   // error flag
    m_flags[1915] = 0;   // not ready (reste bloqué jusqu'à ST 1900)
    m_dm[200]     = dm200code;
    emit logMessage(QString("[SIM] Erreur injectée : DM200 = %1").arg(dm200code, 5, 10, QChar('0')), true);
    emit stateChanged();
}

void StorexImulator::setReady(bool r)
{
    m_flags[1915] = r ? 1 : 0;
    emit stateChanged();
}
