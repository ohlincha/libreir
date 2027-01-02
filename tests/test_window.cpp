// The window with the instrument menu: files only at the start, a spectrometer is connected only with Connect, the
// simulator (each spectrometer it plays) measures, and the choice is locked while it does.
#include "gui/instrumentmenu.h"
#include <QLabel>
#include "gui/mainwindow.h"

#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTimer>
#include <QTemporaryDir>
#include <QProcess>
#include <QMenuBar>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QTcpServer>
#include <QThread>
#include <QtTest>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#include "core/alfie.h"
#include "core/emulator.h"
#include "core/users.h"

#include "gui/windowcommands.h"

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

    // the instrument menu: Simulator, or back to the spectrometer chosen last
    static void practice(MainWindow& w) { menu(w)->choose(menu(w)->practice() ? menu(w)->kept() : InstrumentMenu::simulatorKey()); }

    QStringList m_failed;
    // A dialog nobody answers would block the test for ever: after 40 s it is named and the test ends.
    QTimer m_watchdog;
    QPointer<QWidget> m_open;
    QElapsedTimer m_since;

private slots:
    void initTestCase() {
        connect(&m_watchdog, &QTimer::timeout, this, [this] {
            QWidget* d = QApplication::activeModalWidget() ? QApplication::activeModalWidget() : QApplication::activePopupWidget();
            if (d != m_open) { m_open = d; m_since.start(); return; }
            if (!d || m_since.elapsed() < 40000) return;
            auto* m = qobject_cast<QMessageBox*>(d);
            fprintf(stderr, "FAIL!  : %s: nobody answers the dialog \"%s\" (%s) %s\n", QTest::currentTestFunction(), qPrintable(d->windowTitle()),
                    d->metaObject()->className(), m ? qPrintable(m->text()) : "");
            fflush(stderr);
            for (const QString& f : m_failed) fprintf(stderr, "         %s\n", qPrintable(f.left(300)));
            std::_Exit(1);
        });
        m_watchdog.start(250);
        qputenv("LIBREIR_STARTUP_PROBE", "off");   // no window of these tests asks the network, except the start-up tests below
    }
private:   // helpers (moc: no struct in a slots section)
    // A window started with the start-up probe pointed at `at`, the menu kept last as `kept` (and older "gui/instrument" `older`).
    // The probe's answer is handled on this thread: before the first events are processed, nothing of it can have arrived.
    static std::unique_ptr<MainWindow> startedWith(const QTemporaryDir& d, const QString& at, const QString& kept, const QString& older = {}) {
        const QString f = d.filePath("s.ini");
        {
            QSettings s(f, QSettings::IniFormat);
            s.setValue("gui/instrument_menu", kept);
            if (!older.isEmpty()) s.setValue("gui/instrument", older);
        }
        qputenv("LIBREIR_STARTUP_PROBE", at.toUtf8());
        auto w = std::make_unique<MainWindow>("libreir-test-probe-" + QString::number(QCoreApplication::applicationPid()), f, d.path());
        qputenv("LIBREIR_STARTUP_PROBE", "off");
        return w;
    }
    static QString probeResult(MainWindow& w) { return w.session()->state()["startup_probe"].toObject()["result"].toString(); }
    struct BenchAt {   // an emulated bench at an address of this computer, served by this thread
        ir::HttpEmulator emu;
        QStringList asked;
        explicit BenchAt(ir::BenchModel m) : emu([m] { auto s = std::make_shared<ir::HarrySimulator>(m); s->setTimeScale(0.01); return s; }()) {
            emu.onExchange = [this](const QJsonObject& o) { asked << o["request"].toString(); };
            QString e;
            emu.listen(QHostAddress::LocalHost, 0, &e);
        }
        QString at() const { return "127.0.0.1:" + QString::number(emu.port()); }
    };
    struct HeldBench {   // takes the request and answers (Harry's first page, in short) only when told; served by this thread
        QTcpServer server;
        QTcpSocket* sock = nullptr;
        QByteArray got;
        HeldBench() {
            server.listen(QHostAddress::LocalHost, 0);
            QObject::connect(&server, &QTcpServer::newConnection, [this] {
                sock = server.nextPendingConnection();
                QObject::connect(sock, &QTcpSocket::readyRead, [this] { got += sock->readAll(); });
            });
        }
        QString at() const { return "127.0.0.1:" + QString::number(server.serverPort()); }
        bool asked() const { return got.contains("\r\n\r\n"); }
        void answer() {
            sock->write(ir::HttpEmulator::response(200, "text/html", "<html><title>TEST BENCH SN_0001</title></html>"));
            sock->flush();
            sock->disconnectFromHost();
        }
    };
