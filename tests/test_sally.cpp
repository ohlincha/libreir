// Sally: the owner's files (synthetic stand-ins here), option lists, parameter blocks, and the boot against the simulator.
#include "core/sally.h"
#include "core/session.h"
#include "core/sallybench.h"

#include <QTemporaryDir>
#include <QtEndian>
#include <cstring>
#include <QtTest>

using namespace ir;
using namespace ir::sally;

static void writeFile(const QString& path, const QByteArray& b) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(b);
}

static const QByteArray kOptions =
    "[APT]\r\nVALUES=*!0=0.25mm@*!14=10 mm@*!15=12 mm@\r\nENABLED=1\r\n"
    "[DTC]\r\nVALUES=*!0=Test Ramp@*!1=DTGS@!2=MCT@\r\nENABLED=1\r\n"
    "[PLL]\r\nENABLED=0\r\n"
    "[CHN]\r\nVALUES=*!0=Closed@*!1=Front@!5=External@*5=Microscope here@\r\nENABLED=1\r\n"
    "[SNR]\r\nVALUES=*!0=Background Position @*!1=1@*!2=2@*!15=15@!16=16@\r\nENABLED=1\r\n"
    "[INSTRUMENT]\r\nLWN=15798.15\r\n[CALIB]\r\nENABLED=1\r\n1=15799.710000\r\n";

class TestSally : public QObject {
    Q_OBJECT

    QTemporaryDir dir;
    void makeFiles() {
        // stand-ins with the same shapes: a program of 300 bytes, two firmware files, an option list
        QByteArray prog(300, '\0');
        prog[0] = 55;
        for (int i = 1; i < prog.size(); ++i) prog[i] = char(i * 7);
        writeFile(dir.filePath("OS2ACQ.T84"), prog);
        writeFile(dir.filePath("PCI66V.016"), "2\r\nUIB2.08\r\nUIB2.09\r\nPCI66V.016\r\n:00000001FF\r\n");
        writeFile(dir.filePath("Pci66.016"), "1\r\nUIB1.00\r\nPCI66.016\r\n:00000001FF\r\n");
        writeFile(dir.filePath("Bench.nti"), kOptions);
    }

private slots:
    void files() {
        BoardFiles f;
        QString why;
        QVERIFY(!readBoardFiles(dir.filePath("none"), "Bench", &f, &why));
        QVERIFY(why.contains("does not exist"));
        QVERIFY(!readBoardFiles(dir.path(), "Bench", &f, &why));
        QVERIFY(why.contains("os2acq.t84"));
        makeFiles();
        writeFile(dir.filePath("bench.NTA"), "[APT]\r\nVALUES=*!15=12 mm@\r\nENABLED=1\r\n");
        QVERIFY2(readBoardFiles(dir.path(), "Bench", &f, &why), qPrintable(why));
        QVERIFY(f.complete());
        QCOMPARE(f.bootName, QString("OS2ACQ.T84"));
        QCOMPARE(f.firmware.size(), 2);
        QCOMPARE(f.optionsName, QString("bench.NTA"));   // the set-up lists win over the plain ones
        QFile::remove(dir.filePath("bench.NTA"));
        QCOMPARE(firmwareFor(f, "UIB2.09"), QString("PCI66V.016"));
        QCOMPARE(firmwareFor(f, "UIB1.00"), QString("Pci66.016"));
        QVERIFY(firmwareFor(f, "UIB3.00").isEmpty());
        QCOMPARE(benchVersion("\rIFS 66 EPR VSN UIB2.09 ok"), QString("UIB2.09"));
    }

    void options() {
        const auto lists = parseOptions(kOptions);
        QCOMPARE(lists["CHN"].items.size(), 4);
        QCOMPARE(lists["CHN"].items[3].code, QString("5"));   // a name added on the PC (no '!')
        QVERIFY(lists["CHN"].items[3].offered);
        QCOMPARE(lists["APT"].items.size(), 3);
        QCOMPARE(lists["APT"].items[1].code, QString("14"));
        QCOMPARE(lists["APT"].items[1].name, QString("10 mm"));
        QVERIFY(!lists["DTC"].items[2].offered);
        const Choices c = offeredChoices(lists);
        QVERIFY(!c.contains("PLL"));   // not enabled
        QCOMPARE(c["CHN"].size(), 3);
        const LaserSetup l = laserSetup(kOptions);
        QCOMPARE(l.wavenumber, 15798.15);
        QCOMPARE(l.forChannel(1), 15799.71);
        QCOMPARE(l.forChannel(0), 15798.15);
        QCOMPARE(c["DTC"].size(), 2);
    }

    void params() {
        const QVector<Param> p{{"APT", 15}, {"CHN", 1}, {"SAS", 7842}};
        const QByteArray b = encodeParams(p);
        QCOMPARE(b.size(), 3 * 12 + 8);
        QCOMPARE(b.left(12).toHex(), QByteArray("41505400000002000f000000"));   // name4, type2, len2, value4 (as recorded)
        bool ok = false;
        const auto back = decodeParams(b, &ok);
        QVERIFY(ok);
        QCOMPARE(back.size(), 3);
        QCOMPARE(back[2].name, QByteArray("SAS"));
        QCOMPARE(back[2].value, 7842);
    }

