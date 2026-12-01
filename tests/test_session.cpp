// The session end to end on the simulator: connect, background, sample, autosave, settings, vacuum, stop.
#include "core/session.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace ir;

class TestSession : public QObject {
    Q_OBJECT
private slots:
    void endToEnd() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        QJsonObject r = s.handle({{"cmd", "measure"}});
        QVERIFY(!r["ok"].toBool());                                   // not connected
        r = s.handle({{"cmd", "connect"}, {"host", "sim"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(20000));
        QVERIFY(s.isConnected());
        QCOMPARE(s.state()["identity"].toObject()["instrument"].toString(), QString("VERTEX 80V"));
        r = s.handle({{"cmd", "measure"}});
        QVERIFY(r["error"].toString().contains("background"));       // background first
        r = s.handle({{"cmd", "background"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "sample"}, {"name", "polystyrene"}});
        r = s.handle({{"cmd", "measure"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        const Spectrum a = s.shown();
        QCOMPARE(a.ordinate, kAbs);
        double x, y;
        QVERIFY(strongestBand(a, &x, &y, 650, 750));
        QVERIFY(std::abs(x - 698) < 4);
        // autosaved: raw OPUS file, CSV, JCAMP, single channel, sidecar, day log
        const QString f = s.folder();
        for (const char* n : {"background_001.opus", "background_001.csv", "polystyrene_001.opus", "polystyrene_001.csv",
                              "polystyrene_001.jdx", "polystyrene_001_single_channel.csv", "polystyrene_001.json", "log.csv"})
            QVERIFY2(QFile::exists(f + "/" + n), n);
        // the next one is _002
        QVERIFY(s.waitIdle(1000));
        s.handle({{"cmd", "measure"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(QFile::exists(f + "/polystyrene_002.csv"));
        // %T
        r = s.handle({{"cmd", "set"}, {"ordinate", "%T"}});
        QVERIFY(r["ok"].toBool());
        QCOMPARE(s.shown().ordinate, kPercentT);
        // compare: the result twice, offset, saved; shown in the chosen ordinate
        QVERIFY(s.handle({{"cmd", "compare"}, {"add", "result"}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "compare"}, {"add", f + "/polystyrene_001.jdx"}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "compare"}, {"add", f + "/polystyrene_001_single_channel.csv"}})["ok"].toBool());
        QCOMPARE(s.compared().size(), 2);
        QCOMPARE(s.compared()[1].ordinate, kPercentT);   // the file is A, shown as %T
        QVERIFY(std::abs(s.compared()[0].y[100] - s.compared()[1].y[100]) < 2);   // %T; two measurements (noise)
        QVERIFY(s.handle({{"cmd", "compare"}, {"offset", true}, {"save", f + "/cmp.csv"}})["ok"].toBool());
        QVERIFY(QFile::exists(f + "/cmp.csv"));
        QVERIFY(s.handle({{"cmd", "compare"}, {"remove", 0}})["ok"].toBool());
        QCOMPARE(s.compared().size(), 1);
        // baseline: rubberband leaves the minimum at 0 (A)
        s.handle({{"cmd", "set"}, {"ordinate", "A"}});
        QVERIFY(s.handle({{"cmd", "baseline"}, {"method", "rubberband"}})["ok"].toBool());
        double mn = 1e9;
        for (double v : s.shown().y) mn = std::min(mn, v);
        QVERIFY(std::abs(mn) < 1e-9);
        s.handle({{"cmd", "baseline"}, {"method", "none"}});
        s.handle({{"cmd", "set"}, {"ordinate", "%T"}});
        // changed settings need a new background
        r = s.handle({{"cmd", "set"}, {"resolution", 2}});
        QVERIFY(r["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "set"}, {"resolution", 1}})["ok"].toBool());   // not seen from OPUS
        // vacuum
        r = s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(10000));
        QCOMPARE(s.state()["status"].toObject()["vacuum_sample"].toString(), QString("venting"));
        // stop during a background
        s.handle({{"cmd", "background"}});
        QTest::qWait(50);
        s.handle({{"cmd", "stop"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY(!s.state()["last_ok"].toBool());
        QCOMPARE(s.state()["last_error"].toString(), QString("stopped"));
    }
};

QTEST_MAIN(TestSession)
#include "test_session.moc"
