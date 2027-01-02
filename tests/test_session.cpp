#include <QHostAddress>
#include <memory>
#include "core/harry.h"
#include "core/emulator.h"
#include <QJsonDocument>
#include <QRegularExpression>
// The session end to end on the simulator: connect, background, sample, autosave, settings, vacuum, stop.
#include "core/session.h"
#include "core/spectrum.h"

#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>

using namespace ir;

class TestSession : public QObject {
    Q_OBJECT
private slots:
    void endedByItself_data() {
        QTest::addColumn<QString>("bench");
        QTest::addColumn<bool>("lost");
        for (const char* b : {"harry", "alfie"})
            for (const bool lost : {false, true}) QTest::addRow("%s, %s", b, lost ? "link lost" : "ended") << b << lost;
    }
    void endedByItself() {   // the same words, with the reason; the background before stays
        QFETCH(QString, bench);
        QFETCH(bool, lost);
        const bool alfie = bench == "alfie";
        auto sim = std::make_shared<HarrySimulator>(alfie ? BenchModel::Alfie : BenchModel::Harry);
        sim->setTimeScale(0.1);
        auto emu = std::make_unique<HttpEmulator>(sim);
        QString e;
        QVERIFY(emu->listen(QHostAddress::LocalHost, 0, &e));
        QTemporaryDir dir;
        Session s(dir.path());
        s.setPollInterval(0);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", (alfie ? "alfie@127.0.0.1:" : "127.0.0.1:") + QString::number(emu->port())}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000));
        QVERIFY2(s.isConnected(), qPrintable(s.state()["last_error"].toString()));
        s.handle({{"cmd", "set"}, {"scans", 64}});
        QVERIFY(s.handle({{"cmd", "background"}})["ok"].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(s.state()["progress"].toObject()["done"].toInt() >= 3, 60000);
        QString type;
        int code = 0;
        if (lost) emu.reset();
        else sim->handle("/cmd.htm?WRK=8&BRK=2", &type, &code);
        QVERIFY(s.waitIdle(120000));
        const QJsonObject st = s.state();
        QVERIFY(s.background().isEmpty());
        const QString text = lost ? st["last_error"].toString() : st["last_stopped"].toObject()["text"].toString();
        QCOMPARE(st["last_ok"].toBool(), !lost);
        static const QRegularExpression words("^Stopped after [0-9]+ of 64 scans\\. [A-Z]");
        QVERIFY2(text.contains(words), qPrintable(text + " / " + st["last_error"].toString()));
        qInfo() << text;
    }
    // codex 01-02 (3, 1, 4): a CSV opened shows and saves what the reply says (one conversion, into the chosen ordinate);
    // Compare saved and added again stays as exported, titles with commas too
    void openedAsShown() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setPollInterval(0);
        const QString mix = dir.filePath("mix.csv");
        {
            QFile f(mix);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("cm-1,%T,A,\"film, dry (%T)\"\n4000,50,1,10\n3990,10,2,100\n");
        }
        QJsonObject r = s.handle({{"cmd", "open"}, {"path", mix}});   // the chosen ordinate: A
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(r["spectrum"].toObject()["ordinate"].toString(), kAbs);
        QVERIFY2(r["text"].toString().contains("Converted to absorbance (A = 2 − log10 %T): %T, film, dry (%T)."), qPrintable(r["text"].toString()));
        const Spectrum shown = s.shown();
        QCOMPARE(shown.ordinate, kAbs);
        QVERIFY(std::abs(shown.y[0] - (2 - std::log10(50.0))) < 1e-9 && std::abs(shown.y[1] - 1) < 1e-9);
        QVector<Spectrum> c = s.compared();
        QCOMPARE(c.size(), 3);
        QVERIFY(std::abs(c[1].y[0] - 1) < 1e-9 && std::abs(c[2].y[0] - 1) < 1e-9);
        QVERIFY(s.handle({{"cmd", "save"}, {"path", dir.filePath("saved.csv")}})["ok"].toBool());
        Spectrum back;
        QString e;
        QVERIFY2(readCsv(dir.filePath("saved.csv"), &back, &e), qPrintable(e));
        QCOMPARE(back.ordinate, kAbs);
        QVERIFY(std::abs(back.y[0] - shown.y[0]) < 1e-6);
        // Compare saved, cleared, added again: the same values, no second conversion, the title with its comma
        QVERIFY(s.handle({{"cmd", "compare"}, {"save", dir.filePath("cmp.csv")}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "compare"}, {"clear", true}})["ok"].toBool());
        r = s.handle({{"cmd", "compare"}, {"add", dir.filePath("cmp.csv")}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        c = s.compared();
        QCOMPARE(c.size(), 3);
        QCOMPARE(c[2].title, QString("film, dry (%T) (mix.csv)"));
        for (int k = 0; k < 3; ++k) QCOMPARE(c[k].ordinate, kAbs);
        QVERIFY2(std::abs(c[2].y[0] - 1) < 1e-6 && std::abs(c[1].y[0] - 1) < 1e-6, qPrintable(QString::number(c[2].y[0])));
        QVERIFY(std::abs(c[0].y[0] - shown.y[0]) < 1e-6);
        // in %T: opened into %T, the same values as shown
        QVERIFY(s.handle({{"cmd", "set"}, {"ordinate", "%T"}})["ok"].toBool());
        r = s.handle({{"cmd", "open"}, {"path", mix}});
        QCOMPARE(r["spectrum"].toObject()["ordinate"].toString(), kPercentT);
        QVERIFY(std::abs(s.shown().y[0] - 50) < 1e-9);
    }
    void stoppedEarly_data() {
        QTest::addColumn<QString>("bench");
        for (const char* b : {"sim", "sally-sim", "selene-sim", "alfie-sim"}) QTest::newRow(b) << b;
    }
    void stoppedEarly() {   // a background: used only on demand; a sample: kept; both say so, in the files too
        QFETCH(QString, bench);
        QTemporaryDir dir;
        Session s(dir.path());
        s.setPollInterval(0);
        s.setSimTimeScale(0.2);
        QVERIFY(s.handle({{"cmd", "connect"}, {"host", bench}})["ok"].toBool());
        QVERIFY(s.waitIdle(60000) && s.isConnected());
        const QJsonArray list = s.state()["capabilities"].toObject()["resolutions"].toArray();
        for (int i = 1; i < list.size(); ++i) QVERIFY(list[i - 1].toString().toDouble() < list[i].toString().toDouble());
        const QJsonObject choices = s.state()["capabilities"].toObject()["choices"].toObject();
        for (const char* k : {"APT", "VEL"}) {
            double last = 0;
            for (const QJsonValue& v : choices[k].toArray()) {
                const double x = v.toObject()["name"].toString().section(' ', 0, 0).toDouble();
                if (x > 0) { QVERIFY2(x >= last, k); last = x; }
            }
        }
        auto run = [&](QJsonObject r, int stopAt) {
            const QJsonObject a = s.handle(r);
            QVERIFY2(a["ok"].toBool(), qPrintable(a["error"].toString()));
            if (stopAt) {
                QTRY_VERIFY_WITH_TIMEOUT(s.state()["progress"].toObject()["done"].toInt() >= stopAt, 60000);
                s.handle({{"cmd", "stop"}});
            }
            QVERIFY(s.waitIdle(60000));
            QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        };
        QVERIFY(s.handle({{"cmd", "set"}, {"scans", 2}})["ok"].toBool());
        run({{"cmd", "background"}, {"name", "whole"}}, 0);
        QCOMPARE(s.background().title, QString("whole_001"));
        QVERIFY(s.state()["last_stopped"].toObject().isEmpty());
        s.handle({{"cmd", "set"}, {"scans", 64}});
        run({{"cmd", "background"}, {"name", "part"}}, 3);
        const QRegularExpression words("^Stopped after [0-9]+ of 64 scans\\.$");
        const QJsonObject early = s.state()["last_stopped"].toObject();
        QVERIFY2(early["text"].toString().contains(words), qPrintable(early["text"].toString()));
        QVERIFY(!early["in_use"].toBool());
        QCOMPARE(s.background().title, QString("whole_001"));   // the one before stays valid
        QVERIFY(QFile::exists(s.folder() + "/part_001.json"));   // its file is kept
        QVERIFY(s.handle({{"cmd", "stopped_background"}, {"use", false}})["ok"].toBool());
        QCOMPARE(s.background().title, QString("whole_001"));
        QVERIFY(!s.handle({{"cmd", "stopped_background"}, {"use", true}})["ok"].toBool());
        for (int ms : {0, 10, 40, 100, 200}) {   // stopped before the first scan is reported: never used without a word
            QVERIFY(s.handle({{"cmd", "background"}, {"name", "soon"}})["ok"].toBool());
            QTest::qWait(ms);
            s.handle({{"cmd", "stop"}});
            QVERIFY(s.waitIdle(60000));
            QCOMPARE(s.background().title, QString("whole_001"));
            if (s.state()["last_ok"].toBool())
                QVERIFY2(s.state()["last_stopped"].toObject()["text"].toString().contains(words), qPrintable(bench));
        }
        run({{"cmd", "background"}, {"name", "used"}, {"use_stopped", true}}, 3);
        QCOMPARE(s.background().title, QString("used_001"));
        QVERIFY(s.state()["last_stopped"].toObject()["in_use"].toBool());
        const QString part = s.background().meta["coverage"].toString();
        s.handle({{"cmd", "sample"}, {"name", "film"}});
        run({{"cmd", "measure"}}, 3);
        Spectrum r;
        QString e;
        QVERIFY(readSpectrumFile(s.folder() + "/film_001.csv", &r, &e));
        QVERIFY2(r.meta["stopped"].toString().contains(words), qPrintable(r.meta["stopped"].toString()));
        QCOMPARE(r.meta["background_coverage"].toString(), part);
        QVERIFY(readSpectrumFile(s.folder() + "/film_001.jdx", &r, &e));
        QVERIFY(r.meta["stopped"].toString().contains(words));
        QVERIFY(measurementNotes(s.shown().meta).contains("Background: " + part + "."));
        // a thick sample: said, and where; the usual film: not
        s.handle({{"cmd", "set"}, {"scans", 16}});
        run({{"cmd", "background"}}, 0);
        run({{"cmd", "measure"}}, 0);
        QVERIFY2(!s.shown().meta.contains("too_thick"), qPrintable(s.shown().meta["cut_bands"].toString()));
        s.handle({{"cmd", "sim"}, {"beam", "thick"}});
        run({{"cmd", "measure"}}, 0);
        QVERIFY2(s.shown().meta["too_thick"].toString().startsWith("Sample too thick. Bands above A "), qPrintable(bench));
        bool at698 = false;
        for (const auto& b : cutBands(s.shown())) at698 = at698 || (b.first <= 699 && b.second >= 697);
        QVERIFY2(at698, qPrintable(s.shown().meta["cut_bands"].toString()));
        qInfo() << bench << s.shown().meta["too_thick"].toString() << s.shown().meta["cut_bands"].toString();
        s.handle({{"cmd", "sim"}, {"beam", "auto"}});
    }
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
        // autosaved: raw spectrometer file, CSV, JCAMP, single channel, sidecar, day log
        const QString f = s.folder();
        for (const char* n : {"background_001.0", "background_001.csv", "polystyrene_001.0", "polystyrene_001.csv",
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
        QVERIFY(s.state()["compare"].toObject()["spectra"].toArray()[1].toObject()["scale_guessed"].toString().isEmpty());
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
        QVERIFY(!s.handle({{"cmd", "set"}, {"resolution", 1}})["ok"].toBool());   // not seen from the vendor software
        // vacuum
        r = s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(10000));
        QCOMPARE(s.state()["status"].toObject()["vacuum_sample"].toString(), QString("venting"));
        QVERIFY(s.waitIdle(30000));
        // vented: measuring is allowed (a choice, not an error); the state is kept with the background
        r = s.handle({{"cmd", "background"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(60000));
        QVERIFY(s.vacuumNote().isEmpty());   // vented background, vented sample: no note
        QVERIFY(s.handle({{"cmd", "check_signal"}, {"count", 1}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QVERIFY(s.handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "evacuate"}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QTRY_VERIFY_WITH_TIMEOUT(!s.sampleVented(), 20000);
        QVERIFY(s.vacuumNote().contains("vented"));   // vented background, evacuated sample: say so
        // Stop during a background: the scans so far are kept (as the vendor software's Stop)
        s.handle({{"cmd", "set"}, {"resolution", 4}, {"scans", 200}});
        s.handle({{"cmd", "background"}});
        QTRY_VERIFY_WITH_TIMEOUT(s.state()["progress"].toObject()["done"].toInt() >= 2, 20000);
        s.handle({{"cmd", "stop"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        QVERIFY(!s.background().meta["stopped_early"].toBool());   // not used unless asked for
        QVERIFY(s.handle({{"cmd", "stopped_background"}, {"use", true}})["ok"].toBool());
        const QJsonObject bgMeta = s.background().meta;
        QVERIFY(bgMeta["stopped_early"].toBool());
        QVERIFY(bgMeta["scans"].toInt() < 200);
        // Abort: only with confirm=true; nothing kept
        s.handle({{"cmd", "background"}});
        QTRY_VERIFY_WITH_TIMEOUT(s.state()["progress"].toObject()["done"].toInt() >= 1, 20000);
        QVERIFY(!s.handle({{"cmd", "abort"}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "abort"}, {"confirm", true}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QCOMPARE(s.state()["last_error"].toString(), QString("aborted"));
        QCOMPARE(s.background().meta, bgMeta);   // the stopped one is still the background
        QVERIFY(!s.handle({{"cmd", "abort"}, {"confirm", true}})["ok"].toBool());   // nothing running
    }

    void advancedSettings() {
        QTemporaryDir dir;
        Session s(dir.path());
        s.setSimTimeScale(0.02);
        s.setPollInterval(0);
        s.handle({{"cmd", "connect"}, {"host", "sim"}});
        QVERIFY(s.waitIdle(20000));
        const QJsonObject ch = s.state()["capabilities"].toObject()["choices"].toObject();
        QCOMPARE(ch["AQM"].toArray().size(), 3);   // the bench's list without SN
        QCOMPARE(ch["DTC"].toArray().size(), 3);
        QJsonObject r = s.handle({{"cmd", "set"}, {"detector", "0x4040"}, {"velocity", 20}, {"gain_background", -1},
                                  {"acquisition", "DN"}, {"repeat", 2}, {"repeat_delay", 1}, {"live_view", true}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(s.state()["settings"].toObject()["velocity"].toString(), QString("20.0"));
        QVERIFY(!s.handle({{"cmd", "set"}, {"acquisition", "SN"}})["ok"].toBool());
        QVERIFY(!s.handle({{"cmd", "set"}, {"source", 5}})["ok"].toBool());
        QCOMPARE(s.state()["settings"].toObject()["acquisition"].toString(), QString("DN"));   // unchanged
        // background, then a repeated sample with the live view: two files, the last one shown
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        // the sample's own gain does not need a new background
        QVERIFY(s.handle({{"cmd", "set"}, {"gain_sample", 4}})["ok"].toBool());
        QVERIFY(s.state()["background"].toObject()["matches_settings"].toBool());
        // nor the number of scans; the range does
        QVERIFY(s.handle({{"cmd", "set"}, {"scans", 7}})["ok"].toBool());
        QVERIFY(s.state()["background"].toObject()["matches_settings"].toBool());
        QVERIFY(s.handle({{"cmd", "set"}, {"low", 600}})["ok"].toBool());
        QVERIFY(!s.state()["background"].toObject()["matches_settings"].toBool());
        QVERIFY(!s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "set"}, {"low", 400}})["ok"].toBool());
        QVERIFY(s.state()["background"].toObject()["matches_settings"].toBool());
        s.handle({{"cmd", "sim"}, {"sample", true}});
        s.handle({{"cmd", "sample"}, {"name", "film"}});
        QVERIFY(s.handle({{"cmd", "measure"}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        QVERIFY(QFile::exists(s.folder() + "/film_001.csv"));
        QVERIFY(QFile::exists(s.folder() + "/film_002.csv"));
        QCOMPARE(s.state()["progress"].toObject()["runs"].toInt(), 2);
        QCOMPARE(s.shown().title, QString("film_002"));
        // the requests: REP 2 then 1, DDM=1, the sample's gain; the background with its own
        QStringList sent;
        for (const auto& en : s.log()->since(0, 100000))
            if (en.kind == "out" && en.text.contains("WRK=1&")) sent << en.text;
        QCOMPARE(sent.size(), 3);
        QVERIFY(sent[0].contains("&GNS=-1&REP=1&DDM=0&DLR=1"));
        QVERIFY(sent[1].contains("&GNS=4&REP=2&DDM=1&DLR=1"));
        QVERIFY(sent[2].contains("&GNS=4&REP=1&DDM=1&DLR=1"));
        QVERIFY(sent[1].contains("&DTC=0x4040&VEL=20.0&AQM=DN&"));
        // Check Signal: two previews, then WRK=8&ABP=-1
        QVERIFY(s.handle({{"cmd", "check_signal"}, {"count", 2}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        QCOMPARE(s.state()["check_signal"].toObject()["previews"].toInt(), 2);
        QCOMPARE(s.state()["shown"].toString(), QString("check"));
        bool left = false;
        for (const auto& en : s.log()->since(0, 100000)) left |= en.kind == "out" && en.text == "/cmd.htm?WRK=8&ABP=-1";
        QVERIFY(left);
        // and until stop
        QVERIFY(s.handle({{"cmd", "check_signal"}})["ok"].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(s.state()["check_signal"].toObject()["previews"].toInt() >= 1, 10000);
        s.handle({{"cmd", "stop"}});
        QVERIFY(s.waitIdle(10000));
        QVERIFY(s.state()["last_ok"].toBool());
    }
};

QTEST_MAIN(TestSession)
#include "test_session.moc"
