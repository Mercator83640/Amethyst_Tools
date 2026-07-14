#ifndef LICONICCOMM_H
#define LICONICCOMM_H

#include <QObject>
#include <QSerialPort>
#include <QTimer>
#include <QString>

// ─────────────────────────────────────────────────────────────
//  LiconicComm  –  couche RS-232 pour StoreX (protocole V073)
//
//  RS-232 : 9600 / 8 / Even / 1 stop / Full-duplex
//  Délimiteur PC → CR (0x0D)
//  Délimiteur StoreX → CR,LF (0x0D,0x0A)
// ─────────────────────────────────────────────────────────────
class LiconicComm : public QObject
{
    Q_OBJECT

public:
    // Codes d'erreur PLC (section 1.2.4)
    enum PlcError {
        NoError     = -1,
        RelayError  = 0,   // E0
        CommandError= 1,   // E1
        ProgramError= 2,   // E2
        HardwareError=3,   // E3
        WriteProtected=4,  // E4
        BaseUnitError=5    // E5
    };

    explicit LiconicComm(QObject *parent = nullptr);
    ~LiconicComm();

    // Connexion / déconnexion
    bool    open(const QString &portName);
    void    close();
    bool    isOpen() const;
    QString portName() const;

    // Communication haut niveau
    bool    openComm();           // CR → CC
    bool    closeComm();          // CQ → CF

    // Lecture du Ready-Bit (1915) – retourne true si prêt
    bool    isReady();
    bool    waitReady(int timeoutMs = 15000);

    // Commandes de base (section 1.3.1)
    bool    reset();                              // ST 1900
    bool    activateHandling();                   // ST 1801
    bool    deactivateHandling();                 // RS 1801
    bool    readHandlingStatus(int &val);         // RD 1801

    bool    setStackerSlot(int m);                // WR DM0 m
    bool    setLevel(int n);                      // WR DM5 n
    bool    setStepPitch(int p);                  // WR DM23 p

    bool    openGate();                           // ST 1901
    bool    closeGate();                          // ST 1902
    bool    terminateAccess();                    // ST 1903
    bool    importPlate();                        // ST 1904
    bool    exportPlate();                        // ST 1905
    bool    setPlateToXfer();                     // ST 1906
    bool    getPlateFromXfer();                   // ST 1907
    bool    pickFromStacker();                    // ST 1908
    bool    placeToStacker();                     // ST 1909
    bool    positionForBCR();                     // ST 1910
    bool    activateShovelSensor();               // ST 1911

    bool    activateShaker();                     // ST 1913
    bool    stopShaker();                         // RS 1913
    bool    readShovelSensor(int &val);           // RD 1812
    bool    readXferSensor(int &val);             // RD 1813
    bool    readSwapPosition(int &val);           // RD 1912

    // Température / CO2 / Humidité / N2
    bool    readActualTemp(double &degC);         // RD DM982  (1/10°C)
    bool    readSetTemp(double &degC);            // RD DM890
    bool    setOperationTemp(double degC);        // WR DM890

    bool    readActualHumidity(double &rh);       // RD DM983  (1/10%)
    bool    readSetHumidity(double &rh);          // RD DM893
    bool    setOperationHumidity(double rh);      // WR DM893

    bool    readActualCO2(double &pct);           // RD DM984  (1/100%)
    bool    readSetCO2(double &pct);              // RD DM894
    bool    setOperationCO2(double pct);          // WR DM894

    bool    readActualN2(double &pct);            // RD DM985
    bool    readSetN2(double &pct);               // RD DM895
    bool    setOperationN2(double pct);           // WR DM895

    // Commandes courtes (section 1.3.4)
    bool    importPlateShort(int n);              // WR DM10 n
    bool    exportPlateShort(int n);              // WR DM15 n

    // Erreurs (section 1.4)
    bool    readErrorFlag(int &val);              // RD 1814
    bool    readErrorCode(int &code);             // RD DM200
    bool    readPlateReadyFlag(int &val);         // RD 1914

    // Accès générique DM
    bool    writeDM(int dm, int value);
    bool    readDM(int dm, int &value);
    bool    readFlag(int flag, int &value);
    bool    setFlag(int flag);
    bool    resetFlag(int flag);

    QString lastRawResponse() const { return m_lastResponse; }
    QString lastError()       const { return m_lastError; }

signals:
    void    logMessage(const QString &msg, bool isError = false);
    void    readyChanged(bool ready);
    void    errorOccurred(const QString &msg);

private:
    // Envoi / réception brute
    QString sendCommand(const QString &cmd, int timeoutMs = 2000);
    bool    checkOK(const QString &response);
    bool    checkCC(const QString &response);
    int     parseIntResponse(const QString &response, bool *ok = nullptr);

    QSerialPort *m_serial;
    QString      m_lastResponse;
    QString      m_lastError;
    bool         m_commOpen;
};

#endif // LICONICCOMM_H
