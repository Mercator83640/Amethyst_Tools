#include "liconiccomm.h"
#include <QSerialPortInfo>
#include <QThread>
#include <QElapsedTimer>
#include <QDebug>

// ─── Constantes protocole ─────────────────────────────────────
static const char CR = '\r';          // 0x0D – délimiteur PC→StoreX
static const QString LF_STR = "\r\n"; // délimiteur StoreX→PC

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

    // Vider le buffer en entrée
    m_serial->readAll();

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

    // Nettoyer CR/LF de fin
    QString resp = QString::fromLatin1(rx).trimmed();
    m_lastResponse = resp;
    emit logMessage(QString("RX: %1").arg(resp));

    // Détecter erreurs PLC (E0..E5)
    if (resp.startsWith('E') && resp.length() == 2) {
        m_lastError = QString("Erreur PLC : %1").arg(resp);
        emit logMessage(m_lastError, true);
    }

    return resp;
}

bool LiconicComm::checkOK(const QString &r)
{
    return r == "OK";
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
    // Jusqu'à 3 tentatives
    for (int i = 0; i < 3; ++i) {
        QString r = sendCommand("CR");
        if (checkCC(r)) {
            m_commOpen = true;
            emit logMessage("Communication ouverte (CC reçu)");
            return true;
        }
        QThread::msleep(200);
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
    while (timer.elapsed() < timeoutMs) {
        if (isReady()) {
            emit readyChanged(true);
            return true;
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

// ─── Primitives DM / Flag ────────────────────────────────────
bool LiconicComm::writeDM(int dm, int value)
{
    return checkOK(sendCommand(QString("WR DM%1 %2").arg(dm).arg(value)));
}

bool LiconicComm::readDM(int dm, int &value)
{
    QString r = sendCommand(QString("RD DM%1").arg(dm));
    bool ok;
    value = parseIntResponse(r, &ok);
    return ok;
}

bool LiconicComm::readFlag(int flag, int &value)
{
    QString r = sendCommand(QString("RD %1").arg(flag));
    bool ok;
    value = parseIntResponse(r, &ok);
    return ok;
}

bool LiconicComm::setFlag(int flag)
{
    return checkOK(sendCommand(QString("ST %1").arg(flag)));
}

bool LiconicComm::resetFlag(int flag)
{
    return checkOK(sendCommand(QString("RS %1").arg(flag)));
}
