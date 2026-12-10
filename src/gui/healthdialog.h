#pragma once
// Diagnostics: the bench's health (Session state "health"), one tab per part with its state, the values the bench
// reports and what to do. Opened from the status dot in the top bar; Check again reads the bench's report again.
#include <QColor>
#include <QDialog>
#include <QJsonObject>

class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
namespace ir { class Session; }

QColor healthColor(const QString& level);   // grey, green, yellow, red in the current theme
QString healthWord(const QString& level);   // "Not connected", "OK", "Warning", "Fault"

class HealthDialog : public QDialog {
    Q_OBJECT
public:
    HealthDialog(ir::Session* session, QWidget* parent = nullptr);
    void refresh();
    void showError(const QString& e);   // empty: hide

private slots:
    void send();

private:
    ir::Session* m_session;
    QJsonObject m_shown;
    QLabel *m_dot = nullptr, *m_summary = nullptr, *m_checked = nullptr, *m_empty = nullptr, *m_error = nullptr;
    QTabWidget* m_tabs = nullptr;
    QPushButton* m_check = nullptr;
    // the administrator's command line (HTTP benches): one command, the bench's answer below, this connection's log
    QFrame* m_cmdBox = nullptr;
    QLineEdit* m_cmdEdit = nullptr;
    QPushButton* m_send = nullptr;
    QPlainTextEdit* m_cmdLog = nullptr;
    int m_logShown = -1;
};