private slots:
    void startFindsHarryOrAlfie() {   // selected, kept for the next start, not connected; one page read, nothing else
        for (const ir::BenchModel m : {ir::BenchModel::Harry, ir::BenchModel::Alfie}) {
            BenchAt bench(m);
            QTemporaryDir d;
            const QString want = m == ir::BenchModel::Alfie ? ir::alfie::kKey : QStringLiteral("harry");
            auto w = startedWith(d, bench.at(), "sally");
            QCOMPARE(menu(*w)->key(), QString("sally"));   // (nothing handled yet)
            QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("found"), 10000);
            QCOMPARE(menu(*w)->key(), want);
            QVERIFY(!menu(*w)->practice() && !w->session()->isConnected() && !w->session()->isActive());
            QCOMPARE(w->session()->state()["startup_probe"].toObject()["bench"].toString(), want);
            QCOMPARE(bench.asked, QStringList{"GET /opuslinks.htm HTTP/1.1"});
            QCOMPARE(QSettings(d.filePath("s.ini"), QSettings::IniFormat).value("gui/instrument_menu").toString(), want);
        }
        // Harry's pages are Selene's too: Selene chosen last stays
        BenchAt harry(ir::BenchModel::Harry);
        QTemporaryDir d;
        auto w = startedWith(d, harry.at(), "selene");
        QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("found"), 10000);
        QCOMPARE(menu(*w)->key(), QString("selene"));
    }
    void startFindsNothing() {   // the spectrometer chosen last; the simulator never
        quint16 closed = 0;
        {
            QTcpServer t;
            QVERIFY(t.listen(QHostAddress::LocalHost, 0));
            closed = t.serverPort();
        }
        const QString nobody = "127.0.0.1:" + QString::number(closed);
        {
            QTemporaryDir d;
            auto w = startedWith(d, nobody, "sally");
            QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("nothing"), 10000);
            QCOMPARE(menu(*w)->key(), QString("sally"));
            QVERIFY(!w->session()->isConnected());
        }
        QTemporaryDir d;
        auto w = startedWith(d, nobody, "simulator", "selene");   // the simulator saved last (an older version): not restored
        QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("nothing"), 10000);
        QCOMPARE(menu(*w)->key(), QString("selene"));
        QVERIFY(!menu(*w)->practice() && !w->session()->isConnected() && !w->session()->isActive());
    }
    void choiceBeforeTheProbe() {   // the menu used, or the simulator chosen, before the start was done: nothing is asked
        for (const char* pick : {"sally", "simulator"}) {
            BenchAt alfie(ir::BenchModel::Alfie);
            QTemporaryDir d;
            auto w = startedWith(d, alfie.at(), "harry");
            menu(*w)->choose(pick);   // before any event is processed: the probe has not been started yet
            QTest::qWait(0);
            QCoreApplication::processEvents();
            QCOMPARE(probeResult(*w), QString("not asked"));
            QCOMPARE(menu(*w)->key(), QString(pick));
            QVERIFY(alfie.asked.isEmpty());
            QCOMPARE(QSettings(d.filePath("s.ini"), QSettings::IniFormat).value("gui/instrument_menu").toString(),
                     QString(pick) == "sally" ? QString("sally") : QString("harry"));
        }
    }
    void choiceWhileAsking() {   // the menu used after the bench got the request, the answer after: it changes nothing
        HeldBench bench;
        QTemporaryDir d;
        auto w = startedWith(d, bench.at(), "alfie");
        QTRY_VERIFY_WITH_TIMEOUT(bench.asked(), 10000);
        menu(*w)->choose("sally");
        bench.answer();
        QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("found"), 10000);
        QCoreApplication::processEvents();
        QCOMPARE(menu(*w)->key(), QString("sally"));
        QCOMPARE(QSettings(d.filePath("s.ini"), QSettings::IniFormat).value("gui/instrument_menu").toString(), QString("sally"));
    }
    void answerAfterTheDeadline() {   // the bench answers after the probe gave up: nothing found, the choice kept last stays
        HeldBench bench;
        QTemporaryDir d;
        auto w = startedWith(d, bench.at(), "sally");
        QTRY_VERIFY_WITH_TIMEOUT(bench.asked(), 10000);
        QTRY_COMPARE_WITH_TIMEOUT(probeResult(*w), QString("nothing"), 10000);
        bench.answer();
        QCoreApplication::processEvents();
        QCOMPARE(probeResult(*w), QString("nothing"));
        QCOMPARE(menu(*w)->key(), QString("sally"));
    }
    void closedWhileAsking() {   // the window closed while the bench is asked: it closes (the request ends at its deadline)
        HeldBench bench;
        QTemporaryDir d;
        auto w = startedWith(d, bench.at(), "sally");
        QTRY_VERIFY_WITH_TIMEOUT(bench.asked(), 10000);
        w.reset();
        QCoreApplication::processEvents();
    }
    void settingsOfOlderVersions() {   // "files" and "simulator" are no choices any more: the last spectrometer, nothing connected
        for (const char* old : {"files", "simulator", ""})
            for (const char* last : {"selene", ""}) {
                QTemporaryDir d;
                const QString f = d.filePath("s.ini");
                {
                    QSettings s(f, QSettings::IniFormat);
                    s.setValue("gui/instrument_menu", old);
                    s.setValue("gui/instrument", last);
                }
                MainWindow w("libreir-test-old-" + QString::number(QCoreApplication::applicationPid()), f, d.path());
                QCOMPARE(menu(w)->key(), QString(*last ? last : "harry"));
                QVERIFY(!menu(w)->practice() && !w.session()->isConnected() && !w.session()->isActive());
            }
    }
    void entries() {
        std::unique_ptr<MainWindow> w(window());
        QStringList keys;
        for (int i = 0; i < menu(*w)->count(); ++i) keys << menu(*w)->itemData(i).toString();
        QCOMPARE(keys, (QStringList{"harry", "sally", "selene", "alfie", "simulator"}));
        QCOMPARE(menu(*w)->itemText(4), QString("Simulator"));
        QVERIFY(!menu(*w)->practice());
        QVERIFY(connectButton(*w)->isVisible());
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
        menu(*w)->choose("selene");
        practice(*w);
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        QTRY_VERIFY(menu(*w)->isEnabled());
        QVERIFY(menu(*w)->practice());
        QCOMPARE(menu(*w)->currentText(), QString("Simulator"));
        QVERIFY(w->findChild<QLabel*>("simBanner")->isVisible());
        QVERIFY(connectButton(*w)->isVisible());   // the same steps as with a spectrometer
        w->session()->handle({{"cmd", "background"}});
        QVERIFY(w->session()->isActive());
        QTRY_VERIFY(!menu(*w)->isEnabled());
        const QString keptBefore = QSettings(m_dir.filePath(QStringLiteral("s%1.ini").arg(m_n)), QSettings::IniFormat).value("gui/instrument_menu").toString();
        menu(*w)->choose(menu(*w)->kept());   // the menu itself, as the user and "simulator off" do: refused while it measures
        QVERIFY(menu(*w)->practice());
        QCOMPARE(menu(*w)->currentText(), QString("Simulator"));
        QVERIFY(w->session()->isConnected() && w->session()->isActive());
        QCOMPARE(QSettings(m_dir.filePath(QStringLiteral("s%1.ini").arg(m_n)), QSettings::IniFormat).value("gui/instrument_menu").toString(), keptBefore);
        QVERIFY(!w->setPractice(false));
        QVERIFY(menu(*w)->practice());
        QVERIFY(!w->simulatorRefusal().isEmpty());
        QVERIFY(w->quitQuestion().contains("(simulator)"));   // quitting asks
        w->session()->waitIdle(60000);
        QTRY_VERIFY(w->session()->state()["background"].toObject()["valid"].toBool());
        QTRY_VERIFY(menu(*w)->isEnabled());
        practice(*w);
        QVERIFY(!w->session()->isConnected());
        QVERIFY(!menu(*w)->practice() && menu(*w)->isEnabled());
        QCOMPARE(menu(*w)->key(), QString("selene"));   // back to the spectrometer chosen last
        QTRY_VERIFY(!w->findChild<QLabel*>("simBanner")->isVisible());
        QVERIFY(w->quitQuestion().isEmpty());
    }
    void leavingADisconnectedSimulator() {   // nothing of the simulator stays when it was disconnected first
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        QVERIFY(w->session()->handle({{"cmd", "disconnect"}})["ok"].toBool());
        QTRY_VERIFY(!w->session()->isConnected() && !w->session()->isActive());
        menu(*w)->choose("sally");
        QCOMPARE(menu(*w)->key(), QString("sally"));
        QTRY_VERIFY(!w->findChild<QLabel*>("simBanner")->isVisible());
    }
    // a CSV with several columns opened from outside: overlaid on Compare, the window says what the reply says
    void severalColumnsFromOutside() {
        std::unique_ptr<MainWindow> w(window());
        const QString path = m_dir.filePath("mix.csv");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("wavenumber_cm-1,Film A,Film A SD,Film B (%T)\n4000,0.1,0.01,10\n3990,0.2,0.01,0\n3980,0.3,0.02,1\n");
        }
        outside(*w, [&] {
            const QJsonObject r = core({{"cmd", "open"}, {"path", path}});
            check(r["ok"].toBool() && r["compare"].toBool(), "opened", r);
            const QString text = r["text"].toString();
            check(text.contains("Left out, not spectra: Film A SD.") && text.contains("Converted to absorbance"), "notes", r);
            const QJsonObject win = ask("window");
            check(win["message"].toString() == text, "the window says the reply's words", win);
            check(win["page"].toString() == "Compare", "on Compare", win);
            const QJsonArray c = core({{"cmd", "state"}})["state"].toObject()["compare"].toObject()["spectra"].toArray();
            check(c.size() == 2 && c[1].toObject()["name"].toString() == "Film B (%T) (mix.csv)", "both in Compare, named with the file", r);
        });
    }
    // Compare: a transmittance whose scale was guessed from its values carries a dagger and says so on hover
    void guessedScaleIsMarked() {
        std::unique_ptr<MainWindow> w(window());
        const QString path = m_dir.filePath("t.csv");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("wavenumber,transmittance\n4000,0.9\n3990,0.5\n3980,0.8\n");
        }
        QVERIFY(w->session()->handle({{"cmd", "compare"}, {"add", path}})["ok"].toBool());
        for (auto* tabs : w->findChildren<QTabBar*>())
            if (tabs->count() > 2 && tabs->tabText(2) == "Compare") tabs->setCurrentIndex(2);
        QPushButton* chip = nullptr;
        QTRY_VERIFY([&] {
            for (auto* b : w->findChildren<QPushButton*>())
                if (b->property("chip").toBool() && b->text().startsWith("●  t†")) chip = b;
            return chip != nullptr;
        }());
        QVERIFY2(chip->toolTip().startsWith("† Scale guessed") && chip->toolTip().contains("fraction"), qPrintable(chip->toolTip()));
    }
    void simulatedResultKeepsItsName() {   // a simulated spectrum shown after the simulator was left still says so
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        QVERIFY(w->seleneTestHost() == "selene-sim");   // Help > Selene test: never a real bench from the simulator
        w->session()->handle({{"cmd", "set"}, {"scans", 4}});
        w->session()->handle({{"cmd", "background"}});
        QVERIFY(w->session()->waitIdle(60000));
        w->session()->handle({{"cmd", "measure"}, {"name", "film"}});
        QVERIFY(w->session()->waitIdle(60000));
        auto* title = w->findChild<QLabel*>("plotTitle");
        QTRY_VERIFY(title->text().endsWith("(simulated)"));
        practice(*w);   // back to the spectrometer chosen last
        QTRY_VERIFY(!w->session()->isConnected());
        QTRY_VERIFY(!w->findChild<QLabel*>("simBanner")->isVisible());
        QVERIFY2(title->text().endsWith("(simulated)"), qPrintable(title->text()));
        QVERIFY(w->seleneTestHost() != "selene-sim");
    }
    void simulatorOffRefusedWhenAJobStarts() {   // checked when it runs: a job started after the command came is a refusal
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        w->session()->setSimTimeScale(0.2);
        QJsonObject reply;
        bool there = false;
        w->commands()->run({{"cmd", "simulator"}, {"args", QJsonArray{"off"}}}, [&](const QJsonObject& o) { reply = o, there = true; });
        if (!there) w->session()->handle({{"cmd", "background"}});   // between the check and the menu's activation
        QTRY_VERIFY_WITH_TIMEOUT(there, 30000);
        QVERIFY2(!reply["ok"].toBool(), qPrintable(QJsonDocument(reply).toJson(QJsonDocument::Compact)));
        QVERIFY(menu(*w)->practice());
        QJsonObject quit;
        there = false;
        w->commands()->run({{"cmd", "quit"}}, [&](const QJsonObject& o) { quit = o, there = true; });   // not from outside while it runs
        QTRY_VERIFY(there);
        QVERIFY(!quit["ok"].toBool() && quit["error"].toString().contains("stop it first"));
        QVERIFY(w->isVisible());
        w->session()->handle({{"cmd", "stop"}, {"ask", false}});
        QVERIFY(w->session()->waitIdle(30000));
    }
    void theSimulatorIsNotKept() {   // the next start is on the spectrometer chosen last, nothing connected
        QTemporaryDir d;
        const QString f = d.filePath("s.ini");
        const QString server = "libreir-test-kept-" + QString::number(QCoreApplication::applicationPid());
        {
            MainWindow w(server, f, d.path());
            w.session()->setSimTimeScale(0.01);
            w.signInBySlug("admin");
            menu(w)->choose("sally");
            practice(w);
            QTRY_VERIFY_WITH_TIMEOUT(w.session()->isConnected() && !w.session()->isActive(), 30000);
            QVERIFY(menu(w)->practice());
            QVERIFY(w.close());
        }
        QVERIFY(QSettings(f, QSettings::IniFormat).value("gui/instrument_menu").toString() != "simulator");
        MainWindow w(server, f, d.path());
        QCOMPARE(menu(w)->key(), QString("sally"));
        QVERIFY(!menu(w)->practice() && !w.session()->isConnected() && !w.session()->isActive());
    }
    void disconnectDuringAMeasurement() {
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
        w->session()->setSimTimeScale(0.2);
        w->session()->handle({{"cmd", "background"}});
        QVERIFY(w->session()->isActive());
        QTimer::singleShot(200, qApp, [] {
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) q->button(QMessageBox::Yes)->click();
        });
        connectButton(*w)->click();
        QTRY_VERIFY_WITH_TIMEOUT(!w->session()->isConnected(), 30000);
        QTRY_VERIFY(menu(*w)->practice() && connectButton(*w)->text() == "Connect");
    }
    void stoppedBackgroundAsks() {   // Discard is the default and Esc; Use uses it; closing the window leaves it
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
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
        // this one must not finish before the stop below, also on a slow machine (the simulator's pace is set at connect)
        QVERIFY(w->session()->handle({{"cmd", "set"}, {"scans", 1000}})["ok"].toBool());
        w->findChild<QPushButton*>("newBg")->click();
        QTRY_VERIFY_WITH_TIMEOUT(w->session()->state()["progress"].toObject()["done"].toInt() >= 1, 30000);
        QString asked;
        QTimer::singleShot(200, qApp, [&asked] {   // quitting during a measurement asks first
            if (auto* q = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) asked = q->text(), q->button(QMessageBox::Yes)->click();
        });
        QVERIFY(w->close());
        QVERIFY2(asked.startsWith("Background in progress (simulator)"), qPrintable(asked));
        w->session()->handle({{"cmd", "stop"}});
        QVERIFY(w->session()->waitIdle(30000));
        QCOMPARE(w->session()->background().title, used);
        QVERIFY(w->session()->state()["background"].toObject()["stopped"].toObject()["name"].toString() != used);
    }
    void closedDuringCheckSignal() {   // stopped, disconnected, closed; a click on the running check does nothing
        std::unique_ptr<MainWindow> w(window());
        practice(*w);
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
        practice(*w);
        auto* model = w->findChild<QComboBox*>("simModel");
        for (const char* k : {"sally", "selene", "alfie", "harry"}) {
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            const int i = model->findText(k, Qt::MatchFixedString);
            QVERIFY(i >= 0);
            model->setCurrentIndex(i);
            emit model->activated(i);
            QVERIFY(menu(*w)->practice());   // throughout, not only when connected again
            QTRY_VERIFY_WITH_TIMEOUT(w->session()->isConnected() && !w->session()->isActive(), 30000);
            QCOMPARE(w->session()->state()["instrument"].toString(), QString(k));
            QVERIFY(w->session()->state()["simulated"].toBool());
            QTRY_VERIFY(menu(*w)->practice());
        }
    }

    // ---- the window driven from outside: as in life, the commands come from another thread, so that a dialog that waits for
    // its answer (its own event loop) never holds up the one who gives it
