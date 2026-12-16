// Sally through the link adapter v2 (sallywire.h): the settings as the vendor software sent them on the wire
// (recorded 2026-12-14), and whole runs against the simulated bench.
#include "core/sallywire.h"
#include "core/spectrum.h"

#include <QtTest>
#include <cmath>
#include <functional>

using namespace ir;
using namespace ir::sally;

// Sally's own set-up values that matter here: the laser, the peak position, the lists (stand-ins of the same shape)
static const QByteArray kSally =
    "[APT]\nVALUES=*!10=6 mm@*!14=10 mm@*!15=12 mm@\nENABLED=1\n"
    "[DTC]\nVALUES=*!0=Test signal@*!1=DTGS@\nENABLED=1\n"
    "[SRC]\nVALUES=*!0=MIR@\nENABLED=1\n"
    "[VEL]\nVALUES=*!4=4 ;  5.0 KHz@*!6=6 ; 10.0 KHz@\nENABLED=1\n"
    "[LPF]\nVALUES=*!0=Open@*!1=16 kHz@\nENABLED=1\n"
    "[SGN]\nVALUES=*!-1=Automatic@*!0=1@*!1=2@*!2=4@*!3=8@*!4=16@\nENABLED=1\n"
    "[SNR]\nVALUES=*!0=Background Position @*!1=1@*!2=2@\nENABLED=1\n"
    "[INSTRUMENT]\nLWN=15798.0\nABP=16193\n";

static std::unique_ptr<SallyWireBench> bench(WireSimulator** sim = nullptr) {
    BoardFiles f;
    f.options = kSally;
    auto w = std::make_unique<WireSimulator>(0.002, 15798.0);
    if (sim) *sim = w.get();
    return std::make_unique<SallyWireBench>(std::move(w), f, nullptr);
}

static QMap<QString, QString> asMap(const QVector<QPair<QString, QString>>& v) {
    QMap<QString, QString> m;
    for (const auto& p : v) m[p.first] = p.second;
    return m;
}

class TestSallyWire : public QObject {
    Q_OBJECT

private slots:
    void settingsAsRecorded() {
        auto b = bench();
        ScanSettings s = b->defaults();   // Sally's experiment: DD, 4 cm-1, high limit 8000, gain x8, gain switch 350
        QVERIFY(b->validate(s, nullptr));
        s.backgroundPosition = 0;
        s.samplePosition = 1;
        auto m = asMap(b->setup(s, false, 3));
        QCOMPARE(m["SCL"], QString("7109"));
        QCOMPARE(m["SAS"], QString("4542"));
        QCOMPARE(m["SGP"], QString("3467"));
        QCOMPARE(m["SGW"], QString("175"));
        QCOMPARE(m["XAS"], QString("2"));
        QCOMPARE(m["SCM"], QString("3"));
        QCOMPARE(m["GNS"], QString("3"));
        QCOMPARE(m["APT"], QString("15"));
        QCOMPARE(m["VEL"], QString("6"));
        QCOMPARE(m["LPF"], QString("1"));
        QCOMPARE(m["SNR"], QString("0"));
        s.resolution = 16;   // recorded: SGP=801, SAS=7208, SCL=1777
        m = asMap(b->setup(s, true, 3));
        QCOMPARE(m["SCL"], QString("1777"));
        QCOMPARE(m["SAS"], QString("7208"));
        QCOMPARE(m["SGP"], QString("801"));
        QCOMPARE(m["SNR"], QString("1"));
        s.velocity = "5.0";
        s.apertureUm = 6000;
        m = asMap(b->setup(s, true, 4));
        QCOMPARE(m["VEL"], QString("4"));
        QCOMPARE(m["APT"], QString("10"));
        QCOMPARE(m["GNS"], QString("4"));
        // check signal (recorded): SAS 7096, SCL 2000, SCM 4, no gain switch, full laser
        m = asMap(b->checkSetup(b->defaults()));
        QCOMPARE(m["SAS"], QString("7096"));
        QCOMPARE(m["SCL"], QString("2000"));
        QCOMPARE(m["SCM"], QString("4"));
        QCOMPARE(m["SGP"], QString("0"));
        QCOMPARE(m["SGW"], QString("0"));
        QCOMPARE(m["XAS"], QString("2"));
    }

