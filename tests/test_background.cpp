// A background belongs to the bench it was measured on: every change of bench, or between a simulator and a bench, asks
// for a new one; the same bench again keeps it. Files say where they were measured. ("Real" benches here: the
// simulated ones served over TCP, which LibreIR takes for real.)
#include "core/emulator.h"
#include "core/session.h"
#include "core/teaching.h"

#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>

using namespace ir;
using M = BenchModel;

struct Served {   // a bench on the network; serial: another serial number than the simulator's (Harry's form)
    explicit Served(M m, const QString& serial = {}, quint16 port = 0) {
        sim = std::make_shared<HarrySimulator>(m);
        sim->setTimeScale(0.01);
        emu = std::make_unique<HttpEmulator>(sim);
        if (!serial.isEmpty()) {
            QFile f(pages.filePath("opuslinks.htm"));
            if (f.open(QIODevice::WriteOnly)) f.write("<HTML><BODY><H2>VERTEX 80V SN_" + serial.toLatin1() + " Private links</H2></BODY></HTML>");
            f.close();
            emu->setPagesDir(pages.path());
        }
        QString e;
        ok = emu->listen(QHostAddress::LocalHost, port, &e);
        host = "127.0.0.1:" + QString::number(emu->port());
        if (m == M::Selene) host = "selene@" + host;
        if (m == M::Teaching) host = teaching::kKey + "@" + host;
    }
    QTemporaryDir pages;
    std::shared_ptr<HarrySimulator> sim;
    std::unique_ptr<HttpEmulator> emu;
    QString host;
    bool ok = false;
};

class TestBackground : public QObject {
    Q_OBJECT
    static bool job(Session& s, const QJsonObject& r) {
        const QJsonObject a = s.handle(r);
        if (!a["ok"].toBool()) return qWarning() << a["error"], false;
        if (!s.waitIdle(60000)) return false;
        const QJsonObject st = s.state();
        if (!st["last_ok"].toBool()) qWarning() << st["last_error"];
        return st["last_ok"].toBool();
    }
    static QJsonObject bg(Session& s) { return s.state()["background"].toObject(); }
    static void setUp(Session& s) {
        s.setSimTimeScale(0.01);
        s.setPollInterval(0);
    }

private slots:
    void everyChangeOfBench() {
        Served harry(M::Harry), other(M::Harry, "123"), selene(M::Selene), teach(M::Teaching);
        QVERIFY(harry.ok && other.ok && selene.ok && teach.ok);
        struct B { QString host, name; };
        const QList<B> benches{{"sim", "the simulator (Harry)"}, {"sally-sim", "the simulator (Sally)"},
                               {"selene-sim", "the simulator (Selene)"}, {teaching::kKey + "-sim", "the simulator (" + teaching::kName + ")"},
                               {harry.host, "Harry, serial number SIM"}, {other.host, "Harry, serial number 123"},
                               {selene.host, "Selene, serial number SIM"}, {teach.host, teaching::kName + ", serial number SIM"}};
        QTemporaryDir dir;
        for (const B& from : benches)
            for (const B& to : benches) {
                Session s(dir.path());
                setUp(s);
                const QByteArray what = (from.name + " -> " + to.name).toUtf8();
                QVERIFY2(job(s, {{"cmd", "connect"}, {"host", from.host}}), what);
                s.handle({{"cmd", "set"}, {"scans", 1}});
                QVERIFY2(job(s, {{"cmd", "background"}}), what);
                QCOMPARE(s.background().meta["measured_on"].toString(), from.name);
                s.handle({{"cmd", "disconnect"}});
                QVERIFY2(job(s, {{"cmd", "connect"}, {"host", to.host}}), what);
                const bool same = from.host == to.host;
                QVERIFY2(bg(s)["valid"].toBool() == same, what);
                if (same) {
                    QVERIFY2(!bg(s).contains("other_bench"), what);
                    QVERIFY2(bg(s)["matches_settings"].toBool(), what);
                    continue;
                }
                QCOMPARE(bg(s)["other_bench"].toString(), from.name);
                const QJsonObject r = s.handle({{"cmd", "measure"}});
                QVERIFY2(!r["ok"].toBool(), what);
                QCOMPARE(r["error"].toString(), "the background was measured on " + from.name + ": measure a new background");
                // calculated again: it does not come back
                s.handle({{"cmd", "set"}, {"zero_filling", 4}});
                QVERIFY2(!bg(s)["valid"].toBool(), what);
            }
    }

