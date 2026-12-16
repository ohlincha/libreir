// Harry driver: allowlist, status page, and full measurements against the simulator.
#include "core/harry.h"

#include <QtTest>
#include <cmath>

using namespace ir;

// the simulator, with every request kept
class Recorder : public HttpTransport {
public:
    explicit Recorder(std::shared_ptr<HarrySimulator> sim) : m_inner(std::move(sim)) {}
    bool get(const QString& pq, QByteArray* body, QString* type, int ms, QString* e) override {
        sent << pq;
        return m_inner.get(pq, body, type, ms, e);
    }
    QString describe() const override { return "recorder"; }
    bool isSimulated() const override { return true; }
    QStringList sent;

private:
    SimHttpTransport m_inner;
};

static QString statValue(HarrySimulator& sim, const char* id) {
    QString type;
    int st;
    return harry::parseStatus(sim.handle("/stat.htm", &type, &st)).value(id);
}

class TestHarry : public QObject {
    Q_OBJECT
private slots:
    void diagnosticsPage() {   // Harry's structure (synthetic text): names inside links, multi-line cells
        const QByteArray html = "<TABLE>\n<TR><TD ID=DIAG_SCN><A HREF=\"/diag_scan.htm\">\nScanner</A></TD>\n"
                                "<TD BGCOLOR=#8FBC8F>OK</TD></TR>\n<TR><TD ID=DIAG_SRC><A HREF=\"/diag_SRC.htm\">\nIR Source"
                                "</A></TD>\n<TD BGCOLOR=#FF0000>not OK</TD></TR>\n</TABLE>";
        const QJsonObject d = ir::harry::parseDiagnostics(html);
        QCOMPARE(d.size(), 2);
        QCOMPARE(d["Scanner"].toString(), QStringLiteral("OK"));
        QCOMPARE(d["IR Source"].toString(), QStringLiteral("not OK"));
    }
    void allowlist() {
        QString why;
        // The vendor software's own requests (2026-12-01)
        const QString recorded = "/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=103"
                                 "&LPF=10.0&HPF=1&BMS=1&APT=0x1F40&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000"
                                 "&PHR=32.000000&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=10&RDX=0"
                                 "&FSS=0&TSR=256&GNS=1&REP=1&DDM=0&DLR=0";
        ScanSettings s;   // that day's experiment: gain x1, no display during measurement (defaults now: auto, display)
        s.gainSample = s.gainBackground = 1;
        s.liveView = false;
        QCOMPARE(harry::measureRequest(s), recorded);
        QVERIFY2(harry::checkRequest(recorded, &why), qPrintable(why));
        s.resolution = 2; s.apertureUm = 4000; s.scans = 20;
        QVERIFY(harry::checkRequest(harry::measureRequest(s), &why));
        for (const char* ok : {"/stat.htm", "/opuslinks.htm", "/cmd.htm?WRK=8&BRK=2", "/cmd.htm?WRK=8&UNI=VAC%3d4",
                               "/cfg.htm?UTC=1796112536&TIZ=3600&DAL=0&IAM=DCG9YQ4J", "/w3860269.0", "/cmd.htm?WRK=8&UNI=ITC%3d1"})
            QVERIFY2(harry::checkRequest(ok, &why), ok);
        for (const char* no : {"/cmd.htm?WRK=8&BRK=1" /* Abort: only the operator's */, "/cmd.htm?WRK=8&UNI=VAC%3d3", "/rep.htm",
                               "/cmd.htm?WRK=1&RES=1.000000", "/../etc/passwd", "/w1.0x"})
            QVERIFY2(!harry::checkRequest(no, &why), no);
        s.resolution = 1;
        QVERIFY(!harry::checkRequest(harry::measureRequest(s), &why));   // not seen from the vendor software
    }

    void statusPage() {
        const QByteArray recorded = "<TR><TD>IStatus</TD><TD ID=MSTCO>SCN</TD></TR><TR><TD>#Rest Scans</TD><TD ID=SRSC>7</TD></TR>"
                                    "<TR><TD>#Pressure Sample Comp</TD><TD ID=PRESSM>1010</TD></TR>"
                                    "<TR><TD>#Status Sample Comp</TD><TD ID=STPRESSM>257</TD></TR>";
        const auto m = harry::parseStatus(recorded);
        QCOMPARE(m.value("MSTCO"), QString("SCN"));
        QCOMPARE(m.value("SRSC"), QString("7"));
        QCOMPARE(vacuumText(257), QString("venting"));
        QCOMPARE(vacuumText(2), QString("evacuated"));
    }

