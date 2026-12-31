#pragma once
// The sign-in page: "Who is measuring?", the last user, a search box over the user list, Start and New user…,
// and Admin… (the administrator's password). Users need no password.
#include "core/users.h"

#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

class LoginPage : public QWidget {
    Q_OBJECT
public:
    explicit LoginPage(QWidget* parent = nullptr);
    void reload(const QString& dataRoot, const QString& instrument);   // the list, the last user and their notes
    void setInstrument(const QString& instrument);   // only the instrument's name in the line above the list (nothing typed is lost)
    bool eventFilter(QObject* o, QEvent* e) override;

    bool fromOutside() const { return m_fromOutside; }   // the dialog of this sign-in was used by a command from outside

signals:
    void signIn(const ir::User& user, bool admin);

private:
    bool m_fromOutside = false;
    void filter();
    void showLast(const QString& instrument);   // the line with the instrument, the last user and their notes
    void start();
    void newUser();
    void adminLogin();
    QString m_root;
    ir::UserStore m_store{QString()};
    QLabel *m_last = nullptr, *m_notes = nullptr;
    QLineEdit* m_search = nullptr;
    QListWidget* m_list = nullptr;
    QPushButton* m_start = nullptr;
};
