#include "liconiccomm.h"
#include <QSerialPortInfo>
#include <QThread>
#include <QElapsedTimer>
#include <QDebug>
#include <QRegularExpression>

// ─── Constantes protocole ─────────────────────────────────────
static const char CR = '\r';          // 0x0D – délimiteur PC→StoreX
static const QString LF_STR = "\r\n"; // délimiteur StoreX→PC

// Attente de silence pour récupérer une réponse en retard lors d'une
// resynchronisation (une réponse arrive en quelques ms à 9600 bauds).
static const int RESYNC_QUIET_MS = 300;

// Octets reçus rendus lisibles dans le journal
static QString printable(const QByteArray &b)
{
    QString s = QString::fromLatin1(b);
    s.replace("\r", "<CR>");
    s.replace("\n", "<LF>");
    return s;
}

LiconicComm::LiconicComm(QObject *parent)
    : QObject(parent)
    , m_serial(new QSerialPort(this))
    , m_commOpen(false)
{
    // Configuration RS-232 (section 1.1)
    m_serial->setBaudRate(QSerialPort::Baud9600);
    m_serial->setDataBits(QSerialPort::Data8);
    m_serial->setParity(QSerialPort::EvenParity);
    m_serial->setStopBits(QSerialPort::OneStop);
    m_serial->setFlowControl(QSerialPort::NoFlowControl);
}

LiconicComm::~LiconicComm()
{
    close();
}

// ─── Connexion physique ───────────────────────────────────────
bool LiconicComm::open(const QString &portName)
{
    if (m_serial->isOpen())
        m_serial->close();

    m_serial->setPortName(portName);
    if (!m_serial->open(QIODevice::ReadWrite)) {
        m_lastError = tr("Impossible d'ouvrir %1 : %2")
                          .arg(portName, m_serial->errorString());
        emit logMessage(m_lastError, true);
        return false;
    }
    emit logMessage(QString("Port %1 ouvert (9600/8/E/1)").arg(portName));
    m_commOpen = false;
    return true;
}

void LiconicComm::close()
{
    if (m_commOpen)
        closeComm();
    if (m_serial->isOpen())
        m_serial->close();
    m_commOpen = false;
}

bool LiconicComm::isOpen() const   { return m_serial->isOpen(); }
QString LiconicComm::portName() const { return m_serial->portName(); }

// ─── Primitives RS-232 ────────────────────────────────────────
QString LiconicComm::sendCommand(const QString &cmd, int timeoutMs)
{
    if (!m_serial->isOpen()) {
        m_lastError = "Port non ouvert";
        emit logMessage(m_lastError, true);
        return QString();
    }

    // Vider la réception : une réponse arrivée en retard serait sinon prise
    // pour la réponse à cette commande, et tout le dialogue serait décalé.
    // readAll() seul ne suffit pas : sans boucle d'événements, les octets
    // restent dans le tampon du pilote tant qu'on n'appelle pas waitForReadyRead.
    drainInput(0);

    // Envoi : commande + CR (section 1.2.2)
    QByteArray tx = cmd.toLatin1() + CR;
    emit logMessage(QString("TX: %1").arg(cmd));
    m_serial->write(tx);
    if (!m_serial->waitForBytesWritten(500)) {
        m_lastError = "Timeout écriture";
        emit logMessage(m_lastError, true);
        return QString();
    }

    // Réception jusqu'à LF (délimiteur StoreX)
    QByteArray rx;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        if (m_serial->waitForReadyRead(100)) {
            rx += m_serial->readAll();
            if (rx.contains('\n'))
                break;
        }
    }

    // Une seule ligne = une seule réponse. Ce qui suit ne répond pas à cette
    // commande : on le signale et on le jette.
    const int nl = rx.indexOf('\n');
    const QByteArray line  = (nl >= 0) ? rx.left(nl) : rx;
    const QByteArray extra = (nl >= 0) ? rx.mid(nl + 1) : QByteArray();

    // Nettoyer CR/LF de fin
    QString resp = QString::fromLatin1(line).trimmed();
    m_lastResponse = resp;
    if (nl < 0) {
        m_lastError = QString("Pas de réponse complète à « %1 »").arg(cmd);
        emit logMessage(QString("RX: %1  (%2)").arg(resp, m_lastError), true);
    } else {
        emit logMessage(QString("RX: %1").arg(resp));
    }
    if (!extra.trimmed().isEmpty())
        emit logMessage(QString("RX en trop ignoré : %1").arg(printable(extra)), true);

    // Détecter erreurs PLC (E0..E5)
    if (isPlcError(resp)) {
        m_lastError = QString("Erreur PLC : %1").arg(resp);
        emit logMessage(m_lastError, true);
    }

    return resp;
}