    void header() {
        DataHeader h;
        h.points = 1868;
        h.firstX = 3999.64;
        h.lastX = 399.19;
        h.laser = 15798;
        const QByteArray b = h.encode();
        QCOMPARE(b.size(), 0x98);
        DataHeader g;
        QVERIFY(DataHeader::decode(b, &g));
        QCOMPARE(g.points, 1868);
        QCOMPARE(g.firstX, 3999.64);
        QCOMPARE(g.laser, 15798.0);
    }

    void bootAgainstSimulator() {
        makeFiles();
        BoardFiles f;
        QString why, version;
        QVERIFY(readBoardFiles(dir.path(), "Bench", &f, &why));
        BoardSimulator sim;
        sim.setMemoryMB(4);
        Driver d(&sim);
        QStringList notes;
        QVERIFY2(d.boot(f, &version, &why, [&](const QString& n) { notes << n; }), qPrintable(why));
        QCOMPARE(d.memoryMB(), 4);
        QCOMPARE(version, QString("UIB2.09"));
        QVERIFY(sim.booted());
        QCOMPARE(sim.firmwareReceived(), QString("PCI66V.016"));
        QCOMPARE(notes.size(), 3);
        QString reply;
        QVERIFY(d.benchCommand("CHK501=0", &reply, &why));
        QCOMPARE(sim.benchCommands(), QStringList{"CHK501=0"});
        QStringList m;
        sim.addMessage("APT 14");
        sim.addMessage("OK");
        QVERIFY(d.messages(&m, &why));
        QCOMPARE(m, (QStringList{"APT 14", "OK"}));
        QVERIFY(d.messages(&m, &why));
        QCOMPARE(m.size(), 2);   // none new
    }

    // the board's answers as its program gives them (emulated): no result is an empty da; advice for known messages
    void boardAnswers() {
        BoardSimulator sim;
        Driver d(&sim);
        QString why, version;
        makeFiles();
        BoardFiles f;
        QVERIFY(readBoardFiles(dir.path(), "Bench", &f, &why));
        QVERIFY2(d.boot(f, &version, &why), qPrintable(why));
        DataHeader h;
        QVector<float> y;
        QVERIFY2(d.readData(&h, &y, &why), qPrintable(why));
        QCOMPARE(h.points, 0);
        QVERIFY(y.isEmpty());
        QVERIFY(adviceFor("ERROR 2: Laser A missing").contains("laser"));
        QVERIFY(adviceFor("Data overrun in 3 blocks").contains("velocity"));
        QVERIFY(adviceFor("APT 14").isEmpty());
    }

    void dataRead() {
        BoardSimulator sim;
        Driver d(&sim);
        QString why, version;
        makeFiles();
        BoardFiles f;
        QVERIFY(readBoardFiles(dir.path(), "Bench", &f, &why));
        QVERIFY(d.boot(f, &version, &why));
        QVERIFY(d.tag(TagStartA, &why));
        qint32 ready = 0;
        QVERIFY(d.tag(TagDataReady, &why) && d.readWord(&ready, &why));
        QCOMPARE(ready, 1);
        DataHeader h;
        QVector<float> y;
        QVERIFY2(d.readData(&h, &y, &why), qPrintable(why));
        QCOMPARE(y.size(), h.points);
        QVERIFY(h.points > 1800 && h.points < 1900);   // 4000-400 cm-1 at 1.93 cm-1
        QVERIFY(h.firstX > h.lastX);
    }