    void aNewBackgroundSettlesIt() {
        QTemporaryDir dir;
        Session s(dir.path());
        setUp(s);
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", "sim"}}));
        QVERIFY(!bg(s).contains("other_bench"));
        QVERIFY(job(s, {{"cmd", "background"}}));
        QVERIFY(job(s, {{"cmd", "measure"}, {"name", "one"}}));
        const Spectrum before = s.result();
        Served harry(M::Harry);
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry.host}}));
        QCOMPARE(s.result().y, before.y);   // the result stays, with its own background
        QCOMPARE(s.resultBackground().meta["measured_on"].toString(), QString("the simulator (Harry)"));
        QVERIFY(!s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(job(s, {{"cmd", "background"}}));
        QVERIFY(bg(s)["valid"].toBool() && !bg(s).contains("other_bench"));
        QVERIFY(job(s, {{"cmd", "measure"}, {"name", "two"}}));
        // back where the first one was measured: gone, and nothing odd said about it
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", "sim"}}));
        QCOMPARE(bg(s)["other_bench"].toString(), QString("Harry, serial number SIM"));
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry.host}}));
        QVERIFY(!bg(s)["valid"].toBool() && !bg(s).contains("other_bench"));
        s.resetForNextUser();
        QVERIFY(!bg(s).contains("other_bench"));
    }

    void anotherBenchBetweenTwoRuns() {   // seen from the result file's own serial number
        QTemporaryDir dir;
        Session s(dir.path());
        setUp(s);
        Served harry(M::Harry);
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry.host}}));
        QVERIFY(job(s, {{"cmd", "background"}}));
        harry.sim->setSerial("999");
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000));
        QVERIFY(s.state()["last_error"].toString().contains("another bench"));
        QVERIFY(s.result().isEmpty());
    }

    void theLinkIsLostAndBack() {
        QTemporaryDir dir;
        Session s(dir.path());
        setUp(s);
        auto harry = std::make_unique<Served>(M::Harry, "356");
        const quint16 port = harry->emu->port();
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry->host}}));
        QVERIFY(job(s, {{"cmd", "background"}}));
        harry.reset();
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000));
        QVERIFY(!s.state()["last_ok"].toBool());
        QVERIFY(bg(s)["valid"].toBool());
        harry = std::make_unique<Served>(M::Harry, "356", port);   // the same bench: measured at once, the background kept
        QVERIFY(harry->ok);
        QVERIFY(job(s, {{"cmd", "measure"}}));
        // lost again, and another bench answers: the sample is not measured against the old background
        harry.reset();
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000));
        Served other(M::Harry, "123", port);
        QStringList asked;
        other.emu->onExchange = [&](const QJsonObject& o) { asked << o["request"].toString(); };
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000));
        QVERIFY2(s.state()["last_error"].toString().contains("another bench"), qPrintable(s.state()["last_error"].toString()));
        QVERIFY(asked.filter("WRK=1").isEmpty());
        QCOMPARE(bg(s)["other_bench"].toString(), QString("Harry, serial number 356"));
        QCOMPARE(s.sampleBackground().meta["measured_on"].toString(), QString("Harry, serial number 356"));   // with its own
    }

    void anotherBenchAfterALostLink() {
        QTemporaryDir dir;
        Session s(dir.path());
        setUp(s);
        auto harry = std::make_unique<Served>(M::Harry, "356");
        const quint16 port = harry->emu->port();
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry->host}}));
        QVERIFY(job(s, {{"cmd", "background"}}));
        s.setPollInterval(50);
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry->host}}));
        QVERIFY(bg(s)["valid"].toBool());
        harry.reset();   // the cable out
        QTRY_VERIFY_WITH_TIMEOUT(s.log()->tail(20).size() && [&] {
            for (const auto& e : s.log()->tail(20)) if (e.text.startsWith("no status")) return true;
            return false;
        }(), 20000);
        Served other(M::Harry, "123", port);   // and into another bench of the same model
        QVERIFY(other.ok);
        QTRY_VERIFY_WITH_TIMEOUT(!bg(s)["valid"].toBool(), 30000);
        QCOMPARE(bg(s)["other_bench"].toString(), QString("Harry, serial number 356"));
        QCOMPARE(s.state()["identity"].toObject()["serial"].toString(), QString("123"));
    }

    void openedFilesSayWhereTheyAreFrom() {
        QTemporaryDir dir;
        Session s(dir.path());
        setUp(s);
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", "sim"}}));
        QVERIFY(job(s, {{"cmd", "background"}, {"name", "empty"}}));
        const QString base = s.folder() + "/empty_001";
        QVERIFY(job(s, {{"cmd", "set"}, {"ordinate", "A"}}));
        for (const char* ext : {".csv", ".jdx", ".0"}) {   // on the same simulator: nothing to say
            const QJsonObject r = s.handle({{"cmd", "open"}, {"path", base + ext}});
            QVERIFY2(r["ok"].toBool(), ext);
            QVERIFY2(!r.contains("note"), ext);
        }
        QVERIFY(QFile::copy(base + ".0", dir.filePath("alone.0")));   // knows only that it was simulated
        QVERIFY(!s.handle({{"cmd", "open"}, {"path", dir.filePath("alone.0")}}).contains("note"));
        s.handle({{"cmd", "open"}, {"path", base + ".0"}});   // calculated again: still known
        QVERIFY(s.handle({{"cmd", "set"}, {"zero_filling", 4}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "save"}, {"path", dir.filePath("again.csv")}})["ok"].toBool());
        Spectrum again;
        QVERIFY(readSpectrumFile(dir.filePath("again.csv"), &again, nullptr));
        QCOMPARE(again.meta["measured_on"].toString(), QString("the simulator (Harry)"));
        QVERIFY(s.handle({{"cmd", "set"}, {"zero_filling", 2}})["ok"].toBool());
        Served harry(M::Harry, "356");
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", harry.host}}));
        for (const char* ext : {".csv", ".jdx", ".0"}) {
            const QJsonObject r = s.handle({{"cmd", "open"}, {"path", base + ext}});
            QVERIFY2(r["ok"].toBool(), ext);   // allowed
            QCOMPARE(r["note"].toString(), QString("This spectrum was measured on the simulator (Harry), not on the connected bench."));
        }
        // a bench's own file moved away from its sidecar: from the file itself
        QVERIFY(QFile::copy(base + ".0", dir.filePath("moved.0")));
        QVERIFY(s.handle({{"cmd", "open"}, {"path", dir.filePath("moved.0")}})["note"].toString().contains("the simulator"));
        QVERIFY(!bg(s)["valid"].toBool());   // opening one does not make it the background
        // from another bench of the same kind
        QVERIFY(job(s, {{"cmd", "background"}, {"name", "real"}}));
        const QString real = s.folder() + "/real_001.csv";
        QVERIFY(!s.handle({{"cmd", "open"}, {"path", real}}).contains("note"));
        s.handle({{"cmd", "disconnect"}});
        QVERIFY(!s.handle({{"cmd", "open"}, {"path", real}}).contains("note"));   // no bench connected: only a simulator is worth saying
        QVERIFY(s.handle({{"cmd", "open"}, {"path", base + ".csv"}})["note"].toString().endsWith("on the simulator (Harry)."));
        Served other(M::Harry, "123");
        QVERIFY(job(s, {{"cmd", "connect"}, {"host", other.host}}));
        QCOMPARE(s.handle({{"cmd", "open"}, {"path", real}})["note"].toString(),
                 QString("This spectrum was measured on Harry, serial number 356, not on the connected bench."));
    }
};

QTEST_MAIN(TestBackground)
#include "test_background.moc"