    void backgroundSampleAbsorbance() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QJsonObject id;
        QString e;
        QVERIFY2(b->connectBench(&id, &e), qPrintable(e));
        QCOMPARE(id["version"].toString(), QString("VSNI 66V/1.86"));
        QCOMPARE(sim->commands().value(0), QString("CHK501=0"));
        ScanSettings s = b->defaults();
        s.scans = 4;
        s.samplePosition = 1;
        std::atomic_bool stop{false};
        Bench::Run run;
        int lastDone = 0;
        Spectrum bg, smp;
        QByteArray file;
        QVERIFY2(b->measure(s, run, [&](int d, int, const BenchStatus&) { lastDone = d; }, stop, &file, &bg, &e), qPrintable(e));
        QCOMPARE(lastDone, 4);
        QCOMPARE(sim->scansStarted(), 2);   // forward-backward: two scans per start
        // the first use sends the whole set-up in the vendor's order, ending RDY, SCL, TBW, then LSO and SCL=2000
        const QStringList c = sim->commands();
        const int at = int(c.indexOf("APT=15"));
        QVERIFY(at > 0);
        QStringList order;
        for (int i = at; i < c.size(); ++i) order << c[i].section('=', 0, 0);
        QCOMPARE(order.mid(0, 11), (QStringList{"APT", "CHN", "DTC", "LPF", "SRC", "VEL", "GNS", "SGP", "SGW", "XAS", "SAS"}));
        // then the position, the mode, the gain and the gain switch again (they were sent), as recorded
        QCOMPARE(order.mid(11), (QStringList{"SNR", "SCM", "GNS", "SGP", "SGW", "RDY", "SCL", "TBW", "LSO", "SCL"}));
        QVERIFY2(std::abs(bg.meta["gain_switch_step"].toDouble() - 8) < 1.5, qPrintable(QString::number(bg.meta["gain_switch_step"].toDouble())));
        QCOMPARE(sim->settings().value("SCL"), QString("2000"));
        QVERIFY(bg.size() > 100);
        QCOMPARE(bg.ordinate, kSingleChannel);

        sim->setSample(true);
        const int before = int(sim->commands().size());
        run.sample = true;
        QVERIFY2(b->measure(s, run, {}, stop, &file, &smp, &e), qPrintable(e));
        // a sample after a background: only TST, the position, RDY, the length and TBW (as recorded)
        QStringList again;
        for (int i = before; i < sim->commands().size(); ++i) again << sim->commands()[i];
        QCOMPARE(again, (QStringList{"TST", "TST", "SNR=1", "RDY", "SCL=7109", "TBW", "LSO", "SCL=2000"}));