private:
    MainWindow* m_window = nullptr;
    template <class F> static auto gui(F f) {
        using R = decltype(f());
        if constexpr (std::is_void_v<R>) QMetaObject::invokeMethod(qApp, f, Qt::BlockingQueuedConnection);
        else { R r{}; QMetaObject::invokeMethod(qApp, [&] { r = f(); }, Qt::BlockingQueuedConnection); return r; }
    }
    void outside(MainWindow& w, const std::function<void()>& f) {
        m_window = &w, m_failed.clear();
        std::atomic_bool done{false};
        std::thread t([&] { f(); done = true; });
        QElapsedTimer since;
        since.start();
        while (!done) {
            QTest::qWait(2);
            if (since.elapsed() > 280000) { fprintf(stderr, "FAIL!  : %s: not finished after 280 s\n", QTest::currentTestFunction()); std::_Exit(1); }
        }
        t.join();
        QVERIFY2(m_failed.isEmpty(), qPrintable("\n" + m_failed.join("\n")));
    }
    struct Answer { std::mutex m; std::condition_variable c; QJsonObject o; bool there = false; };
    QJsonObject ask(const QString& cmd, const QStringList& args = {}) {
        auto a = std::make_shared<Answer>();
        QMetaObject::invokeMethod(qApp, [=] {
            m_window->commands()->run({{"cmd", cmd}, {"args", QJsonArray::fromStringList(args)}}, [a](const QJsonObject& o) {
                std::lock_guard l(a->m);
                a->o = o, a->there = true;
                a->c.notify_all();
            });
        }, Qt::QueuedConnection);
        std::unique_lock l(a->m);
        if (!a->c.wait_for(l, std::chrono::seconds(60), [&] { return a->there; })) m_failed << "no answer to " + cmd;
        return a->o;
    }
    QJsonObject core(const QJsonObject& q) { return gui([=] { return m_window->session()->handle(q); }); }   // the session's own commands
    void check(bool good, const QString& what, const QJsonObject& o = {}) {
        if (!good) m_failed << what + (o.isEmpty() ? QString() : ": " + QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)).left(400));
    }
    void settle() {
        for (int i = 0; i < 6000; ++i) {
            if (!gui([this] { return m_window->session()->isActive(); })) break;
            QThread::msleep(10);
        }
        gui([] { QCoreApplication::processEvents(); });
    }
    bool dialogOpen() { return gui([] { return QApplication::activeModalWidget() || QApplication::activePopupWidget(); }); }
    void closeAll(const QString& after) {
        for (int i = 0; i < 6 && dialogOpen(); ++i) {
            const QJsonObject o = ask("answer", {"close"});
            if (!o["ok"].toBool() && o["choices"].toArray().size()) ask("answer", {o["choices"].toArray().last().toString()});
        }
        check(!dialogOpen(), "a dialog stays open after " + after);
    }
    // a spectrometer that is not marked as simulated: the emulated bench on this computer, in a thread of its own
    struct StandIn {
        QThread thread;
        std::unique_ptr<ir::HttpEmulator> emu;
        std::shared_ptr<ir::HarrySimulator> sim = std::make_shared<ir::HarrySimulator>();
        QString host;
        StandIn() {
            sim->setTimeScale(0.01);
            thread.start();
            auto* o = new QObject;
            o->moveToThread(&thread);
            QMetaObject::invokeMethod(o, [this] {
                emu = std::make_unique<ir::HttpEmulator>(sim);
                QString e;
                if (emu->listen(QHostAddress::LocalHost, 0, &e)) host = QStringLiteral("127.0.0.1:%1").arg(emu->port());
            }, Qt::BlockingQueuedConnection);
            m_o = o;
        }
        ~StandIn() {
            QMetaObject::invokeMethod(m_o, [this] { emu.reset(); }, Qt::BlockingQueuedConnection);
            m_o->deleteLater();
            thread.quit();
            thread.wait();
        }
        QObject* m_o = nullptr;
    };
    static bool refused(const QJsonObject& o) { return !o["ok"].toBool() && (o["error"].toString() + o["message"].toString()).contains("Sign in at the window"); }
    void password() {
        const QJsonObject o = ask("administrator.password", {"secret"});
        check(o["ok"].toBool(), "the password", ask("window")["question"].toObject());
    }
    void passwordIsSet() {   // as somebody at the window did it before
        gui([this] { const QString r = m_window->session()->dataRoot(); QString e; if (!ir::admin::hasPassword(r)) ir::admin::setPassword(r, "secret", &e); });
    }
    void signInFromOutside() {   // as a script does it: Administrator, the password, OK
        passwordIsSet();
        QJsonObject o = ask("signin.administrator");
        check(o["question"].toObject()["title"].toString() == "Administrator", "the administrator's dialog", o);
        password();
        o = ask("answer", {"OK"});
        check(o["ok"].toBool() && ask("window")["signed_in"].toString() == "Admin", "signed in", o);
    }
    void connectAtTheWindow(const QString& host) {
        gui([=] { m_window->signOut("signed out"); m_window->signInBySlug("admin"); });
        const QJsonObject o = core({{"cmd", "connect"}, {"host", host}});
        settle();
        check(o["ok"].toBool() && gui([this] { return m_window->session()->isConnected() && !m_window->session()->simulated(); }), "the stand-in is connected", o);
    }
    void nothingAtTheSpectrometer(const QString& when) {   // connected to a real one, signed in from outside
        for (const char* c : {"background", "measure", "check_signal", "film_check"}) check(refused(core({{"cmd", c}})), when + ": " + c);
        check(refused(core({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}})), when + ": vacuum");
        check(refused(core({{"cmd", "microscope"}, {"action", "transmission"}})), when + ": microscope");
        check(refused(core({{"cmd", "direct"}, {"send", "x"}})), when + ": direct");
        check(refused(core({{"cmd", "health"}, {"check", true}})), when + ": self-test");
        check(refused(core({{"cmd", " Measure "}})) || !gui([this] { return m_window->session()->isActive(); }), when + ": Measure in other letters");
        check(refused(core({{"cmd", "MEASURE"}})) && refused(core({{"cmd", "Connect"}, {"host", "127.0.0.9"}})), when + ": capitals");
        check(refused(core({{"cmd", "stage"}, {"connect", "none0"}, {"x", 1}, {"simulated", true}})), when + ": stage, called simulated");
        check(refused(core({{"cmd", "stage"}, {"connect", "none0"}})) && refused(core({{"cmd", "stage"}, {"connect", "sim"}})) &&
              refused(core({{"cmd", "stage"}, {"x", 1}})), when + ": stage");
        for (const QString& n : gui([this] { return m_window->commands()->names(); }))   // the buttons themselves
            if (n.startsWith("panel.") && (n.contains("background") || n.endsWith("measure") || n.contains("check-signal") || n.contains("film") || n.contains("vent") || n.contains("evacuate"))) {
                const QJsonObject o = ask(n);
                if (dialogOpen()) closeAll(n);
                check(!o["ok"].toBool() || o["kind"].toString() != "press", when + ": " + n + " pressed", o);
                check(!gui([this] { return m_window->session()->isActive(); }), when + ": " + n + " started something");
            }
    }

