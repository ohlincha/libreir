// The window with the instrument menu: files only at the start, a spectrometer is connected only with Connect, the
// simulator (each spectrometer it plays) measures, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include "gui/mainwindow.h"

#include <QPushButton>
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
        QCOMPARE(keys, (QStringList{"files", "harry", "sally", "selene", "simulator"}));
        QVERIFY(menu(*w)->filesOnly());
        QVERIFY(!connectButton(*w)->isVisible());
        QVERIFY(!w->session()->isConnected() && !w->session()->isActive());
    }
    void aSpectrometerNeedsConnect() {
        std::unique_ptr<MainWindow> w(window());
        for (const char* k : {"harry", "sally", "selene"}) {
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
    void theSimulatorPlaysEach() {
        std::unique_ptr<MainWindow> w(window());
        menu(*w)->choose(InstrumentMenu::simulatorKey());
        auto* model = w->findChild<QComboBox*>("simModel");
        for (const char* k : {"sally", "selene", "harry"}) {
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            const int i = model->findText(k, Qt::MatchFixedString);
            QVERIFY(i >= 0);
            model->setCurrentIndex(i);
            emit model->activated(i);
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            QCOMPARE(w->session()->state()["instrument"].toString(), QString(k));
            QVERIFY(w->session()->state()["simulated"].toBool());
            QTRY_VERIFY(menu(*w)->simulator());
        }
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