        Spectrum a;
        QVERIFY2(ratio(smp, bg, kAbs, &a, &e), qPrintable(e));
        auto absAt = [&](double nu) {
            int best = 0;
            for (int i = 0; i < a.size(); ++i)
                if (std::abs(a.x[i] - nu) < std::abs(a.x[best] - nu)) best = i;
            return a.y[best];
        };
        QVERIFY2(absAt(1730) > 0.3, qPrintable(QString::number(absAt(1730))));   // the simulated sample's bands
        QVERIFY2(absAt(2920) > 0.25, qPrintable(QString::number(absAt(2920))));
        QVERIFY2(std::abs(absAt(2100)) < 0.05, qPrintable(QString::number(absAt(2100))));   // and none between
    }

    void oddScanCount() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 3;
        std::atomic_bool stop{false};
        Spectrum sc;
        int lastDone = 0;
        QVERIFY2(b->measure(s, Bench::Run(), [&](int d, int, const BenchStatus&) { lastDone = d; }, stop, nullptr, &sc, &e), qPrintable(e));
        QCOMPARE(lastDone, 3);
        QCOMPARE(sim->scansStarted(), 2);
        QVERIFY(sc.size() > 100);
    }

    void checkSignal() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        std::atomic_bool stop{false};
        int n = 0;
        double peak = 0;
        int at = -1;
        QVERIFY2(b->checkSignal(b->defaults(), [&](const Spectrum& sc, double p, int point) {
            ++n;
            peak = p;
            at = point;
            QVERIFY(sc.size() > 10);
        }, stop, 3, &e), qPrintable(e));
        QCOMPARE(n, 3);
        QVERIFY(peak > 5000);
        QVERIFY2(std::abs(at - 2002) < 5, qPrintable(QString::number(at)));   // the centreburst 1001 fringes in
        QCOMPARE(sim->settings().value("SCM"), QString("4"));
    }

    void stopKeepsScansSoFar() {
        auto b = bench();
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 50;
        std::atomic_bool stop{false};
        Spectrum sc;
        int lastDone = 0;
        QVERIFY2(b->measure(s, Bench::Run(), [&](int d, int, const BenchStatus&) {
            lastDone = d;
            if (d >= 4) stop = true;
        }, stop, nullptr, &sc, &e), qPrintable(e));
        QCOMPARE(lastDone, 4);
        QCOMPARE(sc.meta["scans"].toInt(), 4);
    }

    void sampleGainDiffers() {   // a sample at x16 against a background at x8: the gain divided out (recorded: GNS=4 then)
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 2;
        s.samplePosition = 1;
        s.gainSample = 16;
        std::atomic_bool stop{false};
        Spectrum bg, smp, a;
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &bg, &e), qPrintable(e));
        Bench::Run run;
        run.sample = true;
        const int before = int(sim->commands().size());
        QVERIFY2(b->measure(s, run, {}, stop, nullptr, &smp, &e), qPrintable(e));
        QCOMPARE(sim->commands().mid(before, 4), (QStringList{"TST", "TST", "GNS=4", "SNR=1"}));
        QCOMPARE(sim->commands().value(before + 4), QString("GNS=4"));   // again after the position, as recorded
        QVERIFY2(ratio(smp, bg, kAbs, &a, &e), qPrintable(e));
        int at = 0;
        for (int i = 0; i < a.size(); ++i)
            if (std::abs(a.x[i] - 2100) < std::abs(a.x[at] - 2100)) at = i;
        QVERIFY2(std::abs(a.y[at]) < 0.05, qPrintable(QString::number(a.y[at])));
    }

    void strayBytesBetweenScans() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        sim->setStray(true);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 6;
        std::atomic_bool stop{false};
        Spectrum sc;
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(e));
        QVERIFY2(b->checkSignal(s, {}, stop, 2, &e), qPrintable(e));
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(e));
    }

    void abortDuringLastPair() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 4;
        std::atomic_bool stop{false}, abort{false};
        Bench::Run run;
        run.abort = &abort;
        Spectrum sc;
        QVERIFY(!b->measure(s, run, [&](int d, int, const BenchStatus&) { if (d == 3) abort = true; }, stop, nullptr, &sc, &e));
        QCOMPARE(e, QString("aborted"));
        QVERIFY(sc.isEmpty());
        QCOMPARE(sim->commands().mid(sim->commands().size() - 2), (QStringList{"LSO", "SCL=2000"}));
        QVERIFY(sim->bytesSent().endsWith(QByteArray("\xe0\x78\xe0", 3)));   // stopped after the forward scan
        abort = false;   // and the bench works on
        QVERIFY2(b->measure(s, run, {}, stop, nullptr, &sc, &e), qPrintable(e));
    }

    void checkSignalEnds() {   // recorded: E0 after each scan, E0 once more, no LSO (2000 fringes)
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        std::atomic_bool stop{false};
        QVERIFY2(b->checkSignal(b->defaults(), {}, stop, 2, &e), qPrintable(e));
        QVERIFY(sim->bytesSent().endsWith(QByteArray("\xe0\x78\xe0\xe0\x78\xe0\xe0", 7)));
        QVERIFY(!sim->commands().contains("LSO"));
        QCOMPARE(sim->commands().last(), QString("TBW"));
        // a measurement afterwards: the changed settings, then SCL (the bench has 2000)
        ScanSettings s = b->defaults();
        s.scans = 2;
        Spectrum sc;
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(e));
    }

    void otherModes() {   // single sided, single direction, fast return, half laser: a spectrum from each
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        std::atomic_bool stop{false};
        for (const QString& mode : {"SN", "DN", "SF", "SD", "DD"}) {
            for (double high : {8000.0, 4000.0}) {
                ScanSettings s = b->defaults();
                s.acquisition = mode;
                s.wantedHigh = high;
                s.high = 3900;
                s.scans = 3;
                QVERIFY2(b->validate(s, &e), qPrintable(e));
                const int started = sim->scansStarted();
                Spectrum sc;
                QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(mode + ": " + e));
                QCOMPARE(sim->settings().value("XAS"), QString(high > 7899 ? "2" : "6"));   // 4000: XAS 6 (cable 12-15)
                QCOMPARE(sim->scansStarted() - started, mode.endsWith('D') ? 2 : 3);
                // the source's broad band peaks near 1900 cm-1 in the simulator
                int at = 0;
                for (int i = 0; i < sc.size(); ++i)
                    if (sc.y[i] > sc.y[at]) at = i;
                QVERIFY2(sc.x[at] > 1300 && sc.x[at] < 2500, qPrintable(mode + " " + QString::number(high) + ": " + QString::number(sc.x[at])));
            }
        }
    }

    void fineResolutionRefused() {   // full laser at 1 cm-1 would start before the scanner's zero (a negative SAS)
        auto b = bench();
        ScanSettings s = b->defaults();
        s.resolution = 1;
        QString why;
        QVERIFY(!b->validate(s, &why));
        QVERIFY(why.contains("resolution"));
        s.acquisition = "SN";   // single sided at 1 cm-1 fits
        QVERIFY2(b->validate(s, &why), qPrintable(why));
    }

    void plainMessages() {   // a scan that stops: said in plain words, no bench codes; the bench works on afterwards
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.scans = 2;
        std::atomic_bool stop{false};
        Spectrum sc;
        sim->setScanCut(40);
        QVERIFY(!b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e));
        QVERIFY2(e.contains("part-way") && e.contains("40 %"), qPrintable(e));
        for (const char* code : {"TST", "LSO", "SCL", "status", "bytes"}) QVERIFY2(!e.contains(code), qPrintable(e));
        sim->setScanCut(0);
        QVERIFY(!b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e));
        QVERIFY2(e.contains("no data"), qPrintable(e));
        sim->setScanCut(100);
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(e));
    }

    void gainsWithoutAList() {   // Sally's own set-up file has no gain list: the built-in one, codes as recorded
        BoardFiles f;
        f.options = QByteArray(kSally).replace("[SGN]\nVALUES=*!-1=Automatic@*!0=1@*!1=2@*!2=4@*!3=8@*!4=16@\nENABLED=1\n", "");
        QVERIFY(!f.options.contains("SGN"));
        auto w = std::make_unique<WireSimulator>(0.0, 15798.0);
        WireSimulator* sim = w.get();
        SallyWireBench b(std::move(w), f, nullptr);
        QCOMPARE(b.choices().value("GNS").size(), 9);   // automatic, x1 ... x128
        ScanSettings s = b.defaults();
        QCOMPARE(s.gainSample, 8);
        QString e;
        QVERIFY2(b.connectBench(nullptr, &e), qPrintable(e));
        std::atomic_bool stop{false};
        QVERIFY2(b.checkSignal(s, {}, stop, 1, &e), qPrintable(e));
        QCOMPARE(sim->settings().value("GNS"), QString("3"));   // x8, as recorded
        s.gainSample = 16;
        Bench::Run run;
        run.sample = true;
        s.scans = 1;
        Spectrum sc;
        QVERIFY2(b.measure(s, run, {}, stop, nullptr, &sc, &e), qPrintable(e));
        QCOMPARE(sim->settings().value("GNS"), QString("4"));   // x16, as recorded
    }

    // status 14 (a bench fault, 12-15/16): stop at once, send nothing more, until connected again
    void fault14Halts() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        sim->setFault14("APT");
        ScanSettings s = b->defaults();
        std::atomic_bool stop{false};
        QVERIFY(!b->checkSignal(s, {}, stop, 1, &e));
        QVERIFY2(e.contains("status 14"), qPrintable(e));
        const int sent = int(sim->commands().size());
        QCOMPARE(sim->commands().last().section('=', 0, 0), QString("APT"));
        QVERIFY(!b->checkSignal(s, {}, stop, 1, &e));
        QCOMPARE(int(sim->commands().size()), sent);   // nothing more sent
    }

    // today's whole recorded session (2026-12-14, the link sniffer): the same settings in the same order must give
    // exactly the commands the vendor software sent (the simulator passes its self-test at once: TST twice, not 4x)
    void replayRecordedSession() {
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        QCOMPARE(sim->commands(), (QStringList{"CHK501=0", "VSN"}));
        std::atomic_bool stop{false};
        int from = 2;
        auto next = [&]() {
            const QStringList c = sim->commands().mid(from);
            from = int(sim->commands().size());
            return c.join(' ');
        };
        const ScanSettings d = b->defaults();
        auto run = [&](bool sample, const std::function<void(ScanSettings&)>& change, int scans = 8) {
            ScanSettings s = d;
            s.scans = scans;
            s.samplePosition = 1;
            change(s);
            Bench::Run r;
            r.sample = sample;
            Spectrum sc;
            QVERIFY2(b->measure(s, r, {}, stop, nullptr, &sc, &e), qPrintable(e));
        };
        ScanSettings cs = d;
        cs.samplePosition = 1;
        QVERIFY2(b->checkSignal(cs, {}, stop, 3, &e), qPrintable(e));
        QCOMPARE(next(), QString("TST TST APT=15 CHN=1 DTC=1 LPF=1 SRC=0 VEL=6 GNS=3 SGP=0 SGW=0 XAS=2 SAS=7096 SNR=1 SCM=4 "
                                 "GNS=3 SGP=0 SGW=0 RDY SCL=2000 TBW"));
        run(false, [](ScanSettings&) {});
        QCOMPARE(next(), QString("TST TST SGP=3467 SGW=175 SAS=4542 SNR=0 SCM=3 SGP=3467 SGW=175 RDY SCL=7109 TBW LSO SCL=2000"));
        run(true, [](ScanSettings&) {});
        QCOMPARE(next(), QString("TST TST SNR=1 RDY SCL=7109 TBW LSO SCL=2000"));
        run(false, [](ScanSettings& s) { s.resolution = 16; });
        QCOMPARE(next(), QString("TST TST SGP=801 SAS=7208 SNR=0 SGP=801 SGW=175 RDY SCL=1777 TBW"));
        run(true, [](ScanSettings& s) { s.resolution = 16; });
        QCOMPARE(next(), QString("TST TST SNR=1 RDY TBW"));
        run(false, [](ScanSettings& s) { s.velocity = "5.0"; });
        QCOMPARE(next(), QString("TST TST VEL=4 SGP=3467 SAS=4542 SNR=0 SGP=3467 SGW=175 RDY SCL=7109 TBW LSO SCL=2000"));
        run(true, [](ScanSettings& s) { s.velocity = "5.0"; });
        QCOMPARE(next(), QString("TST TST SNR=1 RDY SCL=7109 TBW LSO SCL=2000"));
        run(false, [](ScanSettings&) {});
        QCOMPARE(next(), QString("TST TST VEL=6 SNR=0 RDY SCL=7109 TBW LSO SCL=2000"));
        run(true, [](ScanSettings&) {}, 16);
        QCOMPARE(next(), QString("TST TST SNR=1 RDY SCL=7109 TBW LSO SCL=2000"));
        run(false, [](ScanSettings& s) { s.apertureUm = 6000; });
        QCOMPARE(next(), QString("TST TST APT=10 SNR=0 RDY SCL=7109 TBW LSO SCL=2000"));
        run(true, [](ScanSettings& s) { s.apertureUm = 6000; });
        QCOMPARE(next(), QString("TST TST SNR=1 RDY SCL=7109 TBW LSO SCL=2000"));
        run(false, [](ScanSettings&) {});
        QCOMPARE(next(), QString("TST TST APT=15 SNR=0 RDY SCL=7109 TBW LSO SCL=2000"));
        run(true, [](ScanSettings& s) { s.gainSample = 16; });
        QCOMPARE(next(), QString("TST TST GNS=4 SNR=1 GNS=4 RDY SCL=7109 TBW LSO SCL=2000"));
        run(false, [](ScanSettings&) {});
        QCOMPARE(next(), QString("TST TST GNS=3 SNR=0 GNS=3 RDY SCL=7109 TBW LSO SCL=2000"));
        // a 16-scan sample stopped after 9 scans: four pairs, a lone forward scan, E0, then the normal end
        const QByteArray before = sim->bytesSent();
        {
            ScanSettings s = d;
            s.scans = 16;
            s.samplePosition = 1;
            Bench::Run r;
            r.sample = true;
            Spectrum sc;
            QVERIFY2(b->measure(s, r, [&](int done, int, const BenchStatus&) { if (done == 9) stop = true; }, stop, nullptr, &sc, &e), qPrintable(e));
            stop = false;
            QCOMPARE(sc.meta["scans"].toInt(), 9);
        }
        QCOMPARE(next(), QString("TST TST SNR=1 RDY SCL=7109 TBW LSO SCL=2000"));
        QCOMPARE(sim->bytesSent().mid(before.size()), QByteArray("\xe0\x78\xe0\x78\xe0\x78\xe0\x78\xe0\x78\xe0", 11));
        // aborted (position 2): the same end, nothing kept
        {
            ScanSettings s = d;
            s.scans = 16;
            s.samplePosition = 2;
            std::atomic_bool abort{false};
            Bench::Run r;
            r.sample = true;
            r.abort = &abort;
            Spectrum sc;
            QVERIFY(!b->measure(s, r, [&](int done, int, const BenchStatus&) { if (done == 9) abort = true; }, stop, nullptr, &sc, &e));
            QCOMPARE(e, QString("aborted"));
        }
        QCOMPARE(next(), QString("TST TST SNR=2 RDY SCL=7109 TBW LSO SCL=2000"));
    }

    void automaticGain() {   // one 2000-fringe scan at gain 1 first, then the run at the gain found
        WireSimulator* sim = nullptr;
        auto b = bench(&sim);
        QString e;
        QVERIFY2(b->connectBench(nullptr, &e), qPrintable(e));
        ScanSettings s = b->defaults();
        s.gainBackground = -1;
        s.scans = 2;
        QVERIFY2(b->validate(s, &e), qPrintable(e));
        std::atomic_bool stop{false};
        Spectrum sc;
        QVERIFY2(b->measure(s, Bench::Run(), {}, stop, nullptr, &sc, &e), qPrintable(e));
        const QStringList c = sim->commands();
        QVERIFY(c.contains("GNS=0"));
        QVERIFY(c.contains("SCM=4"));   // the search single direction
        const int run = int(c.lastIndexOf("SCM=3"));
        QVERIFY(run > c.indexOf("GNS=0"));
        // the simulator's peak at gain 1 is ~1500 of 32768: gain x16 (step 4) brings it to about 0.73 of full scale
        QCOMPARE(sim->settings().value("GNS"), QString("4"));
        QCOMPARE(sc.meta["gain"].toDouble(), 16.0);        // as recorded on the cable 12-15: after the search's TBW, TST TST again; the position not sent again
        const int search = int(c.indexOf("TBW", c.indexOf("GNS=0")));
        QCOMPARE(c.mid(search + 1, 2), (QStringList{"TST", "TST"}));
        for (int i = search + 1; i < c.size(); ++i) QVERIFY2(!c[i].startsWith("SNR="), qPrintable(c[i]));
        // the same gain step from the peak seen on Sally (128 at gain 1 -> GNS=7)
        QCOMPARE(SallyBench::autoGain(128 / 32768.0, 9), 7);
    }

    void gainSwitchUndone() {
        QVector<double> v(1000, 1.0);
        for (int i = 0; i < 1000; ++i) v[i] = (i < 400 || i >= 600) ? 8.0 * std::sin(i * 0.7) : std::sin(i * 0.7) * 1.1;
        const double r = SallyWireBench::undoGainSwitch(&v, 400, 200, 8);
        QVERIFY2(r > 5, qPrintable(QString::number(r)));
        QVERIFY(std::abs(v[100] - std::sin(100 * 0.7)) < 0.05);   // (about the sweep's mean)
        // with a DC level: still found, and the wings brought down around it
        QVector<double> d(1000);
        for (int i = 0; i < 1000; ++i) d[i] = 500 + ((i < 400 || i >= 600) ? 8.0 : 1.0) * std::sin(i * 0.7);
        QVERIFY(SallyWireBench::undoGainSwitch(&d, 400, 200, 8) > 5);
        QVERIFY(std::abs(d[100] - (500 + std::sin(100 * 0.7))) < 0.1);
        // the window louder than the wings (a centreburst): never divided
        QVector<double> c(1000);
        for (int i = 0; i < 1000; ++i) c[i] = ((i >= 400 && i < 600) ? 10.0 : 1.0) * std::sin(i * 0.7);
        QCOMPARE(SallyWireBench::undoGainSwitch(&c, 400, 200, 8), 0.0);
        QVector<double> flat(1000);
        for (int i = 0; i < 1000; ++i) flat[i] = std::sin(i * 0.7);
        QCOMPARE(SallyWireBench::undoGainSwitch(&flat, 400, 200, 8), 0.0);   // no step: left alone
    }
};

QTEST_GUILESS_MAIN(TestSallyWire)
#include "test_sallywire.moc"