// Lit et jette ce qui attend en réception (voir sendCommand).
QByteArray LiconicComm::drainInput(int quietMs)
{
    QByteArray junk = m_serial->readAll();
    while (m_serial->waitForReadyRead(quietMs))
        junk += m_serial->readAll();
    if (!junk.isEmpty())
        emit logMessage(QString("RX hors séquence ignoré : %1").arg(printable(junk)), true);
    return junk;
}

bool LiconicComm::isPlcError(const QString &r)
{
    return r.length() == 2 && r.at(0) == 'E' && r.at(1).isDigit();
}

bool LiconicComm::checkOK(const QString &r)
{
    if (r == "OK")
        return true;

    // Réponse d'un autre type (nombre, CC, CF…) : elle appartient à une autre
    // commande, le dialogue est décalé. On ne renvoie PAS la commande (elle a
    // pu déclencher un mouvement) : on resynchronise seulement.
    if (!r.isEmpty() && !isPlcError(r)) {
        m_lastError = QString("Réponse « %1 » au lieu de OK : dialogue décalé, resynchronisation").arg(r);
        emit logMessage(m_lastError, true);
        drainInput(RESYNC_QUIET_MS);
    }
    return false;
}

bool LiconicComm::checkCC(const QString &r)
{
    return r == "CC";
}

int LiconicComm::parseIntResponse(const QString &r, bool *ok)
{
    return r.toInt(ok);
}

// ─── Ouverture / fermeture communication (section 1.2.3) ──────
bool LiconicComm::openComm()
{
    // Restes d'une session précédente (ex. CQ envoyé alors que l'autre côté
    // n'écoutait pas) : on les jette avant de commencer.
    drainInput(RESYNC_QUIET_MS);

    // Jusqu'à 3 tentatives
    for (int i = 0; i < 3; ++i) {
        QString r = sendCommand("CR");
        if (checkCC(r)) {
            // Une seconde réponse peut encore arriver (CC d'un essai précédent,
            // ou CF d'un CQ en attente) : on la récupère maintenant, sinon elle
            // serait prise pour la réponse à la première lecture (RD DM25).
            drainInput(RESYNC_QUIET_MS);
            m_commOpen = true;
            emit logMessage("Communication ouverte (CC reçu)");
            return true;
        }
        emit logMessage(QString("Ouverture : réponse « %1 » au lieu de CC, nouvel essai").arg(r), true);
        // Attendre et jeter la réponse qui suit (le CC de ce CR, en retard)
        drainInput(RESYNC_QUIET_MS);
    }
    m_lastError = "Impossible d'ouvrir la communication (pas de CC)";
    emit logMessage(m_lastError, true);
    return false;
}

bool LiconicComm::closeComm()
{
    QString r = sendCommand("CQ");
    bool ok = (r == "CF");
    if (ok) {
        m_commOpen = false;
        emit logMessage("Communication fermée (CF reçu)");
    } else {
        emit logMessage("Fermeture comm : réponse inattendue : " + r, true);
    }
    return ok;
}

// ─── Ready polling (section 1.2.5) ───────────────────────────
bool LiconicComm::isReady()
{
    int val = 0;
    readFlag(1915, val);
    return (val == 1);
}

