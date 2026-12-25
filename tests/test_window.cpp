// The window with the instrument menu: files only at the start, a spectrometer is connected only with Connect, the
// simulator (each spectrometer it plays) measures, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"

#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QTemporaryDir>
#include <QtTest>

class TestWindow : public QObject {
    Q_OBJECT
    QTemporaryDir m_dir;
    int m_n = 0;
    MainWindow* window() {
        auto* w = new MainWindow(QStringLiteral("libreir-test-window-%1").arg(QCoreApplication::applicationPid()),
                                 m_dir.filePath(QStringLiteral("s%1.ini").arg(++m_n)), m_dir.filePath("data"));
        w->session()->setSimTimeScale(0.01);
        w->show();
        w->signInBySlug("admin");
        return w;
    }
    static InstrumentMenu* menu(MainWindow& w) { return static_cast<InstrumentMenu*>(w.findChild<QComboBox*>("instrumentMenu")); }
    static QPushButton* connectButton(MainWindow& w) { return w.findChild<QPushButton*>("connectBtn"); }

private slots:
    void entries() {
        std::unique_ptr<MainWindow> w(window());
        QStringList keys;
        for (int i = 0; i < menu(*w)->count(); ++i) keys << menu(*w)->itemData(i).toString();
        QCOMPARE(keys, (QStringList{"files", "harry", "sally", "selene", "alfie", "simulator"}));
        QVERIFY(menu(*w)->filesOnly());
        QVERIFY(!connectButton(*w)->isVisible());
        QVERIFY(!w->session()->isConnected() && !w->session()->isActive());
    }
    void aSpectrometerNeedsConnect() {
        std::unique_ptr<MainWindow> w(window());
        for (const char* k : {"harry", "sally", "selene", "alfie"}) {
            menu(*w)->choose(k);
            QTest::qWait(50);
            QVERIFY(connectButton(*w)->isVisible());
            QVERIFY(!w->session()->isConnected() && !w->session()->isActive());
        }
    }
    void theSimulatorMeasures() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        QTRY_VERIFY(menu(*w)->isEnabled());
        QVERIFY(menu(*w)->simulator());
        QVERIFY(!connectButton(*w)->isVisible());
        QVERIFY(menu(*w)->simulator());
        w->session()->handle({{"cmd", "background"}});
        QVERIFY(w->session()->isActive());
        menu(*w)->choose(InstrumentMenu::filesKey());   // refused while it measures
        QVERIFY(menu(*w)->simulator());
        w->session()->waitIdle(60000);
        QTRY_VERIFY(w->session()->state()["background"].toObject()["valid"].toBool());
        QTRY_VERIFY(menu(*w)->isEnabled());
        menu(*w)->choose(InstrumentMenu::filesKey());
        QVERIFY(!w->session()->isConnected());
        QVERIFY(menu(*w)->filesOnly());
    }
    void disconnectDuringAMeasurement() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        w->session()->setSimTimeScale(0.2);
        w->session()->handle({{"cmd", "background"}});
        QVERIFY(w->session()->isActive());
        QTimer::singleShot(200, qApp, [] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) q->button(QMessageBox::Yes)->click();
        });
        connectButton(*w)->click();   // (hidden for the simulator: the same path as for a spectrometer)
        QTRY_VERIFY_WITH_TIMEOUT(!w->session()->isConnected(), 30000);
        QTRY_VERIFY(menu(*w)->filesOnly() && menu(*w)->isEnabled());
    }
    void stoppedBackgroundAsks() {   // Discard is the default and Esc; Use uses it; closing the window leaves it
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose("simulator");
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        w->session()->setSimTimeScale(0.2);
        w->session()->handle({{"cmd", "set"}, {"scans", 64}});
        auto stopped = [&]() -> QMessageBox* {
            w->findChild<QPushButton*>("newBg")->click();
            [&] { QTRY_VERIFY_WITH_TIMEOUT(w->session()->state()["progress"].toObject()["done"].toInt() >= 3, 30000); }();
            w->findChild<QPushButton*>("stop")->click();
            [&] { QTRY_VERIFY_WITH_TIMEOUT(w->findChild<QMessageBox*>("stoppedBackground"), 30000); }();
            return w->findChild<QMessageBox*>("stoppedBackground");
        };
        QMessageBox* q = stopped();
        QVERIFY(q);
        QVERIFY(q->text().startsWith("Stopped after ") && q->text().endsWith("Use this background?"));
        QCOMPARE(q->defaultButton()->text(), QString("Discard"));
        QTest::keyClick(q, Qt::Key_Escape);
        QTRY_VERIFY(!w->findChild<QMessageBox*>("stoppedBackground"));
        QVERIFY(w->session()->background().isEmpty());
        q = stopped();
        QVERIFY(q);
        for (QAbstractButton* b : q->buttons()) if (b->text() == "Use") { b->click(); break; }
        QTRY_VERIFY(!w->session()->background().isEmpty());
        const QString used = w->session()->background().title;
        w->findChild<QPushButton*>("newBg")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->state()["progress"].toObject()["done"].toInt() >= 1, 30000);
        QVERIFY(w->close());
        w->session()->handle({{"cmd", "stop"}});
        QVERIFY(w->session()->waitIdle(30000));
        QCOMPARE(w->session()->background().title, used);
    }
    void closedDuringCheckSignal() {   // stopped, disconnected, closed; a click on the running check does nothing
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose("simulator");
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        auto* b = w->findChild<QPushButton*>("checkSignal");
        b->click();
        b->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->state()["check_signal"].toObject()["previews"].toInt() >= 2, 60000);
        b->click();
        QCOMPARE(w->session()->state()["job"].toString(), QString("check_signal"));
        QVERIFY(w->close());
        QVERIFY(!w->session()->isConnected() && !w->session()->isActive());
    }
    void theSimulatorPlaysEach() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        auto* model = w->findChild<QComboBox*>("simModel");
        for (const char* k : {"sally", "selene", "alfie", "harry"}) {
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            const int i = model->findText(k, Qt::MatchFixedString);
            QVERIFY(i >= 0);
            model->setCurrentIndex(i);
            emit model->activated(i);
            QVERIFY(menu(*w)->simulator());   // throughout, not only when connected again
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            QCOMPARE(w->session()->state()["instrument"].toString(), QString(k));
            QVERIFY(w->session()->state()["simulated"].toBool());
            QTRY_VERIFY(menu(*w)->simulator());
        }
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