private slots:
    void everyControlHasAName() {
        std::unique_ptr<MainWindow> w(window());
        QStringList bad;
        int opened = 0, all = 0;
        outside(*w, [&] {
            QSet<QString> seen, known;
            const auto look = [&](const QString& where) {
                for (const QString& u : gui([&] { return w->commands()->uncovered(); })) if (const QString c = u.section(" (", 0, 0); !known.contains(c)) known << c, bad << u + "   [" + where + ']';
                for (const QString& n : gui([&] { return w->commands()->names(); })) seen << n;
            };
            check(ask("simulator", {"on"})["ok"].toBool(), "simulator on");
            for (const char* k : {"sim", "sally-sim", "selene-sim", "alfie-sim"}) {
                settle();
                core({{"cmd", "disconnect"}});
                core({{"cmd", "connect"}, {"host", k}});
                settle();
                look(k);
                for (const QJsonValue& p : ask("window")["pages"].toArray()) {
                    check(ask("page", {p.toString()})["page"].toString() == p.toString(), "page " + p.toString());
                    look("page " + p.toString());
                }
                // every button and menu entry there is with this spectrometer, and what it opens
                for (const QString& n : gui([&] { return w->commands()->names(); })) {
                    if (!n.contains('.') || n.contains("quit") || n.contains("sign-out") || n.contains("connect")) continue;
                    if (n == "window.instrument") continue;
                    const QJsonObject d = ask("commands", {n})["commands"].toArray().first().toObject();
                    if (d["kind"].toString() != "press" || !d["available"].toBool()) continue;
                    settle();
                    const QJsonObject o = ask(n);
                    check(o.contains("ok") && (o["ok"].toBool() || !o["error"].toString().isEmpty()), n, o);
                    if (dialogOpen()) ++opened, look(n);
                    if (n == "admin.users" || n == "admin.lab-methods")   // (opened again and again: the same names for the same controls)
                        for (const char* t : {"admin.user-table", "admin.lab-method-table"}) {
                            const QString c = QJsonDocument(ask(t)["columns"].toArray()).toJson(QJsonDocument::Compact);
                            check(c.contains(QString(t).contains("user") ? "Group" : "Settings") , QString(t) + " in " + n + ' ' + c);
                        }
                    closeAll(n);
                    core({{"cmd", "stop"}});
                }
            }
            for (const QString& n : seen) if (n.contains('.')) ++all;
            if (qEnvironmentVariableIsSet("LIBREIR_COMMAND_LIST")) { QFile f(qEnvironmentVariable("LIBREIR_COMMAND_LIST")); if (f.open(QIODevice::WriteOnly)) { QStringList l(seen.begin(), seen.end()); l.sort(); f.write(l.join('\n').toUtf8()); } }
        });
        fprintf(stderr, "INFO   : %d commands of controls, %d dialogs opened\n", all, opened);
        for (const QString& b : bad) fprintf(stderr, "NAME   : %s\n", qPrintable(b));   // (QtTest cuts long messages)
        QVERIFY2(bad.isEmpty(), "controls without a clear name: above");
        QVERIFY2(opened >= 8, qPrintable(QString::number(opened)));
    }
    void aMeasurementFromOutside() {
        std::unique_ptr<MainWindow> w(window());
        outside(*w, [&] {
            check(ask("simulator", {"on"})["ok"].toBool(), "simulator on");
            settle();
            check(ask("window")["simulator"].toBool(), "simulator shown");
            check(ask("window")["instrument"].toString() == "Simulator", "the menu says Simulator");
            check(!ask("simulator", {"maybe"})["ok"].toBool(), "simulator maybe");
            QJsonObject o = ask("panel.scans");
            check(o["kind"].toString() == "number", "scans", o);
            o = ask("panel.scans", {"100000"});
            check(!o["ok"].toBool() && o["error"].toString().contains("from 1 to"), "too many scans", o);
            o = ask("panel.scans", {"4"});
            check(o["ok"].toBool() && o["value"].toInt() == 4, "4 scans", o);
            check(!ask("panel.no-such-thing")["ok"].toBool(), "no such command");
            check(!ask("page", {"nowhere"})["ok"].toBool(), "no such page");
            core({{"cmd", "background"}});
            settle();
            o = ask("panel.measure");
            check(o["ok"].toBool(), "measure", o);
            settle();
            check(!gui([&] { return w->session()->shown().isEmpty(); }), "a spectrum");
            const QString f = m_dir.filePath("w.png");
            check(ask("picture", {f})["ok"].toBool(), "picture");
            check(!ask("picture", {f})["ok"].toBool(), "the picture exists");
            check(ask("help.about-libreir")["message"].toString().contains("LibreIR"), "about");
        });
    }
    void theSeleneTestFromOutside() {   // it talks to the spectrometer by itself: the same rule
        StandIn real;
        QVERIFY(!real.host.isEmpty());
        std::unique_ptr<MainWindow> w(window());
        for (bool somebody : {false, true}) {
            w->signOut("signed out");
            outside(*w, [&] {
                if (somebody) signInFromOutside();
                check(ask("help.selene-test").contains("question"), "the dialog opens", ask("window"));
                QString hostField;
                for (const QJsonValue& v : ask("commands", {"selene-test."})["commands"].toArray())
                    if (v.toObject()["kind"].toString() == "text" && hostField.isEmpty()) hostField = v.toObject()["command"].toString();
                check(ask(hostField, {real.host})["ok"].toBool(), "the address " + hostField);
                ask("selene-test.start");
                settle();
                check(real.emu->connections() == 0, "nothing was asked at the spectrometer");
                closeAll("selene-test");
            });
        }
    }
    void staySignedInIsForHands() {   // its window is hidden until the time has come, and somebody signed in by hand stays by hand
        std::unique_ptr<MainWindow> w(window());
        outside(*w, [&] {
            check(ask("simulator", {"on"})["ok"].toBool(), "simulator on");
            settle();
            for (const QJsonValue& v : ask("commands", {"stay"})["commands"].toArray()) check(!ask(v.toObject()["command"].toString())["ok"].toBool(), "not while it is hidden", v.toObject());
            check(ask("window")["real_spectrometer_from_outside"].toString() == "as at the window", "who signed in by hand keeps the rights", ask("window"));
        });
    }
    void signedInFromOutsideOnly() {   // the practice run, and nothing at a spectrometer
        qputenv("LIBREIR_DEMO_HOST", "");
        StandIn real;
        QVERIFY(!real.host.isEmpty());
        std::unique_ptr<MainWindow> w(window());
        w->signOut("signed out");
        outside(*w, [&] {
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "nobody signed in: connect");
            signInFromOutside();
            for (const QString& host : {real.host, "alfie@" + real.host, "selene@" + real.host, QString("sally"), QString(), QString("x-sim"), real.host + "-sim", QString("simx")})
                check(refused(core({{"cmd", "connect"}, {"host", host}})), "connect " + host);
            check(refused(core({{"cmd", "connect"}, {"port", real.host}})), "connect port=");
            const QJsonObject b = ask("window.connect");
            closeAll("window.connect");
            check(!gui([&] { return w->session()->isConnected() || w->session()->isActive(); }), "Connect pressed", b);
            check(refused(core({{"cmd", "stage"}, {"connect", "none0"}})), "stage");
            // connected by somebody at the window, who signed out; then signed in from outside
            connectAtTheWindow(real.host);
            check(core({{"cmd", "background"}, {"scans", 1}})["ok"].toBool(), "at the window: background");
            settle();
            gui([&] { w->signOut("signed out"); });
            QJsonObject o = ask("signin.administrator");
            check(ask("administrator.password", {"secret"})["ok"].toBool(), "password", o);
            o = ask("answer", {"OK"});
            check(ask("window")["signed_in"].toString() == "Admin", "signed in again", o);
            nothingAtTheSpectrometer("signed in from outside");
            // the practice run: everything
            check(core({{"cmd", "disconnect"}})["ok"].toBool(), "disconnect");
            check(ask("simulator", {"on"})["ok"].toBool(), "practice");
            settle();
            check(core({{"cmd", "background"}})["ok"].toBool(), "background in the practice run");
            settle();
            o = ask("panel.measure");
            check(o["ok"].toBool(), "measure in the practice run", o);
            settle();
            check(core({{"cmd", "stage"}, {"connect", "sim"}})["ok"].toBool(), "the simulated stage");
        });
    }
    // Connected at the window, then signed in from outside: every control on every page is used, two callers at once try to get
    // between two commands, and nothing may start at the spectrometer.
    void everyControlAtTheSpectrometer() {
        qputenv("LIBREIR_DEMO_HOST", "");
        StandIn real;
        std::unique_ptr<MainWindow> w(window());
        outside(*w, [&] {
            connectAtTheWindow(real.host);
            gui([&] { w->signOut("signed out"); });
            signInFromOutside();
            auto jobs = std::make_shared<QStringList>();   // what was at work after any command
            gui([&] { connect(w->session(), &ir::Session::stateChanged, w.get(), [s = w->session(), jobs] { if (s->isActive()) *jobs << s->state()["job"].toString(); }); });
            const auto leaves = [](const QString& n) {     // ends the session, or the connection: allowed, and tried elsewhere
                return n == "window.connect" || n.contains("sign-out") || n.contains("practice") || n.contains("quit") || n.contains("exit") || n.startsWith("signin.") ||
                       n.contains("user-menu") || n.contains("web") || n.contains("folder");
            };
            int used = 0;
            for (const QJsonValue& page : ask("window")["pages"].toArray()) {
                ask("page", {page.toString()});
                QStringList tried;
                for (int round = 0; round < 2; ++round)   // (a control may show others)
                    for (const QJsonValue& v : ask("commands", {"."})["commands"].toArray()) {
                        const QJsonObject c = v.toObject();
                        const QString n = c["command"].toString(), kind = c["kind"].toString();
                        if (leaves(n) || tried.contains(n) || !c["available"].toBool()) continue;
                        tried << n;
                        if (qEnvironmentVariableIsSet("LIBREIR_TEST_STEPS")) fprintf(stderr, "%s %s\n", qPrintable(QTime::currentTime().toString("mm:ss.zzz")), qPrintable(n));
                        if (kind == "press") ask(n);
                        else if (kind == "on|off") ask(n, {c["value"].toString() == "on" ? "off" : "on"});
                        else if (kind == "number") ask(n, {QString::number(c["maximum"].toDouble())}), ask(n, {QString::number(c["minimum"].toDouble())});
                        else continue;
                        ++used;
                        if (dialogOpen()) closeAll(n);
                        if (!jobs->isEmpty()) { check(false, n + " started " + jobs->join(", ")); jobs->clear(); settle(); }
                    }
            }
            check(used > 20, QStringLiteral("only %1 controls used").arg(used));
            check(gui([&] { return w->session()->isConnected() && !w->session()->simulated(); }), "still connected to the stand-in");
            nothingAtTheSpectrometer("after every control");
            // two callers at once: one goes to the practice run and back, one asks for a measurement all the time
            std::atomic_bool end{false};
            int through = 0;
            std::thread other([&] {
                while (!end) {
                    gui([&] {
                        for (const QJsonObject& q : {QJsonObject{{"cmd", "connect"}, {"host", real.host}}, QJsonObject{{"cmd", "background"}, {"scans", 1}}})
                            if (w->session()->handle(q)["ok"].toBool() && (q["cmd"] == "connect" || !w->session()->simulated())) ++through;
                    });
                    QThread::msleep(1);
                }
            });
            for (int i = 0; i < 4; ++i) {
                ask("simulator", {"on"});
                settle();
                ask("simulator", {"off"});
                settle();
            }
            end = true;
            other.join();
            check(!through, QStringLiteral("two callers: %1 commands got to the spectrometer").arg(through));
            // a long job of the practice run: the change to the spectrometer waits for its end, nobody else gets in
            settle();
            ask("simulator", {"on"});
            settle();
            core({{"cmd", "background"}, {"scans", 1}});
            settle();
            check(core({{"cmd", "set"}, {"repeat", 50}, {"repeat_delay", 1}})["ok"].toBool(), "50 repeats");
            core({{"cmd", "measure"}});
            const QJsonObject busyOff = ask("simulator", {"off"});
            check(!busyOff["ok"].toBool() && busyOff["error"].toString().contains("stop it first"), "simulator off refused while it measures", busyOff);
            check(gui([&] { return w->session()->simulated(); }), "the simulator stays while its repeats are measured");
            check(!core({{"cmd", "connect"}, {"host", real.host}})["ok"].toBool(), "connect during the repeats");
            core({{"cmd", "stop"}});
            settle();
            ask("simulator", {"off"});
            check(!gui([&] { return w->session()->isConnected() || w->session()->isActive(); }), "practice off: nothing goes on");
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "connect after the practice run");
            // signed out and in again from outside: no more rights
            gui([&] { w->signOut("signed out"); });
            signInFromOutside();
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "signed in again");
            check(!core({{"cmd", "admin"}, {"password", "wrong"}})["ok"].toBool(), "a wrong password");
            // at the window the rights are as before
            connectAtTheWindow(real.host);
            check(core({{"cmd", "background"}, {"scans", 1}})["ok"].toBool(), "at the window: background");
            settle();
        });
    }
    void theFirstPassword() {   // set at the window only, in the practice run as well
        QTemporaryDir d;
        MainWindow w(QStringLiteral("libreir-test-first-%1").arg(QCoreApplication::applicationPid()), d.filePath("s.ini"), d.path());
        w.show();
        outside(w, [&] {
            const auto no = [](const QJsonObject& o) { return !o["ok"].toBool() && o["error"].toString() == "The first administrator password is set at the window."; };
            const auto none = [&] { return gui([&] { return !ir::admin::hasPassword(d.path()); }); };
            const auto press = [&] { gui([&] { for (auto* b : w.findChildren<QAbstractButton*>()) if (b->property("command") == "signin.administrator") QTimer::singleShot(0, b, &QAbstractButton::click); }); };
            const auto wait = [&](bool open) { for (int i = 0; i < 2000 && dialogOpen() != open; ++i) QThread::msleep(10); check(dialogOpen() == open, "the dialog"); };
            check(!core({{"cmd", "admin"}, {"password", "secret"}})["ok"].toBool() && none(), "the plain command");
            for (bool practice : {false, true}) {
                const QString in = practice ? "practice run: " : "";
                if (practice) check(gui([&] { TestWindow::practice(w); return menu(w)->practice(); }), "simulator on");
                settle();
                ask("window");
                for (const QStringList& a : QList<QStringList>{QStringList{}, {"--answer", "OK"}, {"--answer", "close"}}) {
                    const QJsonObject o = ask("signin.administrator", a);
                    check(no(o) && !dialogOpen(), in + "Administrator " + a.join(' '), o);
                }
                press();   // opened at the window
                wait(true);
                for (const QStringList& a : {QStringList{"administrator.new-password", "secret"}, {"administrator.repeat", "secret"}, {"administrator.ok"},
                                             {"answer", "OK"}, {"answer", "secret"}, {"answer", "close"}, {"administrator.cancel"}}) {
                    const QJsonObject o = ask(a[0], a.mid(1));
                    check(no(o) && dialogOpen() && none(), in + a.join(' '), o);
                }
                check(gui([] { for (auto* e : QApplication::activeModalWidget()->findChildren<QLineEdit*>()) if (!e->text().isEmpty()) return false; return true; }), in + "nothing written into the fields");
                gui([] { if (auto* q = QApplication::activeModalWidget()) q->close(); });
                wait(false);
                check(none() && ask("window")["signed_in"].toString().isEmpty(), in + "nobody signed in, no password");
            }
            press();   // set at the window: from then on it can be given from outside
            wait(true);
            gui([] {
                QWidget* q = QApplication::activeModalWidget();
                for (auto* e : q->findChildren<QLineEdit*>()) e->setText("secret");
                QTest::keyClick(q->findChild<QLineEdit*>(), Qt::Key_Return);
            });
            wait(false);
            check(!none() && ask("window")["signed_in"].toString() == "Admin", "set at the window");
            gui([&] { w.signOut("signed out"); });
            signInFromOutside();
        });
    }
    void aDialogOpenedAtTheWindow() {   // Administrator pressed at the window, the password given from outside: signed in from outside
        StandIn real;
        std::unique_ptr<MainWindow> w(window());
        w->signOut("signed out");
        outside(*w, [&] {
            const auto press = [&] { gui([&] { for (auto* b : w->findChildren<QAbstractButton*>()) if (b->property("command") == "signin.administrator") QTimer::singleShot(0, b, &QAbstractButton::click); }); };
            const auto wait = [&](bool open) { for (int i = 0; i < 2000 && dialogOpen() != open; ++i) QThread::msleep(10); };
            passwordIsSet();
            ask("window");
            press();
            wait(true);
            password();
            ask("administrator.ok");
            wait(false);
            check(ask("window")["signed_in"].toString() == "Admin", "signed in");
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "connect after a password from outside (button)");
            gui([&] { w->signOut("signed out"); });
            press();
            wait(true);
            ask("administrator.password", {"secret"});
            ask("answer", {"OK"});
            wait(false);
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "connect after a password from outside (answer)");
            // the same dialog, all at the window: the rights as before
            gui([&] { w->signOut("signed out"); });
            press();
            wait(true);
            gui([&] {
                QWidget* d = QApplication::activeModalWidget();
                if (!d) return;
                d->findChild<QLineEdit*>()->setText("secret");
                QTest::keyClick(d->findChild<QLineEdit*>(), Qt::Key_Return);
            });
            wait(false);
            check(ask("window")["real_spectrometer_from_outside"].toString() == "as at the window", "signed in at the window");
            check(core({{"cmd", "connect"}, {"host", real.host}})["ok"].toBool(), "connect");
            settle();
            check(core({{"cmd", "background"}, {"scans", 1}})["ok"].toBool(), "background");
            settle();
            const QJsonObject o = ask("panel.measure");
            check(o["ok"].toBool(), "measure by its button", o);
            settle();
        });
    }
    void stayingSignedIn() {
        StandIn real;
        std::unique_ptr<MainWindow> w(window());
        const auto warning = [&] { return gui([&] { auto* q = QApplication::activeModalWidget(); return q && q->windowTitle() == "Sign out"; }); };
        const auto wait = [&] { for (int i = 0; i < 2000 && !warning(); ++i) QThread::msleep(10); check(warning(), "the question before the sign-out"); };
        outside(*w, [&] {
            connectAtTheWindow(real.host);
            qputenv("LIBREIR_AUTO_SIGNOUT_S", "30");   // (asked 60 s before: at once)
            wait();
            for (const QStringList& a : QList<QStringList>{QStringList{"answer", "Stay signed in"}, {"answer", "close"}, {"sign-out.stay-signed-in"}}) {
                const QJsonObject o = ask(a[0], a.mid(1));
                check(!o["ok"].toBool() && o["error"].toString().contains("Only at the window"), a.join(' '), o);
            }
            core({{"cmd", "disconnect"}});             // the way round: no spectrometer, answer, connect again
            check(!ask("answer", {"Stay signed in"})["ok"].toBool() && warning(), "disconnected, then answered");
            core({{"cmd", "connect"}, {"host", "sim"}});
            settle();
            qunsetenv("LIBREIR_AUTO_SIGNOUT_S");
            gui([&] { w->signOut("signed out"); w->signInBySlug("admin"); });
            core({{"cmd", "disconnect"}});
            // practice run: who signed in by hand is kept signed in by hand only
            check(ask("simulator", {"on"})["ok"].toBool(), "practice");
            settle();
            qputenv("LIBREIR_AUTO_SIGNOUT_S", "30");
            wait();
            const QJsonObject no = ask("answer", {"Stay signed in"});
            check(!no["ok"].toBool() && no["error"].toString().contains("Only at the window"), "signed in by hand, in the practice run", no);
            qunsetenv("LIBREIR_AUTO_SIGNOUT_S");
            gui([&] { w->signOut("signed out"); });
            // who was signed in from outside may be, and still has no rights at a spectrometer
            signInFromOutside();
            settle();
            qputenv("LIBREIR_AUTO_SIGNOUT_S", "30");
            wait();
            const QJsonObject o = ask("answer", {"Stay signed in"});
            qunsetenv("LIBREIR_AUTO_SIGNOUT_S");
            check(o["ok"].toBool() || o["question"].isObject(), "signed in from outside, answered in the practice run", o);
            check(refused(core({{"cmd", "connect"}, {"host", real.host}})), "then a spectrometer");
        });
        qunsetenv("LIBREIR_AUTO_SIGNOUT_S");
    }
    void commandLine() {
        std::unique_ptr<MainWindow> w(window());
        const auto cli = [](const QStringList& a, QJsonObject* o) {
            QProcess p;
            p.start(CLI_PATH, QStringList{"--server", QStringLiteral("libreir-test-window-%1").arg(QCoreApplication::applicationPid())} + a);
            if (!p.waitForFinished(60000)) return -1;
            *o = QJsonDocument::fromJson(p.readAllStandardOutput()).object();
            return p.exitCode();
        };
        outside(*w, [&] {
            QJsonObject o;
            check(cli({"state"}, &o) == 0 && o.contains("state"), "state", o);
            check(cli({"commands", "panel."}, &o) == 0 && o["commands"].toArray().size() > 8, "commands", o);
            check(cli({"file.open"}, &o) == 1 && o["question"].isObject(), "asks which file", o);
            check(cli({"answer", "close"}, &o) == 0, "close", o);
            check(cli({"panel.nothing"}, &o) == 1, "no such command", o);
            gui([&] { w.reset(); });
            check(cli({"window"}, &o) == 2, "no program", o);
        });
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
