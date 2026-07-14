#include "logwidget.h"
#include <QScrollBar>

LogWidget::LogWidget(QWidget *parent) : QTextEdit(parent)
{
    setReadOnly(true);
    setFont(QFont("Courier New", 9));
    document()->setMaximumBlockCount(2000);  // Limiter la mémoire
}

void LogWidget::appendLog(const QString &msg, bool isError)
{
    QString timestamp = QDateTime::currentDateTime().toString("hh:mm:ss.zzz");
    QString color = isError ? "#FF4444" : (msg.startsWith("TX:") ? "#00AAFF"
                                         : msg.startsWith("RX:") ? "#00CC66"
                                         : "#CCCCCC");
    QString html = QString("<span style='color:%1'>[%2] %3</span>")
                       .arg(color, timestamp, msg.toHtmlEscaped());
    append(html);
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
}

void LogWidget::clear()
{
    QTextEdit::clear();
}
