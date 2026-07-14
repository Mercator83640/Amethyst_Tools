#ifndef STOREXIMULATOR_H
#define STOREXIMULATOR_H

#include <QObject>
#include <QSerialPort>
#include <QTimer>
#include <QMap>
#include <QString>

// ─────────────────────────────────────────────────────────────────────────────
//  StorexImulator  –  simule un incubateur LiCONiC StoreX (protocole V073)
//
//  Comportement fidèle au document "Remote Operation V073" :
//    • Ouverture session : CR → CC
//    • Fermeture session : CQ → CF
//    • Erreurs PLC : E0..E5
//    • Ready-bit (flag 1915) : '1' au repos, '0' pendant une opération simulée
//    • Réponse délimitée CR,LF  (0x0D 0x0A)
//    • Commandes ST / RS / RD / WR DM
// ─────────────────────────────────────────────────────────────────────────────
class StorexImulator : public QObject
{
    Q_OBJECT

public:
    explicit StorexImulator(QObject *parent = nullptr);
    ~StorexImulator();

    bool    open(const QString &portName);
    void    close();
    bool    isOpen() const;

    // Accès direct à l'état interne (pour l'UI du simulateur)
    double  temperature() const  { return m_dm.value(982, 370)  / 10.0; }
    double  setTemp()     const  { return m_dm.value(890, 370)  / 10.0; }
    double  humidity()    const  { return m_dm.value(983, 500)  / 10.0; }
    double  setHum()      const  { return m_dm.value(893, 500)  / 10.0; }
    double  co2()         const  { return m_dm.value(984, 500)  / 100.0; }
    double  setCO2()      const  { return m_dm.value(894, 500)  / 100.0; }
    double  n2()          const  { return m_dm.value(985, 0)    / 100.0; }
    bool    isReady()     const  { return m_flags.value(1915, 1) == 1; }
    bool    commOpen()    const  { return m_commOpen; }
    int     errorCode()   const  { return m_dm.value(200, 0); }
    QString lastCommand() const  { return m_lastCmd; }
    QString lastResponse()const  { return m_lastResp; }
    int     dmValue(int dm) const{ return m_dm.value(dm, 0); }
    int     flagValue(int f)const{ return m_flags.value(f, 0); }

    // Injection manuelle d'erreur depuis l'UI
    void    injectError(int dm200code);
    void    setReady(bool r);

signals:
    void    commandReceived(const QString &cmd, const QString &response);
    void    stateChanged();
    void    logMessage(const QString &msg, bool isError = false);

private slots:
    void    onDataReady();
    void    onOperationFinished();

private:
    QString processCommand(const QString &cmd);
    void    sendResponse(const QString &resp);
    void    startOperation(int durationMs, const QString &opName);
    void    setError(int code);

    // Helpers de parsing
    bool    parseFlag(const QString &token, int &flag);
    bool    parseDM(const QString &token, int &dm);

    QSerialPort        *m_serial;
    QByteArray          m_rxBuf;
    bool                m_commOpen;

    // État interne du simulateur
    QMap<int,int>       m_dm;      // Data Memories
    QMap<int,int>       m_flags;   // Flags (relays)

    QString             m_lastCmd;
    QString             m_lastResp;
    QString             m_currentOp;

    QTimer             *m_opTimer;   // simule la durée d'une opération mécanique
};

#endif // STOREXIMULATOR_H
