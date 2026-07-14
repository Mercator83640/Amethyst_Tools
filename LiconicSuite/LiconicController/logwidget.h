#ifndef LOGWIDGET_H
#define LOGWIDGET_H

#include <QTextEdit>
#include <QDateTime>

// Widget d'affichage du journal RS-232 avec horodatage et couleurs
class LogWidget : public QTextEdit
{
    Q_OBJECT
public:
    explicit LogWidget(QWidget *parent = nullptr);

public slots:
    void appendLog(const QString &msg, bool isError = false);
    void clear();
};

#endif // LOGWIDGET_H