    // the session on the simulated Sally (no owner's files: the simulator's stand-ins)
    void sessionOnSimulator() {
        QTemporaryDir data;
        Session s(data.path());
        s.setPollInterval(0);
        s.setSimTimeScale(0.002);
        QJsonObject r = s.handle({{"cmd", "connect"}, {"host", "sally-sim"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(20000));
        QVERIFY2(s.isConnected(), qPrintable(s.state()["last_error"].toString()));
        const QJsonObject st = s.state();
        QCOMPARE(st["instrument"].toString(), QString("sally"));
        QCOMPARE(st["identity"].toObject()["instrument"].toString(), QString("Sally"));
        QCOMPARE(st["settings"].toObject()["aperture_um"].toInt(), 12000);   // Sally's defaults, LibreIR's units
        const QJsonArray apt = st["capabilities"].toObject()["choices"].toObject()["APT"].toArray();
        QCOMPARE(apt.size(), 16);
        QCOMPARE(apt.last().toObject()["code"].toString(), QString("12000"));
        QVERIFY(!s.handle({{"cmd", "set"}, {"aperture_um", 11000}})["ok"].toBool());   // not one of the bench's
        QVERIFY(s.handle({{"cmd", "set"}, {"aperture_um", 10000}, {"gain_background", 8}, {"gain_sample", 8}})["ok"].toBool());
        r = s.handle({{"cmd", "background"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        s.handle({{"cmd", "sim"}, {"sample", true}});
        r = s.handle({{"cmd", "measure"}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
        const Spectrum a = s.shown();
        QCOMPARE(a.ordinate, kAbs);
        double x, y;
        QVERIFY(strongestBand(a, &x, &y, 1470, 1520));   // the test film's (polystyrene) band at 1493 cm-1
        QVERIFY2(std::abs(x - 1493) < 4, qPrintable(QString::number(x)));
        QVERIFY2(y > 0.3, qPrintable(QString::number(y)));
        // automatic gain: the one-scan search first
        QVERIFY(s.handle({{"cmd", "set"}, {"gain_background", -1}})["ok"].toBool());
        s.handle({{"cmd", "background"}});
        QVERIFY(s.waitIdle(30000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
    }

    void order() {
        // the commands in the vendor software's order (seen 2026-12-08: connect, then a background and a sample with
        // the automatic gain)
        auto sim = std::make_unique<BoardSimulator>();
        BoardSimulator* board = sim.get();
        QString e;
        BoardFiles f;
        f.boot = QByteArray(200, '\x37');
        f.firmware.insert("fw", "1\r\nUIB2.09\r\nfw\r\n:00000001FF\r\n");
        f.options = kOptions;
        SallyBench b(std::move(sim), f, nullptr);
        QJsonObject id;
        QVERIFY2(b.connectBench(&id, &e), qPrintable(e));
        // boot: 6 (memory), d3 (version), df, 1 (firmware), 64, d4; then the connect: d3 df 6b e1
        QCOMPARE(board->tags().join(' '), QString("6 d3 df 1 64 d4 d3 df 6b e1"));
        board->clearTags();
        ScanSettings s = b.defaults();
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum sc;
        Bench::Run run;
        run.sample = false;
        // the bench dialogue the board passes on (seen on Sally) is not a message for the operator; a fault text is
        board->addMessage("SCL=2000\r");
        board->addMessage("STA 00  ");
        board->addMessage("STA 00 ANS TST0 ");
        board->addMessage("No pressure");
        QVERIFY2(b.measure(s, run, {}, stop, &file, &sc, &e), qPrintable(e));
        QCOMPARE(b.operatorMessages().size(), 1);
        QVERIFY(b.operatorMessages().first().startsWith("No pressure ("));
        QCOMPARE(board->tags().join(' '),
                 QString("de de 12 6 2 3 4 dc e1 6f d4 e1 79 68 e1 dc de c9 67 de 12 6 66 2 3 4 dc e1 6f d4 de e1 79 7f de e1 "
                         // as on Sally: the interferogram (d9 bit 2), then, idle, 0x7b and the single channel (bit 1)
                         "dc d9 de cb de e1 dc d9 de 7b d9 da de e1 dc d9"));
        board->clearTags();
        run.sample = true;
        QVERIFY2(b.measure(s, run, {}, stop, &file, &sc, &e), qPrintable(e));
        QCOMPARE(board->tags().join(' '),
                 QString("de de 12 6 2 3 4 dc e1 6f d4 e1 79 68 e1 dc de c9 de 12 6 2 3 4 dc e1 6f d4 de e1 79 68 de e1 "
                         // as on Sally: interferogram, phase, single channel, absorbance (d9 bits 2, 0x10, 4, 0x20)
                         "dc d9 de cb de e1 dc d9 de cd de e1 dc d9 de db de e1 dc d9 de cc de e1 dc d9"));
        // a fixed gain: no search, the run straight away (recorded with gain x1, GNS 0)
        board->clearTags();
        s.gainSample = 1;
        QVERIFY2(b.measure(s, run, {}, stop, &file, &sc, &e), qPrintable(e));
        QCOMPARE(board->tags().join(' '), QString("de de 12 6 2 3 4 dc e1 6f d4 de e1 79 68 de e1 dc d9 de cb de e1 dc d9 de cd de e1 dc d9 de db de e1 "
                         "dc d9 de cc de e1 dc d9"));
        // a background with a fixed gain: de 67 de, then the run (seen on Sally and in the VM)
        board->clearTags();
        s.gainBackground = 8;
        run.sample = false;
        QVERIFY2(b.measure(s, run, {}, stop, &file, &sc, &e), qPrintable(e));
        QVERIFY2(board->tags().join(' ').startsWith("de 67 de 12 6 66 2 3 4 dc e1 6f d4 de e1 79 7f de e1"), qPrintable(board->tags().join(' ')));
        run.sample = true;
        // check signal, two cycles (seen: de, then per cycle the blocks with the display block 7, ..., de da de)
        board->clearTags();
        int previews = 0;
        QVERIFY2(b.checkSignal(s, [&](const Spectrum& c, double peak, int) {
                     ++previews;
                     QVERIFY(c.x.size() > 100);
                     QVERIFY(peak > 0);
                 }, stop, 2, &e), qPrintable(e));
        QCOMPARE(previews, 2);
        const QString cycle = "12 6 2 3 4 7 dc e1 6f d4 de e1 79 68 de e1 dc d9 de da de";
        QCOMPARE(board->tags().join(' '), "de " + cycle + " " + cycle);
        const auto c = b.checkRound(s);
        QCOMPARE(qFromLittleEndian<qint32>(c.acquisition.constData() + 0x24), -1);
        QCOMPARE(qFromLittleEndian<qint32>(c.acquisition.constData() + 0x10), 2000);
        QCOMPARE(qFromLittleEndian<qint32>(c.processing.constData() + 0x04), 2048);
        QCOMPARE(c.display.toHex(), QByteArray("0000000000000000bf010000060100000000000000000000000000000000f03f000000000040af40000000000000f0bf"));
    }

    void stopAndAbort() {
        // polling as recorded with a slow run: dc d9 de de e1 ...; Stop: one 0x69 after the two de's, then the result;
        // Abort: 0x8d after each de until the board is idle, no result
        auto sim = std::make_unique<BoardSimulator>();
        BoardSimulator* board = sim.get();
        BoardFiles f;
        f.options = kOptions;
        f.boot = QByteArray(200, '\x37');
        f.firmware.insert("fw", "1\r\nUIB2.09\r\nfw\r\n:00000001FF\r\n");
        SallyBench b(std::move(sim), f, nullptr);
        QJsonObject id;
        QString e;
        QVERIFY2(b.connectBench(&id, &e), qPrintable(e));
        board->clearTags();
        ScanSettings s = b.defaults();
        s.gainSample = 1;   // no gain search
        board->setPollsPerRun(1000);
        std::atomic_bool stop{false}, abort{false};
        Bench::Run run;
        run.sample = true;
        int polls = 0;
        auto progress = [&](int, int, const BenchStatus&) {
            if (++polls == 3) stop = true;
        };
        QByteArray file;
        Spectrum sc;
        QVERIFY2(b.measure(s, run, progress, stop, &file, &sc, &e), qPrintable(e + " " + board->tags().join(' ').right(200)));
        QVERIFY(sc.meta["stopped"].toBool());
        QString t = board->tags().join(' ');
        // while scanning (de's state 0x20) 0xca after each de, as on Sally; after Stop the results one by one
        QVERIFY2(t.contains("dc d9 de ca de ca e1 dc d9 de ca de ca 69 e1 dc d9 de cb de e1 dc d9 de cd de e1 dc d9 de db de e1 "
                            "dc d9 de cc de e1 dc d9"), qPrintable(t));
        QCOMPARE(t.count(" 69"), 1);
        // abort
        board->clearTags();
        stop = false;
        polls = 0;
        run.abort = &abort;
        auto progress2 = [&](int, int, const BenchStatus&) {
            if (++polls == 2) abort = true;
        };
        QVERIFY(!b.measure(s, run, progress2, stop, &file, &sc, &e));
        QCOMPARE(e, QString("aborted"));
        t = board->tags().join(' ');
        QVERIFY2(t.endsWith("dc d9 de ca de ca e1 dc d9 de 8d de 8d e1 dc d9"), qPrintable(t));
        QVERIFY(!t.contains("da"));
    }

    void acquisitionModes() {
        // as recorded at 4 cm-1: (mode, run points, +0x14, SAS, processing +0x48, gain search mode)
        BoardFiles f;
        f.options = kOptions;
        SallyBench b(std::make_unique<BoardSimulator>(), f, nullptr);
        struct Want { const char* mode; int points, word, sas, centre; const char* gm; int gword; };
        const Want want[] = {{"SN", 3664, 4, 7842, -111, "SN", 4}, {"DN", 7108, 4, 4398, -3554, "DN", 4},
                             {"SF", 3664, 1, 7842, -111, "SF", 1}, {"SD", 3664, 3, 7842, -111, "SN", 4},
                             {"DD", 7108, 3, 4398, -3554, "SN", 4},
                             {"DF", 7108, 1, 4398, -3554, "DF", 1}};
        for (const Want& w : want) {
            ScanSettings s = b.defaults();
            s.acquisition = w.mode;
            QString why;
            QVERIFY2(b.validate(s, &why), qPrintable(why));
            const auto r = b.runRound(s, true, 7);
            QCOMPARE(qFromLittleEndian<qint32>(r.acquisition.constData() + 0x10), w.points);
            QCOMPARE(qFromLittleEndian<qint32>(r.acquisition.constData() + 0x38), w.points);
            QCOMPARE(qFromLittleEndian<qint32>(r.acquisition.constData() + 0x14), w.word);
            QCOMPARE(r.acquisition.mid(0x18, 2), QByteArray(w.mode));
            QCOMPARE(qFromLittleEndian<qint32>(r.processing.constData() + 0x48), w.centre);
            QCOMPARE(qFromLittleEndian<qint32>(r.processing.constData() + 0x44), 8192);
            const Param& sas = r.params[r.params.size() - 2];   // then SNR (the changer in the set-up file)
            QCOMPARE(sas.name, QByteArray("SAS"));
            QCOMPARE(sas.value, w.sas);
            const auto g = b.gainRound(s, true);
            QCOMPARE(g.acquisition.mid(0x18, 2), QByteArray(w.gm));
            QCOMPARE(qFromLittleEndian<qint32>(g.acquisition.constData() + 0x14), w.gword);
            QCOMPARE(qFromLittleEndian<qint32>(g.acquisition.constData() + 0x10), 2000);
            QCOMPARE(g.params[g.params.size() - 2].value, 6953);
        }
        ScanSettings bad = b.defaults();
        bad.acquisition = "XX";
        QString why;
        QVERIFY(!b.validate(bad, &why));
    }

    void geometryAsRecorded() {
        // (resolution, phase resolution, double sided) -> points, centre, SAS, FT size, phase points, as the vendor software sent them
        struct G { double res, phr; bool two; int points, centre, start, ft, ph; };
        const G seen[] = {{4, 128, false, 3664, -111, 7842, 8192, 222},  {4, 130, false, 3662, -109, 7844, 8192, 218},
                          {4, 126, false, 3666, -112, 7840, 8192, 225},  {0.25, 128, false, 56988, -111, 7842, 131072, 222},
                          {32, 128, false, 554, -111, 7842, 1024, 222},  {4, 128, true, 7108, -3554, 4398, 8192, 222},
                          {8, 130, true, 3554, -1777, 6176, 4096, 218},  {8, 128, true, 3554, -1777, 6176, 4096, 222},
                          {2, 128, true, 14218, -7109, 844, 16384, 222}, {2, 64, false, 7330, -222, 7730, 16384, 444},
                          {4, 130, true, 7108, -3554, 4398, 8192, 218},  {8, 256, false, 1832, -55, 7898, 4096, 111}};
        for (const G& g : seen) {
            const auto r = SallyBench::geometry(g.res, g.phr, g.two, 15799.71);
            QCOMPARE(r.points, g.points);
            QCOMPARE(r.centre, g.centre);
            QCOMPARE(r.start, g.start);
            QCOMPARE(r.ftSize, g.ft);
            QCOMPARE(r.phasePoints, g.ph);
            QCOMPARE(r.phaseFt, g.ph > 256 ? 512 : g.ph > 128 ? 256 : 128);
        }
        // on Sally (its own set-up file: ABP 16193, laser 15798; double sided, 4 cm-1): SAS 4542, rounded down to even
        QCOMPARE(SallyBench::geometry(4, 16, true, 15798, 8097).start, 4542);
        // the gain switch on in the default experiment (window 1000): from point 2, 608 wide (seen)
        const auto sw = SallyBench::geometry(4, 128, false, 15799.71, 7954, 2, 1000);
        QCOMPARE(sw.switchStart, 2);
        QCOMPARE(sw.switchWidth, 608);
        // high limit 4000 on the cable (12-15): XAS 6, one value per 1.5 fringes: SAS 4542, 4738 values = SCL 7107,
        // gain switch window 350 values from 2194 = SGP 3291, SGW 525
        const auto third = SallyBench::geometry(4, 32, true, 15798, 8097, 3, 350);
        QCOMPARE(third.start, 4542);
        QCOMPARE(third.points, 4738);
        QCOMPARE(third.fringes, 7107);
        QCOMPARE(third.switchStart * 3 / 2, 3291);
        QCOMPARE(third.switchWidth * 3 / 2, 525);
    }

    void blocksAsOnSally() {
        // golden: the blocks the vendor software sent on Sally itself (2026-12-09; background then sample; values only).
        // Its set-up file: laser 15798, peak position 16193, the changer; its experiment: double sided forward-backward,
        // 4 cm-1, phase resolution 32, 8 scans, 4000-400, wanted high limit 8000 (> laser/2: the full laser), fixed gain
        // x8, low pass 16 kHz, gain switch on with a 350-point window, phase correction MLP, no repeat delay.
        BoardFiles f;
        f.options = "[APT]\r\nVALUES=*!14=10 mm@*!15=12 mm@\r\nENABLED=1\r\n[CHN]\r\nVALUES=*!0=Closed@*!1=Front@\r\nENABLED=1\r\n"
                    "[DTC]\r\nVALUES=*!0=Test Ramp@*!1=DTGS@\r\nENABLED=1\r\n[SRC]\r\nVALUES=*!0=MIR-Source@\r\nENABLED=1\r\n"
                    "[VEL]\r\nVALUES=*!5=5 ;  7.5 KHz@*!6=6 ; 10.0 KHz@\r\nENABLED=1\r\n"
                    "[LPF]\r\nVALUES=*!0=Open @*!1=1 ; 16 KHz@\r\nENABLED=1\r\n"
                    "[SGN]\r\nVALUES=*!-1=Automatic@*!0=1@*!1=2@*!2=4@*!3=8@*!4=16@*!5=32@*!6=64@*!7=128@\r\nENABLED=1\r\n"
                    "[GSG]\r\nVALUES=*!1=OFF@*!8=ON@\r\nENABLED=1\r\n"
                    "[SNR]\r\nVALUES=*!0=Background Position @*!1=1@*!2=2@\r\nENABLED=1\r\n"
                    "[INSTRUMENT]\r\nABP=16193\r\nLWN=15798.\r\n";
        SallyBench b(std::make_unique<BoardSimulator>(), f, nullptr);
        ScanSettings s = b.defaults();
        s.acquisition = "DD";
        s.resolution = 4;
        s.phaseResolution = 32;
        s.scans = 8;
        s.wantedHigh = 8000;
        s.lowPass = "1";
        s.gainSwitch = true;
        s.gainSwitchWidth = 350;
        s.phaseCorrection = "MLP";
        s.repeatDelay = 0;
        s.samplePosition = 1;
        s.backgroundPosition = 0;
        s.gainSample = s.gainBackground = 8;
        QString why;
        QVERIFY2(b.validate(s, &why), qPrintable(why));
        QVERIFY(b.fullLaser(s));
        auto acqWant = [] {
            QByteArray a(108, '\0');
            const int ints[][2] = {{0x00, 3},     {0x04, 3},    {0x08, 3467}, {0x0c, 175}, {0x10, 7109}, {0x14, 3},
                                   {0x20, 8},     {0x24, 1},    {0x28, 60},   {0x38, 14218}, {0x3c, 6934}, {0x40, 350},
                                   {0x44, 8},     {0x48, 1},    {0x54, 1},    {0x60, 1}};
            for (const auto& v : ints) qToLittleEndian<qint32>(v[1], a.data() + v[0]);
            std::memcpy(a.data() + 0x18, "DD", 2);
            std::memcpy(a.data() + 0x1c, "NO", 2);
            return a;
        };
        auto procWant = [](int results) {
            QByteArray p(404, '\0');
            auto d = [&](int o, double v) { std::memcpy(p.data() + o, &v, 8); };
            std::memcpy(p.data(), "AB", 2);
            qToLittleEndian<qint32>(results, p.data() + 0x04);
            d(0x08, 4000);
            d(0x10, 400);
            d(0x20, 15798);
            d(0x30, 15798);
            d(0x38, 1.0);
            std::memcpy(p.data() + 0x40, "B3", 2);
            const int ints[][2] = {{0x44, 16384}, {0x48, 7109}, {0x50, 1777}, {0x54, 2048}, {0x5c, 1}};
            for (const auto& v : ints) qToLittleEndian<qint32>(v[1], p.data() + v[0]);
            std::memcpy(p.data() + 0x4c, "ML", 2);
            std::memcpy(p.data() + 0x60, "NO", 2);
            return p;
        };
        const QStringList params = {"APT=15", "CHN=1", "DTC=1", "LPF=1", "SRC=0", "VEL=6", "GNS=3", "SGP=3467", "SGW=175",
                                    "XAS=2", "SAS=4542"};
        for (const bool sample : {false, true}) {
            const auto r = b.runRound(s, sample, 3);
            QStringList got;
            for (const Param& p : r.params) got << QString::fromLatin1(p.name) + "=" + QString::number(p.value);
            QCOMPARE(got, QStringList(params) << (sample ? "SNR=1" : "SNR=0"));
            QCOMPARE(encodeParams(r.params).size(), 152);
            QCOMPARE(r.acquisition.toHex(), acqWant().toHex());
            QByteArray proc = r.processing;
            proc.replace(0x84, 32, QByteArray(32, '\0'));   // the sample name (empty in that experiment)
            QCOMPARE(proc.toHex(), procWant(sample ? 54 : 6).toHex());
        }
        // the same experiment in the virtual machine, one thing changed at a time (2026-12-09)
        auto acqI = [](const SallyBench::Round& r, int o) { return qFromLittleEndian<qint32>(r.acquisition.constData() + o); };
        auto procI = [](const SallyBench::Round& r, int o) { return qFromLittleEndian<qint32>(r.processing.constData() + o); };
        auto procD = [](const SallyBench::Round& r, int o) { double v; std::memcpy(&v, r.processing.constData() + o, 8); return v; };
        auto param = [](const SallyBench::Round& r, const char* n) {
            for (const Param& p : r.params)
                if (p.name == n) return p.value;
            return -999;
        };
        ScanSettings t = s;
        t.wantedHigh = 7000;   // half laser: laser/2, XAS 4, one point per fringe
        auto r = b.runRound(t, false, 3);
        QCOMPARE(procD(r, 0x20), 7899.0);
        QCOMPARE(procD(r, 0x38), 0.5);
        QCOMPARE(param(r, "XAS"), 4);
        QCOMPARE(acqI(r, 0x10), 7108);
        QCOMPARE(acqI(r, 0x38), 7108);
        QCOMPARE(procI(r, 0x48), 3554);
        QCOMPARE(procI(r, 0x44), 8192);
        QCOMPARE(procI(r, 0x50), 888);
        QCOMPARE(param(r, "SGP"), 3378);
        QCOMPARE(param(r, "SGW"), 350);
        QCOMPARE(acqI(r, 0x3c), 3378);
        QCOMPARE(param(r, "SAS"), 4542);
        t.wantedHigh = 7899;   // laser/2 itself: still half
        QCOMPARE(param(b.runRound(t, false, 3), "XAS"), 4);
        t.wantedHigh = 7900;   // just above laser/2: full
        QCOMPARE(param(b.runRound(t, false, 3), "XAS"), 2);
        t = s;
        t.gainSwitch = false;   // no switch: SGP/SGW 0, factor 1
        r = b.runRound(t, false, 3);
        QCOMPARE(param(r, "SGP"), 0);
        QCOMPARE(param(r, "SGW"), 0);
        QCOMPARE(acqI(r, 0x3c), 0);
        QCOMPARE(acqI(r, 0x40), 0);
        QCOMPARE(acqI(r, 0x44), 1);
        t = s;
        t.gainSwitchWidth = 600;
        r = b.runRound(t, false, 3);
        QCOMPARE(param(r, "SGP"), 3404);
        QCOMPARE(param(r, "SGW"), 300);
        QCOMPARE(acqI(r, 0x3c), 6808);
        t = s;
        t.resolution = 2;
        r = b.runRound(t, false, 3);
        QCOMPARE(acqI(r, 0x10), 14218);
        QCOMPARE(acqI(r, 0x38), 28436);
        QCOMPARE(param(r, "SAS"), 987);
        QCOMPARE(param(r, "SGP"), 7021);
        QCOMPARE(procI(r, 0x44), 32768);
        QCOMPARE(procI(r, 0x48), 14218);
        t = s;
        t.phaseResolution = 64;
        QCOMPARE(procI(b.runRound(t, false, 3), 0x50), 888);
        QCOMPARE(procI(b.runRound(t, false, 3), 0x54), 1024);
        t = s;
        t.acquisition = "SN";
        r = b.runRound(t, false, 3);
        QCOMPARE(acqI(r, 0x10), 3998);
        QCOMPARE(acqI(r, 0x38), 7996);
        QCOMPARE(procI(r, 0x48), 888);
        QCOMPARE(param(r, "SAS"), 7652);
        QCOMPARE(param(r, "SGP"), 356);
        QCOMPARE(acqI(r, 0x3c), 712);
        t.wantedHigh = 7000;
        r = b.runRound(t, false, 3);
        QCOMPARE(acqI(r, 0x10), 3998);
        QCOMPARE(procI(r, 0x48), 444);
        QCOMPARE(param(r, "SAS"), 7652);
        QCOMPARE(param(r, "SGP"), 268);
        t.gainSwitchWidth = 1000;   // a window that would start before the interferogram: from point 2, same end
        r = b.runRound(t, false, 3);
        QCOMPARE(param(r, "SGP"), 2);
        QCOMPARE(param(r, "SGW"), 942);
        QCOMPARE(acqI(r, 0x3c), 2);
        QCOMPARE(acqI(r, 0x40), 942);
        t = s;
        t.phaseCorrection = "ML";   // Mertz: the centre counted back
        QCOMPARE(procI(b.runRound(t, false, 3), 0x48), -7109);
        t = s;
        t.scans = 16;
        QCOMPARE(acqI(b.runRound(t, false, 3), 0x20), 16);
        QCOMPARE(acqI(b.runRound(t, false, 3), 0x44), 8);
        t = s;
        t.repeatDelay = 60;   // the vendor default: a double at +0x2c
        double dly;
        std::memcpy(&dly, b.runRound(t, false, 3).acquisition.constData() + 0x2c, 8);
        QCOMPARE(dly, 60.0);
        // the automatic gain: the gain found at acquisition +0x04 (7); the search itself with the low-pass filter open
        // and no gain switch, over the full laser
        QCOMPARE(acqI(b.runRound(s, true, 7), 0x04), 7);
        const auto g = b.gainRound(s, true);
        QCOMPARE(param(g, "LPF"), 0);
        QCOMPARE(param(g, "SGP"), 0);
        QCOMPARE(param(g, "SGW"), 0);
        QCOMPARE(param(g, "XAS"), 2);
        QCOMPARE(param(g, "SAS"), 7096);
        QCOMPARE(acqI(g, 0x04), 0);
        QCOMPARE(acqI(g, 0x10), 2000);
        QCOMPARE(acqI(g, 0x38), 4000);
        QCOMPARE(acqI(g, 0x3c), 0);
        QCOMPARE(acqI(g, 0x40), 0);
        QCOMPARE(acqI(g, 0x44), 1);
        QCOMPARE(acqI(g, 0x28), 0);
        QCOMPARE(QByteArray(g.acquisition.constData() + 0x18), QByteArray("SN"));
        QCOMPARE(procI(g, 0x04), 0);
        QCOMPARE(procD(g, 0x10), 15798.0);
        QCOMPARE(procD(g, 0x20), 15798.0);
        QCOMPARE(procI(g, 0x44), 4096);
        QCOMPARE(procI(g, 0x48), -2000);
        QCOMPARE(procI(g, 0x50), 1777);
        QCOMPARE(procI(g, 0x54), 2048);
        // the range follows the laser mode
        t = s;
        t.high = 9000;
        QVERIFY(b.validate(t, &why));
        t.wantedHigh = 7000;
        QVERIFY(!b.validate(t, &why));
    }

    void correlation() {
        BoardFiles f;
        f.options = kOptions;
        SallyBench b(std::make_unique<BoardSimulator>(), f, nullptr);
        const char* code[] = {"NO", "LO", "HI", "FUL"};
        for (int c = 0; c < 4; ++c) {
            ScanSettings s = b.defaults();
            s.correlation = c;
            QString why;
            QVERIFY2(b.validate(s, &why), qPrintable(why));
            QCOMPARE(QByteArray(b.runRound(s, true, 7).acquisition.constData() + 0x1c), QByteArray(code[c]));
            QCOMPARE(QByteArray(b.gainRound(s, true).acquisition.constData() + 0x1c), QByteArray(code[c]));
        }
        ScanSettings s = b.defaults();
        s.correlation = 4;
        QVERIFY(!b.validate(s, nullptr));
        s = b.defaults();
        s.phaseResolution = 2;
        QVERIFY(!b.validate(s, nullptr));
    }

    void blocks() {
        // the run's blocks as the vendor software sent them with its defaults (4 cm-1, 32 scans, 4000-400, laser 15799.71)
        BoardFiles f;
        f.options = kOptions;
        SallyBench b(std::make_unique<BoardSimulator>(), f, nullptr);
        ScanSettings s = b.defaults();
        const auto r = b.runRound(s, true, 7);
        QCOMPARE(r.acquisition.size(), 108);
        QCOMPARE(r.processing.size(), 404);
        QCOMPARE(qFromLittleEndian<qint32>(r.acquisition.constData() + 0x10), 3664);
        QCOMPARE(qFromLittleEndian<qint32>(r.processing.constData() + 0x44), 8192);
        s.resolution = 2;
        const auto r2 = b.runRound(s, true, 7);
        QCOMPARE(qFromLittleEndian<qint32>(r2.acquisition.constData() + 0x10), 7220);
        QCOMPARE(qFromLittleEndian<qint32>(r2.processing.constData() + 0x44), 16384);
        QCOMPARE(SallyBench::interferogramPoints(4, 15799.71), 3664);
        QCOMPARE(SallyBench::interferogramPoints(0.5, 15799.71), 28550);
        QCOMPARE(SallyBench::interferogramPoints(1, 15799.71), 14330);
        QCOMPARE(SallyBench::interferogramPoints(2, 15799.71), 7220);
        QCOMPARE(SallyBench::interferogramPoints(8, 15799.71), 1888);
        QCOMPARE(SallyBench::interferogramPoints(16, 15799.71), 998);
        QCOMPARE(SallyBench::interferogramPoints(32, 15799.71), 554);
        QCOMPARE(SallyBench::ftSize(554), 1024);
        QCOMPARE(SallyBench::ftSize(998), 2048);
        QCOMPARE(SallyBench::ftSize(3664), 8192);
        QCOMPARE(SallyBench::ftSize(28550), 65536);
        // the sample changer (seen): SNR after SAS, the sample's position for a sample, the background's for a background
        s.samplePosition = 2;
        s.backgroundPosition = 0;
        const auto ps = b.runRound(s, true, 7), pb = b.runRound(s, false, 7), pg = b.gainRound(s, true);
        QCOMPARE(ps.params.last().name, QByteArray("SNR"));
        QCOMPARE(ps.params[ps.params.size() - 2].name, QByteArray("SAS"));
        QCOMPARE(ps.params.last().value, 2);
        QCOMPARE(pb.params.last().value, 0);
        QCOMPARE(pg.params.last().value, 2);
        QCOMPARE(encodeParams(ps.params).size() - encodeParams(ps.params.mid(0, ps.params.size() - 1)).size(), 12);
        QString why;
        QVERIFY(b.validate(s, &why));
        s.samplePosition = 16;   // not offered in the set-up file
        QVERIFY(!b.validate(s, &why));
        QVERIFY(!b.unusedSettings().contains("sample_position"));
        QCOMPARE(b.defaults().samplePosition, 1);
        QCOMPARE(b.defaults().backgroundPosition, 0);
        ScanSettings other = b.defaults();
        other.samplePosition = 15;   // a background stays valid when only the sample's position changes
        QCOMPARE(other.backgroundKey(), b.defaults().backgroundKey());
        other.backgroundPosition = 2;
        QVERIFY(other.backgroundKey() != b.defaults().backgroundKey());
        // Sally's own set-up file (ABP 16193, LWN 15798.0): the gain search and check signal start at 7096 (seen)
        BoardFiles f2;
        f2.options = QByteArray(kOptions).replace("LWN=15798.15", "LWN=15798.15\r\nABP=16193");
        SallyBench b2(std::make_unique<BoardSimulator>(), f2, nullptr);
        const auto c2 = b2.checkRound(b2.defaults());
        for (const Param& p : c2.params)
            if (p.name == "SAS") QCOMPARE(p.value, 7096);
        QCOMPARE(b2.runRound(b2.defaults(), true, 7).params[c2.params.size() - 2].value,
                 SallyBench::geometry(4, 128, false, 15799.71, 8097).start);
        // the automatic gain (list: Automatic + 8 steps)
        QCOMPARE(SallyBench::autoGain(0, 9), 7);       // no signal: the top step (seen)
        QCOMPARE(SallyBench::autoGain(0.6, 9), 0);
        QCOMPARE(SallyBench::autoGain(0.3, 9), 1);     // 0.3/0.9*2 = 0.67
        QCOMPARE(SallyBench::autoGain(0.03, 9), 4);    // 0.033*16 = 0.53
        QCOMPARE(SallyBench::autoGain(1.5, 9), -1);
    }
};

QTEST_MAIN(TestSally)
#include "test_sally.moc"
