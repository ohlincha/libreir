#pragma once
// The instrument menu at the top left of the window: which spectrometer this computer works with, and the simulator as the last
// entry (the panel at the left chooses the spectrometer it simulates). Files open always (File > Open).
// The last spectrometer chosen is selected again at the next start; the simulator never (only ever chosen by hand).
// Choosing a spectrometer never connects by itself: the program shows its Connect button for that.
// At the start the program asks which bench answers at the network address (one read of its first page): one found is
// selected (found()), unless the menu was used, or set from elsewhere, before the answer came.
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
            touched_ = true;   // a late answer of the start-up probe changes nothing now
            if (to == from) return;
            if (chosen && !chosen(to, from)) return put(from);   // refused: back to what it was
            put(to);
            keep(to);
        });
    }

    QString key() const { return key_; }
    static QString simulatorKey() { return QStringLiteral("simulator"); }
    bool practice() const { return key_ == simulatorKey(); }   // the simulator is selected
    QString kept() const { return base_; }                       // the spectrometer chosen last

    // the user chose: (new, old); false refuses, and the menu goes back to the old one
    std::function<bool(const QString &to, const QString &from)> chosen;
    // called with the choice to select again at the next start (never the simulator)
    std::function<void(const QString &key)> remember;
    // At the start: the choice kept last time. False: not one of the instruments (older versions also kept "files" and "simulator").
    bool restore(const QString &key) {
        if (key == simulatorKey() || findData(key) < 0) return false;
        base_ = key;
        put(key);
        return true;
    }
    // The bench the start-up probe found ("harry", "alfie"; "": none): selected and kept, as if chosen, unless the menu was used
    // or set from elsewhere since the start (then it does nothing). Harry's pages are also Selene's: Selene chosen last stays.
    // True: the menu changed.
    bool found(const QString &key) {
        if (touched_ || key.isEmpty() || key == simulatorKey() || findData(key) < 0) return false;
        touched_ = true;   // one answer only
        if (key == key_ || (key == QStringLiteral("harry") && key_ == QStringLiteral("selene"))) return false;
        put(key);
        keep(key);
        return true;
    }
    bool touched() const { return touched_; }
    // the simulator runs (also when connected from elsewhere): shown, not kept
    void startPractice() {
        touched_ = true;
        put(simulatorKey());
    }
    void endPractice() {   // back to the instrument chosen before
        put(base_);
    }
    // connected from elsewhere: shown and kept, no call to chosen
    void select(const QString &key) {
        touched_ = true;
        if (findData(key) < 0) return;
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
        if (key == base_ || key == simulatorKey()) return;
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
    bool touched_ = false;   // chosen, or set from elsewhere, since the start
};
