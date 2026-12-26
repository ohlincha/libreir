#pragma once
// The instrument menu at the top left of the window: which spectrometer this computer works with, nothing else. Files open always
// (File > Open), the simulator is Help > Practice run. The last choice is selected again at the next start.
// Choosing never connects by itself: the program shows its Connect button for that.
// In a practice run the menu shows the spectrometer that is simulated and cannot be changed (the panel at the left does that).
#include <QAbstractItemView>
#include <QComboBox>
#include <QKeyEvent>
#include <QList>
#include <QPair>
#include <QString>
#include <QWheelEvent>

#include <functional>

class InstrumentMenu : public QComboBox {
public:
    explicit InstrumentMenu(const QList<QPair<QString, QString>> &instruments, QWidget *parent = nullptr) : QComboBox(parent) {
        setObjectName(QStringLiteral("instrumentMenu"));
        setAccessibleName(QStringLiteral("Instrument"));
        setToolTip(QStringLiteral("The spectrometer to connect to"));
        setSizeAdjustPolicy(QComboBox::AdjustToContents);
        setMinimumWidth(170);
        for (const auto &i : instruments) addItem(i.second, i.first);
        key_ = base_ = itemData(0).toString();
        QObject::connect(this, static_cast<void (QComboBox::*)(int)>(&QComboBox::activated), this, [this](int) {
            const QString to = currentData().toString(), from = key_;
            if (practice_ || (to != from && chosen && !chosen(to, from))) return put(from);   // refused: back to what it was
            put(to);
            keep(to);
        });
    }

    QString key() const { return key_; }
    bool practice() const { return practice_; }

    // the user chose: (new, old); false refuses, and the menu goes back to the old one
    std::function<bool(const QString &to, const QString &from)> chosen;
    // called with the choice to select again at the next start (never by a practice run)
    std::function<void(const QString &key)> remember;
    // At the start: the choice kept last time. False: not one of the instruments (older versions also kept "files" and "simulator").
    bool restore(const QString &key) {
        if (findData(key) < 0) return false;
        base_ = key;
        put(key);
        return true;
    }
    // a practice run begins, or goes on with another simulated spectrometer
    void startPractice(const QString &key) {
        practice_ = true;
        put(key);
    }
    void endPractice() {   // back to the instrument chosen before
        practice_ = false;
        put(base_);
    }
    // connected from elsewhere: shown and kept, no call to chosen
    void select(const QString &key) {
        if (findData(key) < 0) return;
        practice_ = false;
        put(key);
        keep(key);
    }
    // as if the user chose it
    void choose(const QString &key) {
        const int i = findData(key);
        if (i < 0) return;
        setCurrentIndex(i);
        emit activated(i);
    }

protected:
    // one step of the wheel or a key must not disconnect an instrument: the list opens instead
    void wheelEvent(QWheelEvent *e) override { e->ignore(); }
    void keyPressEvent(QKeyEvent *e) override {
        switch (e->key()) {
        case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_PageUp: case Qt::Key_PageDown: case Qt::Key_Home: case Qt::Key_End:
        case Qt::Key_Space: case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_F4:
            showPopup();
            e->accept();
            break;
        default: QWidget::keyPressEvent(e);
        }
    }

private:
    void keep(const QString &key) {
        if (key == base_) return;
        base_ = key;
        if (remember) remember(key);
    }
    void put(const QString &key) {
        const int i = findData(key);
        if (i < 0) return;
        key_ = key;
        setCurrentIndex(i);
    }
    QString key_, base_;   // base_: the last choice kept
    bool practice_ = false;
};