bool LiconicComm::waitReady(int timeoutMs)
{
    // Attendre au moins 200 ms après une commande avant le premier poll
    QThread::msleep(200);
    QElapsedTimer timer;
    timer.start();
    QElapsedTimer errTimer;     // cadence de lecture du drapeau d'erreur
    while (timer.elapsed() < timeoutMs) {
        if (isReady()) {
            emit readyChanged(true);
            return true;
        }

        // Sur une erreur de handling le Ready-Bit ne repasse pas à 1
        // (section 1.4) : on lit le drapeau d'erreur environ une fois par
        // seconde pour ne pas attendre inutilement la fin du délai.
        if (!errTimer.isValid() || errTimer.elapsed() >= 1000) {
            errTimer.start();
            int err = 0;
            if (readErrorFlag(err) && err == 1) {
                emit readyChanged(false);
                m_lastError = "Erreur handling signalée (RD 1814 = 1) – voir DM200";
                emit logMessage(m_lastError, true);
                return false;
            }
        }
        QThread::msleep(150);   // poll toutes les 150 ms (entre 100 et 200 ms)
    }
    emit readyChanged(false);
    m_lastError = "Timeout : le système ne répond pas (RD 1915 ≠ 1)";
    emit logMessage(m_lastError, true);
    return false;
}

// ─── Commandes de base ────────────────────────────────────────
bool LiconicComm::reset()                { return checkOK(sendCommand("ST 1900")); }
bool LiconicComm::activateHandling()     { return checkOK(sendCommand("ST 1801")); }
bool LiconicComm::deactivateHandling()   { return checkOK(sendCommand("RS 1801")); }
bool LiconicComm::openGate()             { return checkOK(sendCommand("ST 1901")); }
bool LiconicComm::closeGate()            { return checkOK(sendCommand("ST 1902")); }
bool LiconicComm::terminateAccess()      { return checkOK(sendCommand("ST 1903")); }
bool LiconicComm::importPlate()          { return checkOK(sendCommand("ST 1904")); }
bool LiconicComm::exportPlate()          { return checkOK(sendCommand("ST 1905")); }
bool LiconicComm::setPlateToXfer()       { return checkOK(sendCommand("ST 1906")); }
bool LiconicComm::getPlateFromXfer()     { return checkOK(sendCommand("ST 1907")); }
bool LiconicComm::pickFromStacker()      { return checkOK(sendCommand("ST 1908")); }
bool LiconicComm::placeToStacker()       { return checkOK(sendCommand("ST 1909")); }
bool LiconicComm::positionForBCR()       { return checkOK(sendCommand("ST 1910")); }
bool LiconicComm::activateShovelSensor() { return checkOK(sendCommand("ST 1911")); }
bool LiconicComm::activateShaker()       { return checkOK(sendCommand("ST 1913")); }
bool LiconicComm::stopShaker()           { return checkOK(sendCommand("RS 1913")); }

bool LiconicComm::readHandlingStatus(int &val) { return readFlag(1801, val); }
bool LiconicComm::readShovelSensor(int &val)   { return readFlag(1812, val); }
bool LiconicComm::readXferSensor(int &val)     { return readFlag(1813, val); }
bool LiconicComm::readSwapPosition(int &val)   { return readFlag(1912, val); }
bool LiconicComm::readErrorFlag(int &val)      { return readFlag(1814, val); }
bool LiconicComm::readPlateReadyFlag(int &val) { return readFlag(1914, val); }

bool LiconicComm::setStackerSlot(int m)   { return writeDM(0, m); }
bool LiconicComm::setLevel(int n)         { return writeDM(5, n); }
bool LiconicComm::setStepPitch(int p)     { return writeDM(23, p); }

// ─── Géométrie et adressage ──────────────────────────────────
bool LiconicComm::readMaxLevels(int &levels)      { return readDM(25, levels); }
bool LiconicComm::readStackerCount(int &stackers) { return readDM(29, stackers); }

bool LiconicComm::addressFromIndex(int n, int levelsPerStacker, int stackerCount,
                                   int &slot, int &level)
{
    if (levelsPerStacker <= 0 || stackerCount <= 0)
        return false;
    if (n < 1 || n > levelsPerStacker * stackerCount)
        return false;
    slot  = (n - 1) / levelsPerStacker + 1;   // -> WR DM0
    level = (n - 1) % levelsPerStacker + 1;   // -> WR DM5
    return true;
}