    void measureOnSimulator() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.02);
        SimHttpTransport io(sim);
        HarryDriver d(&io);
        QJsonObject id;
        QString e;
        QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
        QCOMPARE(id["instrument"].toString(), QString("VERTEX 80V"));
        ScanSettings s;
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum bg, smp, ab;
        int lastDone = -1;
        QVERIFY2(d.measure(s, [&](int done, int, const BenchStatus&) { lastDone = done; }, stop, &file, &bg, &e), qPrintable(e));
        QVERIFY(lastDone >= 0);
        QCOMPARE(bg.size(), 1866);   // 399.24 .. 3996.24 cm-1 at 4 cm-1, as the vendor software
        sim->setSample(true);
        QVERIFY2(d.measure(s, nullptr, stop, &file, &smp, &e), qPrintable(e));
        QVERIFY2(ratio(smp, bg, kAbs, &ab, &e), qPrintable(e));
        // the film's strongest bands come out where they were put
        double x, y;
        QVERIFY(strongestBand(ab, &x, &y, 650, 750));
        QVERIFY2(std::abs(x - 698) < 4 && y > 1.5, qPrintable(QStringLiteral("%1 %2").arg(x).arg(y)));   // a 38 um film: near opaque
        QVERIFY(strongestBand(ab, &x, &y, 1560, 1640));   // an unsaturated band: its height as put
        QVERIFY2(std::abs(x - 1601) < 3 && y > 0.4 && y < 0.7, qPrintable(QStringLiteral("%1 %2").arg(x).arg(y)));
        QVERIFY(strongestBand(ab, &x, &y, 1400, 1550));
        QVERIFY2(std::abs(x - 1493) < 4, qPrintable(QString::number(x)));
        // vacuum: vent the sample room
        QVERIFY(d.vacuum(5, &e));
        BenchStatus st;
        QVERIFY(d.status(&st, &e));
        QCOMPARE(vacuumText(st.vacuumSample), QString("venting"));
        QVERIFY(!d.vacuum(3, &e));
    }

    void connectReadsLists() {
        auto sim = std::make_shared<HarrySimulator>();
        SimHttpTransport io(sim);
        HarryDriver d(&io);
        QJsonObject id;
        QString e;
        QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
        const Choices offered = harry::offeredChoices(d.choices());
        QCOMPARE(d.choices().value("AQM").size(), 4);   // the bench lists SN
        QCOMPARE(offered.value("AQM").size(), 3);       // LibreIR offers what the vendor software sent
        QCOMPARE(offered.value("DTC").size(), 3);
        QCOMPARE(offered.value("DTC")[1].name, QString("RT-DLaTGS [Internal Pos.1]"));
    }

    void stopKeepsScansSoFar() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.05);
        Recorder io(sim);
        HarryDriver d(&io);
        ScanSettings s;
        s.scans = 100;
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum sc;
        QString e;
        QVERIFY2(d.measure(s, [&](int done, int, const BenchStatus&) { if (done >= 3) stop = true; }, stop, &file, &sc, &e),
                 qPrintable(e));
        QVERIFY(io.sent.contains("/cmd.htm?WRK=8&BRK=2"));
        QVERIFY(!io.sent.contains("/cmd.htm?WRK=8&BRK=1"));
        QVERIFY(sc.meta["stopped_early"].toBool());
        QVERIFY2(sc.meta["scans"].toInt() >= 3 && sc.meta["scans"].toInt() < 100, qPrintable(QString::number(sc.meta["scans"].toInt())));
        QCOMPARE(sc.size(), 1866);
    }

    void abortOnlyWhenAsked() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.05);
        Recorder io(sim);
        HarryDriver d(&io);
        ScanSettings s;
        s.scans = 100;
        std::atomic_bool stop{false}, abort{false};
        HarryDriver::Run run;
        run.abort = &abort;
        QByteArray file;
        Spectrum sc;
        QString e;
        QVERIFY(!d.measure(s, run, [&](int done, int, const BenchStatus&) { if (done >= 2) abort = true; }, stop, &file, &sc, &e));
        QCOMPARE(e, QString("aborted"));
        QCOMPARE(io.sent.count("/cmd.htm?WRK=8&BRK=1"), 1);   // once, not retried
        QVERIFY(statValue(*sim, "DAFI").isEmpty());            // nothing kept
    }

    void liveViewAndMinutes() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.1);
        Recorder io(sim);
        HarryDriver d(&io);
        ScanSettings s;
        s.liveView = true;
        s.minutes = 0.2;   // 12 s: 14 scans at 4 cm-1, 10 kHz
        HarryDriver::Run run;
        run.sample = true;
        QList<int> seen;
        run.live = [&](const Spectrum& live, int n) {
            QCOMPARE(live.size(), 1866);
            seen << n;
        };
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum sc, bg;
        QString e;
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QVERIFY(io.sent.contains(harry::measureRequest(s, true, 1)));
        QVERIFY(harry::measureRequest(s, true, 1).contains("&SOT=1&MIN=0.200000&RDX=0&FSS=0&TSR=256&GNS=-1&REP=1&DDM=1&"));
        QVERIFY2(seen.size() >= 3, qPrintable(QString::number(seen.size())));
        QVERIFY(seen.first() < seen.last());
        QCOMPARE(sc.meta["scans"].toInt(), 14);
        // progress files are the average so far: the live single channel is on the result's scale
        s.liveView = false;
        s.minutes = 0;
        QVERIFY(d.measure(s, nullptr, stop, &file, &bg, &e));
        Spectrum live;
        run.live = [&](const Spectrum& x, int) { live = x; };
        s.liveView = true;
        QVERIFY(d.measure(s, run, nullptr, stop, &file, &sc, &e));
        QVERIFY(!live.isEmpty());
        QVERIFY2(std::abs(live.y[900] / sc.y[900] - 1) < 0.05, qPrintable(QString::number(live.y[900] / sc.y[900])));
    }

    void checkSignal() {
        auto sim = std::make_shared<HarrySimulator>();
        sim->setTimeScale(0.05);
        Recorder io(sim);
        HarryDriver d(&io);
        ScanSettings s;
        std::atomic_bool stop{false};
        int n = 0;
        double peak = 0;
        QString e;
        QVERIFY2(d.checkSignal(s, [&](const Spectrum& sc, double p, int) { ++n; peak = p; QVERIFY(sc.size() > 100); }, stop, 2, &e),
                 qPrintable(e));
        QCOMPARE(n, 2);
        QVERIFY(peak > 100);
        QCOMPARE(io.sent.count(harry::checkSignalRequest(s)), 2);
        QCOMPARE(io.sent.last(), QString("/cmd.htm?WRK=8&ABP=-1"));   // leaving it, as the vendor software 6.5
        for (const QString& r : io.sent) QVERIFY(!r.contains("BRK="));
    }

    void emulatorFixes() {
        // an earlier result that was never fetched is not offered as the next run's (the vendor software 6.5 got a stale file)
        HarrySimulator sim;
        sim.setTimeScale(0.01);
        QString type;
        int st;
        sim.handle(harry::measureRequest(ScanSettings()), &type, &st);
        QTRY_VERIFY_WITH_TIMEOUT(statValue(sim, "DAFI").startsWith('w'), 5000);
        sim.handle(harry::measureRequest(ScanSettings()), &type, &st);
        QVERIFY(statValue(sim, "DAFI").isEmpty());
        // Stop during a measurement: the scans so far as the result (the vendor software 6.5 got none from the emulator)
        ScanSettings s;
        s.scans = 200;
        sim.handle(harry::measureRequest(s), &type, &st);
        QTest::qWait(60);
        sim.handle("/cmd.htm?WRK=8&BRK=2", &type, &st);
        const QString dafi = statValue(sim, "DAFI");
        QVERIFY(dafi.startsWith('w'));
        SpecFile f;
        QString e;
        QVERIFY(parseSpecFile(sim.handle("/" + dafi, &type, &st), &f, &e));
        QVERIFY(f.param("NSS", specfile::kAcquisition).toInt() < 200);
    }
};

QTEST_MAIN(TestHarry)
#include "test_harry.moc"
