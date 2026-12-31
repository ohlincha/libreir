#pragma once
// Everything the window can do, as commands: LibreIRCLI --remote COMMAND [arguments].
// Every control and menu entry has its command in the property "command": the part of the window and its caption
// ("panel.measure", "file.save-as"), given once and kept when the caption changes (Connect/Disconnect). A few general commands
// (window, page, answer, picture, ...) come on top; the session's own commands (state, measure, ...) stay as they are.
//
// The rules of the session hold for the window's controls as well. On a real spectrometer nothing is done for someone who was
// signed in from outside, and the question before the automatic sign-out is only answered at the window (with the simulator
// also from outside; who stays signed in that way counts as signed in from outside). GUI thread only.
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <functional>

class QAction;
class QTimer;
class QWidget;


class MainWindow;

class WindowCommands : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(const QJsonObject&)>;
    explicit WindowCommands(MainWindow* w);

    void bind();                                        // names the controls that have no command yet
    void run(const QJsonObject& request, const Reply& reply);   // {"command", "args": [...], "cwd"}; replies once, perhaps later
    QStringList names();                                // general commands and those of all controls there are now
    QStringList uncovered();                            // controls without a usable command
    static bool isGeneral(const QString& command);      // window, page, answer, ... or a name with a dot
    bool isOwn(const QEvent* e) const { return e == m_own; }   // a key pressed for a command: nobody is at the window
    bool running() const { return m_running; }          // a command is at work (or its question is open)

private:
    QList<QObject*> controls();
    QObject* find(const QString& name);
    QJsonObject describe(QObject* o) const;
    QJsonObject state();
    QString refusal(QObject* o) const;                  // why the control cannot be used now
    void show(QWidget* w);                              // its page and tab to the front
    QJsonObject use(QObject* o, QStringList args, std::function<void()>* later);
    QJsonObject answer(const QString& a);               // to the open question; {} : answered
    QJsonObject question() const;
    void begin(std::function<void()> f);
    void watch();
    void finish(QJsonObject o);
    QString path(const QString& p) const;

    MainWindow* m_w;
    QString m_cwd, m_name;
    QStringList m_answers;
    bool m_replace = false, m_running = false, m_messageBad = false;
    QStringList m_messages;
    QPointer<QObject> m_answered;                       // a dialog that is closing
    Reply m_reply;
    QTimer* m_timer;
    bool onlyAtTheWindow(const QWidget* w) const;       // the question before the automatic sign-out, except with the simulator
    QJsonObject firstPassword(const QObject* o) const;  // {}, or why not: it is set at the window only
    void usedFromOutside(QWidget* w);
    const QEvent* m_own = nullptr;
    QPointer<QWidget> m_in;                             // the dialog that was open when the command came
};