int LiconicComm::indexFromAddress(int slot, int level, int levelsPerStacker)
{
    return (slot - 1) * levelsPerStacker + level;
}

// ─── Température ─────────────────────────────────────────────
bool LiconicComm::readActualTemp(double &degC)
{
    int raw; bool ok = readDM(982, raw);
    if (ok) degC = raw / 10.0;
    return ok;
}
bool LiconicComm::readSetTemp(double &degC)
{
    int raw; bool ok = readDM(890, raw);
    if (ok) degC = raw / 10.0;
    return ok;
}
bool LiconicComm::setOperationTemp(double degC)
{
    return writeDM(890, qRound(degC * 10));
}

// ─── Humidité ────────────────────────────────────────────────
bool LiconicComm::readActualHumidity(double &rh)
{
    int raw; bool ok = readDM(983, raw);
    if (ok) rh = raw / 10.0;
    return ok;
}
bool LiconicComm::readSetHumidity(double &rh)
{
    int raw; bool ok = readDM(893, raw);
    if (ok) rh = raw / 10.0;
    return ok;
}
bool LiconicComm::setOperationHumidity(double rh)
{
    return writeDM(893, qRound(rh * 10));
}

// ─── CO2 ─────────────────────────────────────────────────────
bool LiconicComm::readActualCO2(double &pct)
{
    int raw; bool ok = readDM(984, raw);
    if (ok) pct = raw / 100.0;
    return ok;
}
bool LiconicComm::readSetCO2(double &pct)
{
    int raw; bool ok = readDM(894, raw);
    if (ok) pct = raw / 100.0;
    return ok;
}
bool LiconicComm::setOperationCO2(double pct)
{
    return writeDM(894, qRound(pct * 100));
}

// ─── N2 ──────────────────────────────────────────────────────
bool LiconicComm::readActualN2(double &pct)
{
    int raw; bool ok = readDM(985, raw);
    if (ok) pct = raw / 100.0;
    return ok;
}
bool LiconicComm::readSetN2(double &pct)
{
    int raw; bool ok = readDM(895, raw);
    if (ok) pct = raw / 100.0;
    return ok;
}
bool LiconicComm::setOperationN2(double pct)
{
    return writeDM(895, qRound(pct * 100));
}

// ─── Commandes courtes ────────────────────────────────────────
bool LiconicComm::importPlateShort(int n)
{
    return checkOK(sendCommand(QString("WR DM10 %1").arg(n)));
}
bool LiconicComm::exportPlateShort(int n)
{
    return checkOK(sendCommand(QString("WR DM15 %1").arg(n)));
}

// ─── Erreurs ─────────────────────────────────────────────────
bool LiconicComm::readErrorCode(int &code)
{
    return readDM(200, code);
}

// Libellé du code d'erreur handling lu dans DM200 (section 1.4)
QString LiconicComm::handlingErrorText(int code)
{
    switch (code) {
    case 0:   return "aucune erreur";
    case 1:   return "erreur générale de handling (mouvement non terminé à temps)";
    case 7:   return "porte : ouverture impossible ou trop lente";
    case 8:   return "porte : fermeture impossible ou trop lente";
    case 9:   return "lift : nest demandé non atteint ou lift immobile";
    case 10:  return "accès utilisateur non autorisé (rotation manuelle du carrousel)";
    case 11:  return "hotel (slot) inaccessible";
    case 12:  return "nest demandé non défini";
    case 13:  return "export alors qu'une plaque est sur la station de transfert";
    case 14:  return "lift : initialisation impossible";
    case 15:  return "une plaque est déjà sur la pelle";
    case 16:  return "aucune plaque sur la pelle";
    case 17:  return "reprise (recovery) impossible";

    // 1xx : Import
    case 100: return "import – carrousel ou lift : position de transfert non atteinte";
    case 101: return "import – handler : rotation vers la station non atteinte";
    case 102: return "import – pelle : position extérieure à la station non atteinte";
    case 103: return "import – lift : position haute de prise à la station non atteinte";
    case 104: return "import – pelle : position intérieure à la station non atteinte";
    case 105: return "import – handler : rotation de retour non atteinte";
    case 106: return "import – lift : nest demandé non atteint";
    case 107: return "import – pelle : position avant dans l'hotel non atteinte";
    case 108: return "import – lift : niveau de dépose dans l'hotel non atteint";
    case 109: return "import – pelle : position intérieure après dépose non atteinte";
    case 110: return "import – lift : retour au niveau zéro impossible";
    case 111: return "import – lift : initialisation impossible après l'import";

    // 2xx : Export
    case 200: return "export – carrousel ou lift : hotel / nest demandé non atteint";
    case 201: return "export – pelle : position avant dans l'hotel non atteinte";
    case 202: return "export – lift : niveau de prise dans l'hotel non atteint";
    case 203: return "export – pelle : position intérieure après prise non atteinte";
    case 204: return "export – lift : niveau de transfert non atteint";
    case 205: return "export – handler : rotation vers la station non atteinte";
    case 206: return "export – pelle : position extérieure à la station non atteinte";
    case 207: return "export – lift : position basse de dépose à la station non atteinte";
    case 208: return "export – pelle : position intérieure à la station non atteinte";
    case 209: return "export – handler : rotation de retour non atteinte";
    case 210: return "export – lift : retour au niveau zéro impossible";
    case 211: return "export – lift : initialisation impossible après l'export";
    default:  break;
    }

    // 3xx..7xx : mêmes étapes, mais pendant une commande élémentaire
    const int sub = code % 100;
    QString family;
    switch (code / 100) {
    case 3: family = "ST 1906 (pelle -> station)";  break;
    case 4: family = "ST 1910 (position BCR)";      break;
    case 5: family = "ST 1909 (Place)";             break;
    case 6: family = "ST 1907 (station -> pelle)";  break;
    case 7: family = "ST 1908 (Pick)";              break;
    default: return "code inconnu (voir manuel V073, section 1.4)";
    }
    return QString("erreur pendant %1, étape %2 (voir manuel V073, section 1.4)")
               .arg(family)
               .arg(sub, 2, 10, QChar('0'));
}

// ─── Primitives DM / Flag ────────────────────────────────────
bool LiconicComm::writeDM(int dm, int value)
{
    return checkOK(sendCommand(QString("WR DM%1 %2").arg(dm).arg(value)));
}

bool LiconicComm::readDM(int dm, int &value)
{
    return readValue(QString("RD DM%1").arg(dm), value);
}

bool LiconicComm::readFlag(int flag, int &value)
{
    return readValue(QString("RD %1").arg(flag), value);
}

// Une lecture renvoie un nombre (5 caractères pour un DM, 0 / 1 pour un flag,
// §1.2.3 et §1.2.5). Tout autre texte (CC, CF, OK, vide) est la réponse d'une
// autre commande : on resynchronise et on relit une fois, ce qui est sans
// risque puisqu'une lecture ne déclenche rien.
bool LiconicComm::readValue(const QString &cmd, int &value)
{
    static const QRegularExpression numeric("^\\d{1,5}$");

    for (int attempt = 0; attempt < 2; ++attempt) {
        const QString r = sendCommand(cmd);
        if (numeric.match(r).hasMatch()) {
            value = r.toInt();
            return true;
        }
        if (isPlcError(r))
            break;                      // vraie réponse d'erreur, pas un décalage

        m_lastError = QString("Réponse inattendue à « %1 » : « %2 » – resynchronisation")
                          .arg(cmd, r);
        emit logMessage(m_lastError, true);
        drainInput(RESYNC_QUIET_MS);
    }
    value = 0;
    return false;
}

bool LiconicComm::setFlag(int flag)
{
    return checkOK(sendCommand(QString("ST %1").arg(flag)));
}

bool LiconicComm::resetFlag(int flag)
{
    return checkOK(sendCommand(QString("RS %1").arg(flag)));
}
