// The alfie bench: its measure request against its own lists, its pages (both ways a page can be written), the
// warnings in plain words, a session on the simulated bench, the check with the built-in polystyrene.
// LIBREIR_ALFIE_PAGES=<folder with the bench's saved pages>: also those (they name the instrument: never in the repo).
// LIBREIR_ALFIE_SCANS=<folder with scan files W*.0 of one run and its settings file>: also those.
#include "core/bench.h"
#include "core/benchlock.h"
#include "core/emulator.h"
#include "core/filmcheck.h"
#include "core/harry.h"
#include "core/health.h"
#include "core/session.h"
#include "core/alfie.h"
#include "core/alfiescan.h"
#include "core/ft.h"

#include <QDirIterator>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QTcpServer>
#include <QThread>
#include <QtTest>
#include <random>

using namespace ir;
using M = BenchModel;

static QJsonObject partOf(const QJsonObject& health, const QString& id) {
    for (const QJsonValue& p : health["parts"].toArray())
        if (p.toObject()["id"].toString() == id) return p.toObject();
    return {};
}

// A bench that takes the request and answers only when told (served by the test's thread)
struct HeldBench {
    QTcpServer server;
    QTcpSocket* sock = nullptr;
    QByteArray got;
    int connections = 0;
    HeldBench() {
        server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&server, &QTcpServer::newConnection, [this] {
            sock = server.nextPendingConnection();
            ++connections;
            QObject::connect(sock, &QTcpSocket::readyRead, [this] { got += sock->readAll(); });
        });
    }
    QString at() const { return "127.0.0.1:" + QString::number(server.serverPort()); }
    void answer() {   // Harry's first page, in short
        sock->write(HttpEmulator::response(200, "text/html", "<html><title>TEST BENCH SN_0001</title></html>"));
        sock->flush();
        sock->disconnectFromHost();
    }
};

// the bench's lock as another program would try it: true when nobody holds it
static bool lockFree(const QString& at) {
    BenchLock l;
    bool busy = false;
    qint64 owner = 0;
    QString why;
    return l.acquire(benchLockFolder() + "/libreir-bench-" + benchLockKey(at) + ".lock", &busy, &owner, &why);
}

// a transport over the simulator that records, and can change the answers
class Wire : public SimHttpTransport {
public:
    using SimHttpTransport::SimHttpTransport;
    bool get(const QString& pq, QByteArray* body, QString* type, int timeoutMs, QString* error) override {
        sent << pq;
        if (pq.startsWith("/W")) shortest = std::min(shortest, timeoutMs);
        if (fails && fails(pq)) {
            *error = "no answer from the test";
            return false;
        }
        const bool ok = SimHttpTransport::get(pq, body, type, timeoutMs, error);
        if (change) change(pq, body);
        if (loses && loses(pq)) {   // the bench has it, the answer is lost
            *error = "no answer from the test";
            return false;
        }
        return ok;
    }
    QStringList sent;
    int lost = 0, shortest = 1 << 30;   // the least time given to a scan file
    std::function<bool(const QString&)> fails, loses;
    std::function<void(const QString&, QByteArray*)> change;
};

class TestAlfie : public QObject {
    Q_OBJECT
    static void job(Session& s, const QJsonObject& r) {
        const QJsonObject a = s.handle(r);
        QVERIFY2(a["ok"].toBool(), qPrintable(a["error"].toString()));
        QVERIFY(s.waitIdle(60000));
        QVERIFY2(s.state()["last_ok"].toBool(), qPrintable(s.state()["last_error"].toString()));
    }
    static void connectSim(Session& s) {
        s.setSimTimeScale(0.01);
        s.setPollInterval(0);
        job(s, {{"cmd", "connect"}, {"host", alfie::kKey + "-sim"}});
    }

private:
    static void clip(QByteArray* b) {   // one value in the middle of the file's largest block: the converter's highest
        auto u = [b](qint64 at) { return qint64(qFromLittleEndian<quint32>(b->constData() + at)); };
        qint64 off = 0, len = 0;
        for (qint64 i = 0; i < u(20); ++i)
            if (const qint64 e = u(12) + 12 * i; u(e + 4) * 4 > len) len = u(e + 4) * 4, off = u(e + 8);
        qToLittleEndian<qint32>(0x7fffffff, b->data() + off + len / 16 * 8);
    }
    struct Rig {
        explicit Rig(double scale = 0.05, std::shared_ptr<HarrySimulator> have = nullptr)
            : sim(have ? have : std::make_shared<HarrySimulator>(M::Alfie)), io(sim), d(&io, M::Alfie), s(harry::defaults(M::Alfie)) { sim->setTimeScale(scale); }
        bool connect() { return d.connectBench(&id, &e); }
        QJsonObject id;
        bool run(std::function<void(int)> at = nullptr) {
            HarryDriver::Run r;
            r.abort = &abort;
            return d.measure(s, r, [&](int done, int, const BenchStatus&) { if (at) at(done); }, stop, &file, &sc, &e);
        }
        bool atRest() {
            QString type;
            int code = 0;
            const QByteArray b = sim->handle("/stat.htm", &type, &code);
            return harry::parseStatus(b, true).value("MSTCO") == "IDL" && alfie::resultNames(b).isEmpty();
        }
        std::shared_ptr<HarrySimulator> sim;
        Wire io;
        HarryDriver d;
        ScanSettings s;
        std::atomic_bool stop{false}, abort{false};
        QByteArray file;
        Spectrum sc;
        QString e;
    };

private slots:
    void tremblingMirror() {   // fringes that come (almost) exactly three samples after the last one are not lost
        alfie::RawScan r;
        r.number = 0;
        const int n = 6000;
        double next = 1.3, last = 0.3;
        int k = 0;
        for (int i = 0; i < n; ++i) {
            if (i >= next) {
                last = next;
                ++k;
                // 3 + 2e-4 (a change of 50000), in the middle one of exactly 3
                next += k == 1000 ? 3.0 : k > 900 && k < 1100 ? 3.0002 : 2.88;
            }
            r.stamp << qint32(std::fmod(last, 1.0) * (1 << 28));
            r.signal << std::sin(i * 0.3);
        }
        alfie::Sweep w;
        QString e;
        QVERIFY2(alfie::resample(r, &w, &e), qPrintable(e));
        QVERIFY2(w.last - w.first > 2 * (k - 5), qPrintable(QStringLiteral("%1 of %2").arg(w.last - w.first).arg(2 * k)));
    }
    void request() {
        const ScanSettings s = harry::defaults(M::Alfie);
        QString why;
        QVERIFY2(harry::validate(s, &why, M::Alfie), qPrintable(why));
        const QString q = harry::measureRequest(s, false, 1, -1, M::Alfie);
        QCOMPARE(q, QString("/cmd.htm?WRK=1&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=101&HPF=1&BMS=1"
                            "&DTC=0xFE60&VEL=7.5&AQM=DD&HFW=8000.000000&LFW=0.000000&SON=0&PGN=1&OPF=0&CMA=44&COR=0&CHN=1&SOT=0"
                            "&NSS=32&RDX=42&FSS=0&REP=1"));
        QVERIFY(harry::checkRequest(q, &why, false, M::Alfie));
        QVERIFY(alfie::notListed(q.section('?', 1)).isEmpty());
        // a sample is the same request; only the film's filter differs in the check
        QCOMPARE(harry::measureRequest(s, true, 1, -1, M::Alfie), q);
        // Harry's request has parameters this bench does not list, and the other way round it is refused on Harry
        const QString harrys = harry::measureRequest(ScanSettings());
        QCOMPARE(alfie::notListed(harrys.section('?', 1)),
                 (QStringList{"AMD", "LPF", "APT", "PHR", "LCL", "LCH", "GNS", "DDM", "DLR"}));
        QVERIFY(!harry::checkRequest(harrys, &why, false, M::Alfie));
        QVERIFY(!harry::checkRequest(q, &why, false, M::Harry));
        QVERIFY(!harry::checkRequest(q, &why, false, M::Selene));
        // every setting it may take goes out and is let through
        for (const QString& res : harry::resolutions(M::Alfie)) {
            ScanSettings t = s;
            t.resolution = res.toDouble();
            t.minutes = 2;
            t.filter = 2;
            t.waitReady = 34;
            t.trigger = 3;
            t.highPass = 0;
            t.correlation = 8;
            t.delayMeasure = 5;
            t.repeat = 3;
            t.repeatDelay = 60;
            const QString w = harry::measureRequest(t, true, 2, 40, M::Alfie);
            QVERIFY2(harry::checkRequest(w, &why, false, M::Alfie), qPrintable(w + ": " + why));
            QVERIFY(w.contains("&DEL=40&") && w.contains("&SOT=1&MIN=2.000000&") && w.endsWith("&REP=2"));
        }
    }

    void allowlist() {
        QString why;
        for (const char* bad : {"/cmd.htm?WRK=8&UNI=VAC%3d4", "/cmd.htm?WRK=8&UNI=ITC%3d1", "/cmd.htm?WRK=8&ABP=-999802", "/cmd.htm?WRK=8&BRK=1",
                                "/cmd.htm?WRK=8&UNI=MOT56%3d1", "/upload.htm", "/cfg.htm?UTC=1796112536&TIZ=3600&DAL=0&IAM=DCG9YQ4J",
                                "/../w1.0", "/w1.0?x=1", "/cmd.htm?WRK=1&UWN=1"})
            QVERIFY2(!harry::checkRequest(bad, &why, false, M::Alfie), bad);
        for (const char* good : {"/opuslinks.htm", "/cfg.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm", "/stat.htm", "/datafile.htm",
                                 "/cmd.htm?WRK=8&BRK=2", "/cmd.htm?WRK=8&ABP=-1", "/w123.0"})
            QVERIFY2(harry::checkRequest(good, &why, false, M::Alfie), good);
        QVERIFY(harry::checkRequest("/cmd.htm?WRK=8&BRK=1", &why, true, M::Alfie));
        QVERIFY(harry::checkRequest(alfie::registerRequest(1796112536, -3600), &why, false, M::Alfie));
        QVERIFY(!harry::checkRequest("/cfg.htm", &why, false, M::Harry));   // Harry: as before
        QVERIFY(!harry::checkRequest("/datafile.htm", &why, false, M::Harry));
        ScanSettings s = harry::defaults(M::Alfie);
        s.source = 103;
        QVERIFY(!harry::validate(s, &why, M::Alfie));
        s = harry::defaults(M::Alfie);
        s.apertureUm = 4000;
        QVERIFY(!harry::validate(s, &why, M::Alfie));
        s = harry::defaults(M::Alfie);
        s.resolution = 1;
        QVERIFY(!harry::validate(s, &why, M::Alfie));
        QVERIFY(!harry::validate(ScanSettings(), &why, M::Alfie));
        QVERIFY(!harry::validate(harry::defaults(M::Alfie), &why, M::Harry));
    }

    // a page as a browser saves it (lower case, quotes, broken lines) and as Harry's server writes it
    void pagesBothWays() {
        const QByteArray saved = alfie::simStaticPage("/cfg.htm", "none", {});
        QByteArray raw = saved;
        raw.replace("<td id=\"", "<TD ID=").replace("\">", ">").replace("</td>", "</TD>");
        for (const QByteArray& p : {saved, raw}) {
            QString why;
            QVERIFY2(alfie::knownBench(p, &why), qPrintable(why));
            const Choices c = harry::choicesFrom(alfie::values(p));
            QCOMPARE(c["DTC"].size(), 1);
            QCOMPARE(c["DTC"][0].code, QString("65120"));
            QCOMPARE(c["OPF"].size(), 3);
            QCOMPARE(c["BRK"][2].name, QString("Skip current \"Waiting for Delay\""));
            QCOMPARE(alfie::values(p)["KLWN"], QString("11600.000000"));
        }
        QString why, a, b;
        QByteArray other = saved;
        other.replace("*!65120=", "*!16416=");
        QVERIFY(!alfie::knownBench(other, &why) && why.contains("DTC"));
        other = saved;
        other.replace("\"HFW\"", "\"XXX\"");
        QVERIFY(!alfie::knownBench(other, &why) && why.contains("HFW"));
        const QByteArray st = "<tr><td>IStatus</td>\n<td id=\"MSTCO\">IDL</td></tr><tr><td>x</td><td id=\"NERR\">18</td></tr>";
        QCOMPARE(harry::parseStatus(st, true)["MSTCO"], QString("IDL"));
        QCOMPARE(harry::parseStatus(st, true)["NERR"], QString("18"));
        QVERIFY(harry::parseStatus(st).isEmpty());   // Harry's driver does not take it for Harry's
        QVERIFY(alfie::identity(alfie::simStaticPage("/opuslinks.htm", "none", {}), &a, &b));
        QCOMPARE(b, QString("SIM"));
        // the other benches at the same address are recognised as not this one
        QString type;
        int status = 0;
        for (M m : {M::Harry, M::Selene})
            QVERIFY(!alfie::identity(HarrySimulator(m).handle("/opuslinks.htm", &type, &status), &a, &b));
        QVERIFY(harry::instrumentName(alfie::simStaticPage("/opuslinks.htm", "none", {})).isEmpty());
    }

    void connectingOnlyReads() {
        auto sim = std::make_shared<HarrySimulator>(M::Alfie);
        sim->setTimeScale(0.01);
        Wire io(sim);
        HarryDriver d(&io, M::Alfie);
        QJsonObject id;
        QString e;
        QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
        QCOMPARE(io.sent, (QStringList{"/opuslinks.htm", "/cfg.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm"}));
        QCOMPARE(id["laser_wavenumber"].toDouble(), 11600.0);
        BenchStatus st;
        QVERIFY(d.status(&st, &e));
        QCOMPARE(st.state, QString("IDL"));
        QVERIFY(st.resultFile.isEmpty());
        // the first measurement registers this program once, then measures
        io.sent.clear();
        std::atomic_bool stop{false};
        QByteArray file;
        Spectrum sc;
        HarryDriver::Run run;
        const ScanSettings s = harry::defaults(M::Alfie);
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QCOMPARE(io.sent.filter("/cfg.htm?UTC=").size(), 1);
        QVERIFY(io.sent.indexOf(QRegularExpression("^/cfg\\.htm\\?UTC=.*")) < io.sent.indexOf(QRegularExpression("^/cmd\\.htm.*")));
        QCOMPARE(io.sent.filter("WRK=1&").size(), 2);
        // as the original software: exactly the scans asked for, Stop, then the settings file; nothing left on the bench
        QCOMPARE(io.sent.filter("WRK=8"), (QStringList{"/cmd.htm?WRK=8&BRK=2", "/cmd.htm?WRK=8&BRK=2"}));
        const QStringList after = io.sent.mid(io.sent.lastIndexOf("/cmd.htm?WRK=8&BRK=2") + 1);
        QVERIFY(after.filter("/W").size() >= 1);
        QVERIFY(io.sent.filter("/W").size() >= 34);
        QVERIFY(d.status(&st, &e));
        QCOMPARE(st.state, QString("IDL"));
        QVERIFY(st.resultFiles.isEmpty());
        QCOMPARE(sc.meta["scans"].toInt(), 16);
        QCOMPARE(d.takeScans().size() >= 17, true);
        SpecFile f;
        QVERIFY(parseSpecFile(file, &f, &e));
        QCOMPARE(f.data(specfile::kSampleIfg)->size(), 2 * 10453);
        QCOMPARE(f.param("NSS", specfile::kAcquisition).toInt(), 16);
        // the wavenumbers come from the file's own laser, never Harry's
        QCOMPARE(sc.meta["laser_wavenumber"].toDouble(), alfie::kSimLaser);
        QVERIFY(std::abs((sc.x[0] - sc.x[1]) - 2 * alfie::kSimLaser / 16384) < 1e-9);
        QVERIFY(!sc.meta.contains("aperture_mm"));
    }

    void whenSomethingDiffers() {
        struct Case { const char* what; const char* expect; std::function<void(const QString&, QByteArray*)> change; };
        const QList<Case> cases{
            {"no result file listed", "no result in time",
             [](const QString& pq, QByteArray* b) { if (pq == "/stat.htm") b->replace("DAFI", "OTHER"); }},
            {"no laser wavenumber", "laser wavenumber",
             [](const QString& pq, QByteArray* b) {
                 if (pq.startsWith("/cfg.htm")) b->replace("*!2=", "*!2=x");
                 if (!pq.startsWith("/W")) return;
                 for (qsizetype i; (i = b->indexOf(QByteArray("LWN\0", 4))) >= 0;) b->replace(i, 3, "LWX");
             }},
            {"a scan cut short", "not complete", [](const QString& pq, QByteArray* b) { if (pq.startsWith("/W")) b->truncate(b->size() / 2); }},
            {"no laser fringes", "could not be used",
             [](const QString& pq, QByteArray* b) {
                 if (pq.startsWith("/W") && alfie::isScan(*b)) for (int i = 52; i < 100000; i += 8) std::memset(b->data() + i, 0, 4);
             }},
            {"another bench on the cable", "not the spectrometer that was connected",
             [](const QString& pq, QByteArray* b) { if (pq == "/opuslinks.htm") b->replace("SIMULATED SIM", "VERTEX 80V SN_SIM"); }},
            {"another resolution in the file", "not from this measurement",
             [](const QString& pq, QByteArray* b) {
                 if (!pq.startsWith("/W") || alfie::isScan(*b)) return;
                 SpecFile f;
                 parseSpecFile(*b, &f, nullptr);
                 for (SpecBlock& x : f.blocks)
                     if (x.params.contains("RES")) x.params["RES"] = 8.0;
                 *b = writeSpecFile(f);
             }},
            {"held by another computer", "another computer",
             [](const QString& pq, QByteArray* b) { if (pq.startsWith("/cfg.htm?")) b->replace("<td id=\"MSTR\">Yes", "<td id=\"MSTR\">No"); }}};
        for (const Case& c : cases) {
            auto sim = std::make_shared<HarrySimulator>(M::Alfie);
            sim->setTimeScale(0.1);   // long enough to be seen running on a slow computer
            Wire io(sim);
            HarryDriver d(&io, M::Alfie);
            QJsonObject id;
            QString e;
            io.change = QString(c.what) == "no laser wavenumber" ? c.change : nullptr;   // (read at the connect)
            QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
            io.change = c.change;
            std::atomic_bool stop{false};
            QByteArray file;
            Spectrum sc;
            QVERIFY(!d.measure(harry::defaults(M::Alfie), HarryDriver::Run(), nullptr, stop, &file, &sc, &e));
            QVERIFY2(e.contains(c.expect), qPrintable(e));
            bool kept = false;   // a result that cannot be read is kept
            for (const QString& k : d.pages().keys()) kept = kept || k.startsWith('W');
            QCOMPARE(kept, QString(c.what) == "no laser wavenumber" || QString(c.what).startsWith("another resolution") ||
                               QString(c.expect) == "not complete" || QString(c.what) == "no laser fringes");
            if (QString(c.expect).contains("computer") || QString(c.expect).contains("connected"))
                QVERIFY(io.sent.filter("WRK=").isEmpty());   // nothing was started
        }
        // the operator's Stop or Abort before anything was sent: nothing is
        for (bool abort : {false, true}) {
            Wire io(std::make_shared<HarrySimulator>(M::Alfie));
            HarryDriver d(&io, M::Alfie);
            QJsonObject id;
            QString e;
            QVERIFY(d.connectBench(&id, &e));
            std::atomic_bool stop{!abort}, ab{abort};
            HarryDriver::Run run;
            run.abort = &ab;
            QByteArray file;
            Spectrum sc;
            QVERIFY(!d.measure(harry::defaults(M::Alfie), run, nullptr, stop, &file, &sc, &e));
            QCOMPARE(e, QString(abort ? "aborted" : "stopped"));
            QVERIFY(io.sent.filter("WRK=").isEmpty() && io.sent.filter("UTC=").isEmpty());
        }
        // a sweep kept as one (not two): seen from the number of points
        SpecFile f;
        SpecBlock b;
        b.type = specfile::kInstrument;
        b.isParams = true;
        b.params = {{"LWN", 11615.0}, {"RES", 4.0}, {"AQM", QString("DD")}};
        f.blocks = {b};
        QCOMPARE(sweepCount(f, 20906), 2);
        QCOMPARE(sweepCount(f, 10453), 1);
        f.blocks[0].params["LWN"] = 15799.797586;
        QCOMPARE(sweepCount(f, 14730), 2);   // Harry: as before
    }

    void scansAreRead() {
        // the simulator's files, then broken ones
        HarrySimulator sim(M::Alfie);
        sim.setTimeScale(1e-6);
        QString type, e;
        int status = 0;
        sim.handle(harry::measureRequest(harry::defaults(M::Alfie), false, 1, -1, M::Alfie), &type, &status);
        QTest::qSleep(10);
        const QStringList names = alfie::resultNames(sim.handle("/stat.htm", &type, &status));
        QCOMPARE(names.size(), 5);   // five places
        const QByteArray b = sim.handle("/" + names[1], &type, &status);
        alfie::RawScan r;
        QVERIFY2(alfie::readScan(b, &r, &e), qPrintable(e));
        QCOMPARE(r.number, 1);
        alfie::Sweep w;
        QVERIFY2(alfie::resample(r, &w, &e), qPrintable(e));
        QVERIFY(w.first > 0 && w.last < w.y.size() - 1 && w.last - w.first > 2 * 5226);
        for (int n = 0; n < b.size(); n += 1 + n / 8) {
            alfie::RawScan x;
            QVERIFY(!alfie::readScan(b.left(n), &x, &e));
            alfie::isScan(b.left(n));
        }
        const qsizetype at = b.indexOf(QByteArray("NPT\0", 4)) + 8;
        for (qint32 bad : {-1, 0, 100, 2147483647, r.signal.size() > 0 ? int(r.signal.size()) + 1 : 0}) {
            QByteArray x = b;
            std::memcpy(x.data() + at, &bad, 4);
            QVERIFY(!alfie::readScan(x, &r, &e));
        }
        QCOMPARE(alfie::storedLaser("*!2=11615.305517cm-1@*!1=11613.844471cm-1@"), 11615.305517);
        QCOMPARE(alfie::storedLaser("*!1=11613.844471cm-1@"), 0.0);
        QCOMPARE(alfie::storedLaser("*!2=15799.7cm-1@"), 0.0);
    }

    // ---- the bench is never left measuring, and the result says what it is

    void abortUnanswered() {
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 200;
        r.io.fails = [](const QString& pq) { return pq.contains("BRK=1"); };
        QVERIFY(!r.run([&](int done) { if (done >= 3) r.abort = true; }));
        QCOMPARE(r.e, QString("aborted"));
        QVERIFY(!r.io.sent.filter("BRK=2").isEmpty());
        QVERIFY(r.atRest());
    }

    void unfinishedRunIsRemembered() {
        QTemporaryDir dir;
        const QString memory = dir.path() + "/unfinished-runs.txt";
        Rig r;
        r.d.setMemory(memory);
        QVERIFY(r.connect());
        r.s.scans = 200;
        bool dead = false;
        r.io.fails = [&](const QString&) { return dead; };
        QVERIFY(!r.run([&](int done) { if (done >= 3) dead = true; }));
        QVERIFY(QFile::exists(memory));
        QThread::msleep(500);
        QVERIFY(!r.atRest());   // five files, waiting
        Rig other(0.05);   // another serial number: nothing is sent, and it stays noted
        other.io.change = [](const QString& pq, QByteArray* b) { if (pq == "/opuslinks.htm") b->replace(" SIM", " X77"); };
        other.d.setMemory(memory);
        QVERIFY2(other.connect(), qPrintable(other.e));
        QVERIFY(other.io.sent.filter("/cmd.htm").isEmpty() && other.d.takeNotice().isEmpty() && QFile::exists(memory));
        Rig again(0.05, r.sim);   // the program started anew
        again.d.setMemory(memory);
        QVERIFY2(again.connect(), qPrintable(again.e));
        QVERIFY(!again.d.takeNotice().isEmpty());
        QVERIFY(again.atRest() && !QFile::exists(memory));
        again.s.scans = 2;
        QVERIFY2(again.run(), qPrintable(again.e));
        QVERIFY(!QFile::exists(memory));
        dead = false;   // the same driver, the link back: it still knows, too
        QVERIFY2(r.run([&](int done) { if (done >= 3) r.stop = true; }), qPrintable(r.e));
        QVERIFY(!r.d.takeNotice().isEmpty());
    }

    void notWithoutItsNote() {   // a run that could be forgotten is not started
        Rig r;
        r.d.setMemory("/nowhere/at/all/unfinished-runs.txt");
        QVERIFY(r.connect());
        QVERIFY(!r.run());
        QVERIFY2(r.e.contains("cannot be written"), qPrintable(r.e));
        QVERIFY(r.io.sent.filter("/cmd.htm").isEmpty() && r.atRest());
    }

    void cableMovedInAPause() {   // no request failed: the other bench is noticed all the same
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 200;
        bool moved = false;
        qsizetype from = 0;
        r.io.change = [&](const QString& pq, QByteArray* b) { if (moved && pq == "/opuslinks.htm") b->replace(" SIM", " X77"); };
        QVERIFY(!r.run([&](int done) {
            if (done < 3 || moved) return;
            QThread::msleep(2700);
            moved = true;
            from = r.io.sent.size();
            r.stop = true;
        }));
        QVERIFY2(r.e.contains("expected spectrometer"), qPrintable(r.e));
        for (const QString& pq : r.io.sent.mid(from)) QVERIFY2(!pq.startsWith("/cmd.htm"), qPrintable(pq));
    }

    void cableMovedDuringARun() {
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 200;
        bool moved = false;
        int failed = 0;
        qsizetype from = 0;
        r.io.fails = [&](const QString& pq) { return moved && pq == "/stat.htm" && ++failed == 1; };
        r.io.change = [&](const QString& pq, QByteArray* b) { if (moved && pq == "/opuslinks.htm") b->replace(" SIM", " X77"); };
        QVERIFY(!r.run([&](int done) { if (done >= 3 && !moved) moved = true, from = r.io.sent.size(); }));
        QVERIFY2(r.e.contains("expected spectrometer"), qPrintable(r.e));
        for (const QString& pq : r.io.sent.mid(from))
            QVERIFY2(!pq.startsWith("/cmd.htm") && !pq.startsWith("/cfg.htm?") && (failed == 0 || !pq.startsWith("/W") || r.io.sent.indexOf(pq) < r.io.sent.lastIndexOf("/stat.htm")), qPrintable(pq));
    }

    void cleaningHasOneDeadline() {
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 200;
        r.io.fails = [&](const QString& pq) {
            if (!r.stop || !pq.startsWith("/W")) return false;
            QThread::msleep(300);
            return true;
        };
        QElapsedTimer t;
        t.start();
        QVERIFY(!r.run([&](int done) { if (done >= 3) r.stop = true; }));
        QVERIFY(t.elapsed() < 15000);
        QVERIFY(r.io.shortest < 8000);   // what is left of it goes with each request (alone, a file has 12 s)
    }

    void timedRunEndedEarly() {
        for (const bool cut : {true, false}) {
            Rig r(0.02);
            QVERIFY(r.connect());
            r.s.minutes = 0.5;
            bool sent = false;
            QVERIFY2(r.run([&](int done) {
                QString type;
                int code = 0;
                if (cut && done >= 6 && !std::exchange(sent, true)) r.sim->handle("/cmd.htm?WRK=8&BRK=2", &type, &code);   // it ends by itself
            }), qPrintable(r.e));
            QCOMPARE(r.sc.meta["ended_early"].toBool(), cut);
            QCOMPARE(r.sc.meta["minutes"].toDouble() < 0.4, cut);
        }
    }

    void sameLengthOnly() {
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 2;
        QVERIFY2(r.run(), qPrintable(r.e));
        const int side = r.sc.meta["half_length"].toInt();
        QVERIFY(side > 1000);
        const QByteArray cut = alfie::shortened(r.file, side - 300);
        QVERIFY(!cut.isEmpty() && alfie::shortened(r.file, side + 1).isEmpty());
        Spectrum shorter, out, same;
        QVERIFY(harry::singleChannelFromFile(cut, r.s.low, r.s.high, FtOptions(), &shorter, &r.e));
        shorter.meta["half_length"] = side - 300;
        QCOMPARE(shorter.x, r.sc.x);   // the axes do not show it
        QVERIFY(!ratio(r.sc, shorter, kAbs, &out, &r.e));
        QVERIFY(r.e.contains("different resolutions"));
        QVERIFY(ratio(shorter, shorter, kPercentT, &same, &r.e));
        QVERIFY(ratio(r.sc, r.sc, kPercentT, &same, &r.e));
    }

    void lostSweepIsReported() {
        Rig r;
        QVERIFY(r.connect());
        r.s.scans = 6;
        int files = 0;
        r.io.fails = [&](const QString& pq) {
            if (!pq.startsWith("/W") || ++files != 3) return false;
            QString type;
            int code = 0;
            r.sim->handle(pq, &type, &code);   // its place is free, the file did not arrive
            return true;
        };
        QVERIFY2(r.run(), qPrintable(r.e));
        QCOMPARE(r.sc.meta["scans"].toInt(), 6);
        QCOMPARE(r.sc.meta["scans_missing"].toInt(), 1);
        QVERIFY(r.sc.meta["note"].toString().contains("1 scan lost"));
    }

    void stopKeepsWhatIsThere() {
        Rig one(0.4);   // a single sweep is a result
        QVERIFY(one.connect());
        one.s.scans = 60;
        QVERIFY2(one.run([&](int done) { if (done >= 1) one.stop = true; }), qPrintable(one.e));
        QCOMPARE(one.sc.meta["scans"].toInt(), 1);
        QVERIFY(one.atRest());
        Rig r;   // the sweeps the bench has listed when it is told to stop count
        QVERIFY(r.connect());
        r.s.scans = 60;
        int before = 0;
        QVERIFY2(r.run([&](int done) {
            if (done < 1 || before) return;
            before = done;
            QThread::msleep(600);
            r.stop = true;
        }), qPrintable(r.e));
        QVERIFY2(r.sc.meta["scans"].toInt() >= 5, qPrintable(QString::number(r.sc.meta["scans"].toInt())));
    }

    void laserNotMeasured() {
        Rig good, r;
        good.s.scans = r.s.scans = 2;
        QVERIFY(good.connect() && r.connect());
        r.io.change = [](const QString& pq, QByteArray* b) { if (pq.startsWith("/W")) b->replace("ALW", "ALX"); };
        QVERIFY2(good.run() && r.run(), qPrintable(good.e + r.e));
        QVERIFY(!good.sc.meta.contains("note") && !r.sc.meta.contains("laser_measured"));
        QVERIFY(r.sc.meta["note"].toString().contains("laser not measured"));
        QVERIFY(toCsv(r.sc).contains("laser not measured"));
        SpecFile f;
        QVERIFY(parseSpecFile(r.file, &f, &r.e) && f.param("ALW").isValid() && f.param("ALW").toDouble() == 0);
        Spectrum out;
        QVERIFY(ratio(r.sc, good.sc, kAbs, &out, &r.e));
        QVERIFY(out.meta["note"].toString().contains("for the background only"));
    }

    void previewPeakHasAScale() {
        Rig r;
        QVERIFY(r.connect());
        double peak = 0;
        QVERIFY(r.d.checkSignal(r.s, [&](const Spectrum& sc, double p, int) { peak = p; r.sc = sc; }, r.stop, 1, &r.e));
        QCOMPARE(r.sc.meta["peak_full_scale"].toInt(), 32768);
        QVERIFY(peak > 0 && peak <= 32768);
    }

    void checkSignalShowsWhatIsInTheBeam() {
        Rig r;
        QVERIFY(r.connect());
        double peak[3] = {};
        int n = 0;
        r.stop = false;
        QVERIFY2(r.d.checkSignal(r.s, [&](const Spectrum& sc, double p, int at) {
            QVERIFY(sc.detector.size() > 5000 && at >= 0 && at < sc.detector.size());
            QCOMPARE(sc.isEmpty(), n == 2);   // blocked: the interferogram alone, and the check goes on
            peak[n++] = p;
            r.sim->setSample(true);
            setSimBlocked(n == 2);
        }, r.stop, 3, &r.e), qPrintable(r.e));
        setSimBlocked(false);
        QCOMPARE(n, 3);
        QVERIFY2(peak[1] < 0.9 * peak[0] && peak[2] < 0.1 * peak[0], qPrintable(QStringLiteral("%1 %2 %3").arg(peak[0]).arg(peak[1]).arg(peak[2])));
    }

    void oneScanIsOneSweep() {   // one scan, or one direction only: the same spectrum as from both
        Rig both, one;
        both.s.scans = 4;
        one.s.scans = 1;
        QVERIFY(both.connect() && one.connect());
        QVERIFY2(both.run() && one.run(), qPrintable(both.e + one.e));
        QCOMPARE(one.sc.meta["scans"].toInt(), 1);
        double a = 0, d = 0;
        QCOMPARE(one.sc.size(), both.sc.size());
        for (int i = 0; i < one.sc.size(); ++i) a += both.sc.y[i], d += std::abs(one.sc.y[i] - both.sc.y[i]);
        QVERIFY2(d < 0.05 * a, qPrintable(QString::number(d / a)));
        Spectrum sc;   // and when the saved file is opened again
        QVERIFY2(harry::singleChannelFromFile(one.file, one.s.low, one.s.high, FtOptions(), &sc, &one.e), qPrintable(one.e));
        double k = 0;
        for (int i = 0; i < std::min(sc.size(), one.sc.size()); ++i) k = std::max(k, std::abs(sc.y[i] - one.sc.y[i]));
        QVERIFY(k < 1e-6);
    }

    void anotherBenchAtTheAddress() {   // while a check was unfinished: refused by its serial number, nothing sent to it
        Rig r;
        QVERIFY(r.connect());
        r.io.fails = [&r](const QString&) { return !r.io.sent.filter("WRK=3").isEmpty(); };   // the link is lost in the check
        QVERIFY(!r.d.checkSignal(r.s, nullptr, r.stop, 1, &r.e));
        r.io.fails = nullptr;
        QVERIFY(!r.io.sent.filter("WRK=3").isEmpty());
        r.io.sent.clear();
        const QString sn = r.id["serial"].toString();
        QVERIFY(!sn.isEmpty());
        r.io.change = [sn](const QString&, QByteArray* b) { b->replace(sn.toLatin1(), QByteArray(sn.size(), '7')); };
        QJsonObject id;
        QVERIFY(!r.d.connectBench(&id, &r.e));
        QCOMPARE(r.io.sent.filter("/cmd.htm").size(), 0);
    }

    void saturated() {
        Rig r;
        r.s.scans = 2;
        QVERIFY(r.connect());
        r.io.change = [](const QString& pq, QByteArray* b) {   // one value of each scan at the end of the converter's range
            if ((pq.startsWith("/W") || pq.startsWith("/A")) && b->size() > 50000) clip(b);
        };
        QVERIFY2(r.run(), qPrintable(r.e));
        QVERIFY2(r.sc.meta["note"].toString().startsWith("Detector saturated. Reduce the signal."), qPrintable(r.sc.meta["note"].toString()));
        Spectrum sc;
        QVERIFY2(r.d.checkSignal(r.s, [&](const Spectrum& c, double, int) { sc = c; }, r.stop, 1, &r.e), qPrintable(r.e));
        QVERIFY(sc.meta["saturated"].toBool());
    }

    void stopKeepsPairs() {
        for (const int want : {0, 6}) {   // stopped before the first scan; after six or so
            auto sim = std::make_shared<HarrySimulator>(M::Alfie);
            sim->setTimeScale(0.05);
            Wire io(sim);
            HarryDriver d(&io, M::Alfie);
            QJsonObject id;
            QString e;
            QVERIFY(d.connectBench(&id, &e));
            std::atomic_bool stop{false};
            QByteArray file;
            Spectrum sc;
            ScanSettings s = harry::defaults(M::Alfie);
            s.scans = 600;   // on a slow computer 60 could be over before the Stop
            const bool good = d.measure(s, HarryDriver::Run(), [&](int done, int, const BenchStatus&) { if (done >= want) stop = true; }, stop, &file, &sc, &e);
            QCOMPARE(good, want > 0);
            if (!good) QCOMPARE(e, QString("stopped"));
            else QVERIFY(sc.meta["scans"].toInt() >= 6 && sc.meta["scans"].toInt() < 600 && sc.meta["stopped_early"].toBool());
            BenchStatus st;
            QVERIFY(d.status(&st, &e));
            QVERIFY(st.state == "IDL" && st.resultFiles.isEmpty());
        }
    }

    void realScans() {   // files from the real bench, when they are on this computer (never in the repository)
        const QString dir = qEnvironmentVariable("LIBREIR_ALFIE_SCANS");
        if (dir.isEmpty()) QSKIP("LIBREIR_ALFIE_SCANS not set");
        QString e;
        SpecFile settings;
        double res = 4;
        for (const QFileInfo& i : QDir(dir).entryInfoList({"W*.0"}, QDir::Files, QDir::Name)) {
            QFile f(i.filePath());
            QVERIFY(f.open(QIODevice::ReadOnly));
            if (const QByteArray b = f.readAll(); !alfie::isScan(b) && parseSpecFile(b, &settings, &e))
                res = settings.param("RES", specfile::kAcquisition).toDouble();
        }
        alfie::ScanSum sum(res), single[2] = {alfie::ScanSum(res), alfie::ScanSum(res)};
        for (const QFileInfo& i : QDir(dir).entryInfoList({"W*.0"}, QDir::Files, QDir::Name)) {
            QFile f(i.filePath());
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray b = f.readAll();
            if (!alfie::isScan(b)) {
                QVERIFY(parseSpecFile(b, &settings, &e));
                continue;
            }
            alfie::RawScan r;
            QVERIFY2(alfie::readScan(b, &r, &e), qPrintable(e));
            QVERIFY2(sum.add(r, &e), qPrintable(e));
            if (sum.scans() == 1 || sum.scans() == 3) QVERIFY(single[sum.scans() / 2].add(r, &e));
        }
        QVERIFY(sum.scans() >= 5);
        auto spectrum = [&](const alfie::ScanSum& s, int zero) {
            Spectrum sc;
            FtOptions ft;
            ft.zeroFill = zero;
            if (!harry::singleChannelFromFile(writeSpecFile(s.file(settings)), 400, 4500, ft, &sc, &e)) qWarning() << e;
            return sc;
        };
        const Spectrum fine = spectrum(sum, 8);
        if (QFile out(qEnvironmentVariable("LIBREIR_ALFIE_OUT")); !out.fileName().isEmpty() && out.open(QIODevice::WriteOnly))
            for (int i = 0; i < fine.size(); ++i) out.write(QStringLiteral("%1,%2\n").arg(fine.x[i], 0, 'f', 4).arg(fine.y[i], 0, 'g', 8).toLatin1());
        QVERIFY(!fine.isEmpty());
        auto dip = [&](double lo, double hi) {   // the deepest point under a straight line between the ends
            QVector<int> k;
            for (int i = 0; i < fine.size(); ++i) if (fine.x[i] > lo && fine.x[i] < hi) k << i;
            double best = 1e9, at = 0;
            const int a = k.first(), b = k.last();
            for (int i : k) {
                const double line = fine.y[a] + (fine.y[b] - fine.y[a]) * (fine.x[i] - fine.x[a]) / (fine.x[b] - fine.x[a]);
                if (fine.y[i] / line < best) best = fine.y[i] / line, at = fine.x[i];
            }
            return at;
        };
        const double water = dip(1650, 1657), co2 = dip(660, 675), water2 = dip(3850, 3858);
        // the 100 % line of two single scans of the same direction
        const Spectrum a = spectrum(single[0], 2), b = spectrum(single[1], 2);
        double q = 0, m = 0;
        int n = 0;
        QVector<double> r;
        for (int i = 0; i < a.size(); ++i) if (a.x[i] > 1900 && a.x[i] < 2200) r << a.y[i] / b.y[i];
        for (int i = 0; i + 1 < r.size(); ++i) q += std::pow(r[i + 1] - r[i], 2), m += r[i], ++n;
        qInfo() << "water" << water << water2 << "CO2" << co2 << "100 % line" << 100 * m / n << "noise %" << 100 * std::sqrt(q / n / 2);
        QVERIFY(sum.laser() > settings.param("LWN").toDouble() + 1);   // the laser as measured, not the nominal one
        if (res != 4) return;   // the lines are resolved differently
        QVERIFY(std::abs(water - 1653.3) < 0.5);
        QVERIFY(co2 > 667.2 && co2 < 669);   // the Q branch runs up from 667.4: its deepest point lies a little higher at 4 cm-1
        QVERIFY(std::abs(m / n - 1) < 0.02 && std::sqrt(q / n / 2) < 0.001);
        // against the prototype (two columns, wavenumber and single channel), when it is there
        QFile proto(dir + "/prototype.txt");
        if (!proto.open(QIODevice::ReadOnly)) return;
        const Spectrum same = spectrum(sum, 4);
        QMap<int, double> theirs;
        const double step = 2 * settings.param("LWN").toDouble() / 32768;
        for (const QByteArray& l : proto.readAll().split('\n'))
            if (l.contains(' ')) theirs[qRound(l.split(' ')[0].toDouble() / step)] = l.split(' ')[1].toDouble();
        double x = 0, xx = 0, k = 0, dd = 0, top = 0;
        for (int i = 0; i < same.size(); ++i) {
            const double t = theirs.value(qRound(same.x[i] / step));
            x += t * same.y[i], xx += t * t, top = std::max(top, double(same.y[i]));
        }
        k = x / xx;
        for (int i = 0; i < same.size(); ++i) dd += std::pow(same.y[i] - k * theirs.value(qRound(same.x[i] / step)), 2);
        qInfo() << "against the prototype: rms of the maximum" << std::sqrt(dd / same.size()) / top;
        QVERIFY(std::sqrt(dd / same.size()) / top < 0.005);
    }

    void failedRunKeepsThePages() {
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        // the operator's Abort is not a failure to report
        s.setSimTimeScale(0.5);   // long enough to be caught running
        job(s, {{"cmd", "connect"}, {"host", alfie::kKey + "-sim"}});
        QVERIFY(s.handle({{"cmd", "background"}})["ok"].toBool());
        QVERIFY(s.handle({{"cmd", "abort"}, {"confirm", true}})["ok"].toBool());
        QVERIFY(s.waitIdle(30000));
        QCOMPARE(s.state()["last_error"].toString(), QString("aborted"));
        QDirIterator it(dir.path(), {"bench-pages-*"}, QDir::Dirs, QDirIterator::Subdirectories);
        QVERIFY(!it.hasNext());
        // another bench at the address (over the network): refused after its first page, which is kept
        HttpEmulator harry(std::make_shared<HarrySimulator>(M::Harry));
        QStringList asked;
        harry.onExchange = [&](const QJsonObject& o) { asked << o["request"].toString(); };
        QString why;
        QVERIFY2(harry.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        Session n(dir.path());
        n.setPollInterval(0);
        QVERIFY(n.handle({{"cmd", "connect"}, {"host", alfie::kKey + "@127.0.0.1:" + QString::number(harry.port())}})["ok"].toBool());
        QVERIFY(n.waitIdle(30000));
        QVERIFY(!n.isConnected());
        QVERIFY2(n.state()["last_error"].toString().contains("bench-pages-"), qPrintable(n.state()["last_error"].toString()));
        QCOMPARE(asked, QStringList{"GET /opuslinks.htm HTTP/1.1"});
        QDirIterator kept(dir.path(), {"opuslinks.htm"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(kept.hasNext());
        QString e;
        Wire io(std::make_shared<HarrySimulator>(M::Harry));
        HarryDriver d(&io, M::Alfie);
        QJsonObject id;
        QVERIFY(!d.connectBench(&id, &e));
        QVERIFY(e.contains("expected spectrometer"));
        QCOMPARE(io.sent, QStringList{"/opuslinks.htm"});
        QVERIFY(!d.pages().value("opuslinks.htm").isEmpty());
    }

    // a bare address: the bench's own first page says whether Harry or Alfie is there (both sit at 10.10.0.1)
    void bareAddressFindsTheBench() {
        HttpEmulator emu([] { auto s = std::make_shared<HarrySimulator>(M::Alfie); s->setTimeScale(0.01); return s; }());
        QStringList asked;
        emu.onExchange = [&](const QJsonObject& o) { asked << o["request"].toString(); };
        QString why;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir dir;
        Session s(dir.path());
        s.setPollInterval(0);
        const QString at = "127.0.0.1:" + QString::number(emu.port());
        job(s, {{"cmd", "connect"}, {"host", at}});
        QVERIFY2(s.isConnected(), qPrintable(s.state()["last_error"].toString()));
        QCOMPARE(s.state()["instrument"].toString(), alfie::kKey);
        QCOMPARE(s.state()["host"].toString(), alfie::kKey + "@" + at);
        QVERIFY(asked.size() >= 2);
        QCOMPARE(asked[0], QString("GET /opuslinks.htm HTTP/1.1"));   // Harry's check read one page, sent nothing
        QCOMPARE(asked[1], QString("GET /opuslinks.htm HTTP/1.1"));
        QVERIFY(s.handle({{"cmd", "disconnect"}})["ok"].toBool());
        // Harry at a bare address stays Harry
        HttpEmulator harry(std::make_shared<HarrySimulator>(M::Harry));
        QVERIFY2(harry.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        job(s, {{"cmd", "connect"}, {"host", "127.0.0.1:" + QString::number(harry.port())}});
        QVERIFY2(s.isConnected(), qPrintable(s.state()["last_error"].toString()));
        QCOMPARE(s.state()["instrument"].toString(), QString("harry"));
    }

    // the window's start: one read of the first page at the address says which bench is there; nothing else is sent
    void startupProbe() {
        for (const M model : {M::Harry, M::Alfie}) {
            HttpEmulator emu([model] { auto s = std::make_shared<HarrySimulator>(model); s->setTimeScale(0.01); return s; }());
            QStringList asked;
            emu.onExchange = [&](const QJsonObject& o) { asked << o["request"].toString(); };
            QString why;
            QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
            QTemporaryDir dir;
            Session s(dir.path());
            s.setPollInterval(0);
            QCOMPARE(s.state()["startup_probe"].toObject()["result"].toString(), QString("not asked"));
            QSignalSpy spy(&s, &Session::probed);
            QVERIFY(s.startProbe("127.0.0.1:" + QString::number(emu.port())));
            QCOMPARE(s.state()["startup_probe"].toObject()["result"].toString(), QString("asking"));
            QVERIFY(spy.wait(10000));
            const QString want = model == M::Alfie ? alfie::kKey : QStringLiteral("harry");
            QCOMPARE(spy.first().first().toString(), want);
            const QJsonObject p = s.state()["startup_probe"].toObject();
            QCOMPARE(p["result"].toString(), QString("found"));
            QCOMPARE(p["bench"].toString(), want);
            QVERIFY(!p["model"].toString().isEmpty());
            QCOMPARE(asked, QStringList{"GET /opuslinks.htm HTTP/1.1"});
            QVERIFY(!s.isConnected() && !s.isActive());
        }
        // nothing at the address: nothing found, said so
        quint16 closed = 0;
        {
            QTcpServer t;
            QVERIFY(t.listen(QHostAddress::LocalHost, 0));
            closed = t.serverPort();
        }
        QTemporaryDir dir;
        Session s(dir.path());
        QSignalSpy spy(&s, &Session::probed);
        QVERIFY(s.startProbe("127.0.0.1:" + QString::number(closed)));
        QVERIFY(spy.wait(10000));
        QCOMPARE(spy.first().first().toString(), QString());
        QCOMPARE(s.state()["startup_probe"].toObject()["result"].toString(), QString("nothing"));
        // the simulator and Sally are never asked
        QVERIFY(!s.startProbe("sim") && !s.startProbe("sally") && !s.startProbe(alfie::kKey + "-sim"));
        QCOMPARE(s.state()["startup_probe"].toObject()["result"].toString(), QString("skipped"));
    }

    // another LibreIR connected to the bench: the start-up probe sends nothing to it
    void startupProbeLeavesALockedBenchAlone() {
        HttpEmulator emu([] { auto s = std::make_shared<HarrySimulator>(M::Harry); s->setTimeScale(0.01); return s; }());
        QStringList asked;
        emu.onExchange = [&](const QJsonObject& o) { asked << o["request"].toString(); };
        QString why;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir dir;
        Session a(dir.path()), b(dir.path());
        a.setPollInterval(0), b.setPollInterval(0);
        const QString at = "127.0.0.1:" + QString::number(emu.port());
        job(a, {{"cmd", "connect"}, {"host", at}});
        QVERIFY(a.isConnected());
        const int before = asked.size();
        QSignalSpy spy(&b, &Session::probed);
        QVERIFY(b.startProbe(at));
        QVERIFY(spy.wait(10000));
        QCOMPARE(spy.first().first().toString(), QString());
        const QJsonObject p = b.state()["startup_probe"].toObject();
        QCOMPARE(p["result"].toString(), QString("skipped"));
        QVERIFY2(p["why"].toString().contains("another LibreIR"), qPrintable(p["why"].toString()));
        QCOMPARE(asked.size(), before);
        // the first one is not disturbed: still connected, the bench still its own (its lock still held: nobody else gets it)
        QVERIFY(a.isConnected());
        QVERIFY(!lockFree(at));
        QVERIFY(a.handle({{"cmd", "disconnect"}})["ok"].toBool());
        // once it has let go, the bench is asked (and the lock tried is not kept: a connect still works)
        QSignalSpy again(&b, &Session::probed);
        QVERIFY(b.startProbe(at));
        QVERIFY(again.wait(10000));
        QCOMPARE(again.first().first().toString(), QString("harry"));
        job(a, {{"cmd", "connect"}, {"host", at}});
        QVERIFY(a.isConnected());
    }

    // the lock is held for the whole request: another LibreIR cannot connect to the bench while it is being asked
    void startupProbeHoldsTheLock() {
        HeldBench bench;
        QTemporaryDir dir;
        Session s(dir.path());
        QSignalSpy spy(&s, &Session::probed);
        QVERIFY(lockFree(bench.at()));
        QVERIFY(s.startProbe(bench.at(), 60000));
        QTRY_VERIFY_WITH_TIMEOUT(bench.got.contains("\r\n\r\n"), 10000);   // the request is in, the answer not yet
        QVERIFY(bench.got.startsWith("GET /opuslinks.htm "));
        QVERIFY(!lockFree(bench.at()));
        bench.answer();
        QVERIFY(spy.wait(10000));
        QCOMPARE(spy.first().first().toString(), QString("harry"));
        QCOMPARE(s.state()["startup_probe"].toObject()["model"].toString(), QString("TEST BENCH"));
        QVERIFY(lockFree(bench.at()));   // let go once answered
        QCOMPARE(bench.connections, 1);
        // a host the connect takes for a network address is asked: one with a kind before it, too
        QVERIFY(!isSimulatedHost("SIMLAB.example.org") && isSimulatedHost("sim") && isSimulatedHost("alfie-sim"));
        HeldBench selene;
        QSignalSpy spy2(&s, &Session::probed);
        QVERIFY(s.startProbe("selene@" + selene.at(), 60000));
        QTRY_VERIFY_WITH_TIMEOUT(selene.got.contains("\r\n\r\n"), 10000);
        selene.answer();
        QVERIFY(spy2.wait(10000));
        QCOMPARE(spy2.first().first().toString(), QString("harry"));
    }

    // one deadline for the whole probe: no answer in time is nothing found; a deadline already over sends nothing
    void startupProbeDeadline() {
        HeldBench bench;
        QTemporaryDir dir;
        Session s(dir.path());
        QSignalSpy spy(&s, &Session::probed);
        QVERIFY(s.startProbe(bench.at(), 300));
        QVERIFY(spy.wait(10000));   // the bench took the request and never answered
        QCOMPARE(spy.first().first().toString(), QString());
        QCOMPARE(s.state()["startup_probe"].toObject()["result"].toString(), QString("nothing"));
        QVERIFY(lockFree(bench.at()));
        HeldBench late;
        QSignalSpy spy2(&s, &Session::probed);
        QVERIFY(s.startProbe(late.at(), 0));
        QVERIFY(spy2.wait(10000));
        const QJsonObject p = s.state()["startup_probe"].toObject();
        QCOMPARE(p["result"].toString(), QString("skipped"));
        QVERIFY2(p["why"].toString().contains("too late"), qPrintable(p["why"].toString()));
        QCoreApplication::processEvents();
        QCOMPARE(late.connections, 0);
    }

    // the program closed while the bench is being asked: it ends (no crash, nothing told afterwards), the lock let go
    void startupProbeAtClose() {
        HeldBench bench;
        QTemporaryDir dir;
        auto s = std::make_unique<Session>(dir.path());
        QVERIFY(s->startProbe(bench.at(), 1000));
        QTRY_VERIFY_WITH_TIMEOUT(bench.got.contains("\r\n\r\n"), 10000);
        s.reset();   // joins the worker: the request ends at its deadline
        QCoreApplication::processEvents();
        QVERIFY(lockFree(bench.at()));
    }

    // one LibreIR per bench on this computer: a second program is refused until the first disconnects
    void oneProgramPerBench() {
        HttpEmulator emu([] { auto s = std::make_shared<HarrySimulator>(M::Alfie); s->setTimeScale(0.01); return s; }());
        QString why;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir dir;
        Session a(dir.path()), b(dir.path());
        a.setPollInterval(0), b.setPollInterval(0);
        const QString at = "127.0.0.1:" + QString::number(emu.port());
        job(a, {{"cmd", "connect"}, {"host", alfie::kKey + "@" + at}});
        QVERIFY(a.isConnected());
        int before = 0;
        emu.onExchange = [&](const QJsonObject&) { ++before; };
        QVERIFY(b.handle({{"cmd", "connect"}, {"host", at}})["ok"].toBool());   // the same bench, named without its kind
        QVERIFY(b.waitIdle(30000));
        QVERIFY(!b.isConnected());
        QVERIFY2(b.state()["last_error"].toString().contains("another LibreIR on this computer"), qPrintable(b.state()["last_error"].toString()));
        QCOMPARE(before, 0);   // refused before anything was asked
        job(a, {{"cmd", "connect"}, {"host", alfie::kKey + "@" + at}});   // the first may connect again
        QVERIFY(a.isConnected());
        QVERIFY(a.handle({{"cmd", "disconnect"}})["ok"].toBool());
        job(b, {{"cmd", "connect"}, {"host", at}});
        QVERIFY2(b.isConnected(), qPrintable(b.state()["last_error"].toString()));
        QVERIFY(b.handle({{"cmd", "disconnect"}})["ok"].toBool());
#ifndef Q_OS_WIN
        // a lock file left behind by a crash (an empty one, or one naming a process that is gone) does not block
        const QString left = "/tmp/libreir-bench-127.0.0.1_" + QString::number(emu.port()) + ".lock";
        for (const QByteArray& inside : {QByteArray(), QByteArray("999999999")}) {
            QFile f(left);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(inside);
            f.close();
            job(b, {{"cmd", "connect"}, {"host", at}});
            QVERIFY2(b.isConnected(), qPrintable(b.state()["last_error"].toString()));
            QVERIFY(b.handle({{"cmd", "disconnect"}})["ok"].toBool());
        }
#endif
    }

    // what is sent is held against the connected bench's own list, not only LibreIR's
    void againstItsOwnList() {
        auto listed = alfie::values(alfie::simStaticPage("/cfg.htm", "none", {}));
        ScanSettings s = harry::defaults(M::Alfie);
        s.filter = 1;
        s.waitReady = 34;
        QString why;
        QVERIFY2(alfie::fitsLists(harry::measureRequest(s, false, 1, -1, M::Alfie), listed, &why), qPrintable(why));
        listed["OPF"] = "*!0=Open@";
        QVERIFY(!alfie::fitsLists(harry::measureRequest(s, false, 1, -1, M::Alfie), listed, &why) && why.contains("OPF=1"));
        s.filter = 0;
        s.minutes = 1;
        listed.remove("MIN");
        QVERIFY(!alfie::fitsLists(harry::measureRequest(s, false, 1, -1, M::Alfie), listed, &why) && why.contains("MIN"));
    }

    void backgroundStaysWithItsBench() {
        HttpEmulator emu([] { auto s = std::make_shared<HarrySimulator>(M::Alfie); s->setTimeScale(0.01); return s; }());
        QString why;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        job(s, {{"cmd", "background"}});
        connectSim(s);
        QVERIFY(s.state()["background"].toObject()["valid"].toBool());   // the same simulator again
        job(s, {{"cmd", "connect"}, {"host", alfie::kKey + "@127.0.0.1:" + QString::number(emu.port())}});
        QVERIFY(!s.state()["background"].toObject()["valid"].toBool());
        QVERIFY(!s.state()["capabilities"].toObject()["direct_command"].toBool());
    }

    // a run that goes wrong half-way leaves the bench at rest, with nothing listed
    void brokenRunsLeaveNothing() {
        for (const QString& way : {"answer lost", "status lost", "status lost, preview", "answer lost, preview", "stop lost", "abort", "old files"}) {
            auto sim = std::make_shared<HarrySimulator>(M::Alfie);
            sim->setTimeScale(0.05);
            Wire io(sim);
            HarryDriver d(&io, M::Alfie);
            QJsonObject id;
            QString e;
            QVERIFY(d.connectBench(&id, &e));
            std::atomic_bool stop{false}, abort{false};
            int scans = 0;
            const bool preview = way.endsWith("preview");
            if (way.startsWith("answer lost")) io.loses = [&](const QString& pq) { return pq.contains(preview ? "WRK=3" : "WRK=1"); };
            if (way.startsWith("status lost"))
                io.fails = [&](const QString& pq) { return io.sent.filter(preview ? "WRK=3" : "WRK=1").size() && pq == "/stat.htm" && ++io.lost > 1 && io.lost < 5; };
            if (way == "stop lost") io.fails = [&](const QString& pq) { return pq.contains("BRK=2") && ++io.lost < 3; };
            if (way == "old files") {   // left by a run nobody fetched; one of them cannot be read
                QString type;
                int status = 0;
                ScanSettings two = harry::defaults(M::Alfie);
                two.scans = 1;
                sim->setTimeScale(0.001);
                sim->handle(harry::measureRequest(two, false, 1, -1, M::Alfie), &type, &status);
                QThread::msleep(30);
                io.fails = [&](const QString& pq) { return pq.startsWith("/W"); };
            }
            HarryDriver::Run run;
            run.abort = &abort;
            QByteArray file;
            Spectrum sc;
            const auto s = harry::defaults(M::Alfie);
            const bool good = preview ? d.checkSignal(s, nullptr, stop, 0, &e)
                                      : d.measure(s, run, [&](int done, int, const BenchStatus&) { if ((scans = done) >= 3 && way == "abort") abort = true; },
                                                  stop, &file, &sc, &e);
            QVERIFY2(good == (way == "stop lost"), qPrintable(way + ": " + e));
            if (way == "abort") QCOMPARE(e, QString("aborted"));
            if (way == "stop lost") QCOMPARE(io.sent.filter("BRK=2").size(), 3);
            if (preview) QCOMPARE(io.sent.last(), alfie::checkSignalEnd());
            if (way == "old files") {
                QVERIFY2(e.contains("earlier result"), qPrintable(e));
                QVERIFY(io.sent.filter("WRK=").isEmpty());
                continue;
            }
            if (way != "abort") QVERIFY(io.sent.filter("BRK=1").isEmpty());
            io.fails = io.loses = nullptr;
            BenchStatus st;
            QVERIFY(d.status(&st, &e));
            QVERIFY2(st.state == "IDL" && st.resultFiles.isEmpty(), qPrintable(way));
        }
    }

    void laserFarOff() {   // no silent use of a scale that cannot be right
        alfie::ScanSum sum(4);
        auto sim = std::make_shared<HarrySimulator>(M::Alfie);
        QVERIFY(sum.fits(11615));   // no scan yet, nothing to compare
        sim->setTimeScale(0.02);
        Wire io(sim);
        HarryDriver d(&io, M::Alfie);
        QJsonObject id;
        QString e;
        QVERIFY(d.connectBench(&id, &e));
        io.change = [](const QString& pq, QByteArray* b) {   // the nominal value of the settings file, 1 % away
            SpecFile f;
            QString why;
            if (!pq.startsWith("/W") || alfie::isScan(*b) || !parseSpecFile(*b, &f, &why)) return;
            for (SpecBlock& k : f.blocks) if (k.params.contains("LWN")) k.params["LWN"] = 11500.0;
            *b = writeSpecFile(f);
        };
        QByteArray file;
        Spectrum sc;
        std::atomic_bool stop{false};
        QVERIFY(!d.measure(harry::defaults(M::Alfie), HarryDriver::Run(), nullptr, stop, &file, &sc, &e));
        QVERIFY2(e.contains("laser as measured"), qPrintable(e));
    }

    void checkSignalRequest() {   // as recorded from the original software (names left empty)
        ScanSettings s = harry::defaults(M::Alfie);
        const QString q = alfie::checkSignalRequest(s, 11615.305517);
        QCOMPARE(q, QString("/cmd.htm?WRK=3&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=10.452157&SRC=101&HPF=1&BMS=1"
                            "&DTC=0xFE60&VEL=7.5&AQM=DD&HFW=11605.305517&LFW=10.000000&SON=0&PGN=1&OPF=0&CMA=0&COR=0&CHN=1&SOT=0"
                            "&NSS=1&RDX=42&FSS=0&REP=1"));
        QString why;
        QVERIFY2(harry::checkRequest(q, &why, false, M::Alfie), qPrintable(why));
        s.filter = 1;
        s.highPass = 0;
        QVERIFY(harry::checkRequest(alfie::checkSignalRequest(s, 11615.305517), &why, false, M::Alfie));
        for (const auto& [from, to] : {std::pair<const char*, const char*>{"NSS=1&", "NSS=2&"}, {"FSS=0", "FSS=1"}, {"HFW=11605", "HFW=15605"},
                                       {"OPF=0", "OPF=7"}, {"RES=10.452157", "RES=4.000000"}, {"&REP=1", "&REP=1&APT=1"}})
            QVERIFY2(!harry::checkRequest(QString(q).replace(from, to), &why, false, M::Alfie), from);
        QVERIFY(!harry::checkRequest(q, &why, false, M::Harry) && !harry::checkRequest(q, &why, false, M::Selene));
    }

    // every way out of Check signal: the bench idle, no file left, the closing command last, never Abort
    void checkSignal() {
        const QString end = "/cmd.htm?WRK=8&ABP=-1";
        for (const QString& way : {"count", "stop", "early", "lost", "text", "refused", "spoiled"}) {
            auto sim = std::make_shared<HarrySimulator>(M::Alfie);
            sim->setTimeScale(way == "early" ? 2 : 0.05);
            Wire io(sim);
            HarryDriver d(&io, M::Alfie);
            QJsonObject id;
            QString e;
            QVERIFY(d.connectBench(&id, &e));
            io.sent.clear();
            std::atomic_bool stop{false};
            int n = 0;
            io.change = [&](const QString& pq, QByteArray* b) {
                const bool file = pq.startsWith("/A") && b->size() > 5000;
                if (way == "early" && pq.contains("WRK=3")) stop = true;
                if (way == "text" && file) *b = "not a file";
                if (way == "spoiled" && file) b->replace(b->size() / 2, 20000, QByteArray(20000, '\0'));
            };
            if (way == "refused") io.fails = [](const QString& pq) { return pq.contains("WRK=3"); };
            if (way == "lost") io.fails = [&](const QString& pq) { return pq == "/stat.htm" && n == 1 && ++io.lost <= 3; };
            double peak = 0;
            const bool good = d.checkSignal(harry::defaults(M::Alfie), [&](const Spectrum& sc, double p, int) {
                ++n;
                peak = p;
                QCOMPARE(sc.meta["laser_wavenumber"].toDouble(), alfie::kSimLaser);
                if (way == "stop" && n == 2) stop = true;
            }, stop, way == "count" ? 3 : 0, &e);
            QVERIFY2(good == (way == "count" || way == "stop" || way == "early"), qPrintable(way + ": " + e));
            QCOMPARE(n, way == "count" ? 3 : way == "stop" ? 2 : way == "lost" ? 1 : 0);
            if (n) QVERIFY2(peak > 5000 && peak < 32768, qPrintable(QString::number(peak)));
            QCOMPARE(io.sent.last(), end);
            QCOMPARE(io.sent.count(end), 1);
            for (const QString& pq : io.sent) QVERIFY(!pq.contains("BRK=1") && !pq.contains("ABP=-9"));
            QCOMPARE(io.sent.filter("BRK=2").size(), way == "early" ? 1 : 0);
            BenchStatus st;
            QVERIFY(d.status(&st, &e));
            QVERIFY2(st.state == "IDL" && st.resultFiles.isEmpty(), qPrintable(way));
        }
    }

    void checkSignalThenMeasure() {   // the session: stopped, closed while it runs, and a measurement after it
        QTemporaryDir dir;
        {
            Session s(dir.path());
            connectSim(s);
            job(s, {{"cmd", "check_signal"}, {"count", 2}});
            QCOMPARE(s.state()["shown"].toString(), QString("check"));
            QVERIFY(s.background().isEmpty());
            job(s, {{"cmd", "background"}});
            QVERIFY(s.handle({{"cmd", "check_signal"}})["ok"].toBool());
            QCOMPARE(s.state()["shown"].toString(), QString("check"));   // waiting for the first curve
            const QJsonObject again = s.handle({{"cmd", "check_signal"}});   // a second click: no second job
            QVERIFY(again["ok"].toBool() && !again["started"].toBool());
            QTRY_VERIFY_WITH_TIMEOUT(s.state()["check_signal"].toObject()["previews"].toInt() >= 1, 60000);
            QVERIFY(s.handle({{"cmd", "disconnect"}})["ok"].toBool());   // stops it first
            QVERIFY(!s.isConnected() && !s.isActive() && s.state()["last_ok"].toBool());
            QStringList out;
            for (const auto& en : s.log()->since(0, 100000)) if (en.kind == "out") out << en.text;
            QCOMPARE(out.filter("WRK=8&ABP=-1").size(), 2);   // the end of each check, once
            connectSim(s);
            QVERIFY(s.handle({{"cmd", "check_signal"}})["ok"].toBool());
        }   // closed: must not hang or fall over
    }

    void realPreviews() {   // previews recorded from the real bench, when they are on this computer
        const QString dir = qEnvironmentVariable("LIBREIR_ALFIE_PREVIEWS");
        if (dir.isEmpty()) QSKIP("LIBREIR_ALFIE_PREVIEWS not set");
        QString e;
        int n = 0;
        for (const QFileInfo& i : QDir(dir).entryInfoList({"A*.0"}, QDir::Files, QDir::Name)) {
            QFile f(i.filePath());
            QVERIFY(f.open(QIODevice::ReadOnly));
            const QByteArray b = f.readAll();
            if (!alfie::isScan(b)) continue;
            alfie::RawScan r;
            QVERIFY2(alfie::readScan(b, &r, &e), qPrintable(e));
            alfie::ScanSum sum(alfie::kCheckResolution);
            QVERIFY2(sum.add(r, &e), qPrintable(i.fileName() + ": " + e));
            SpecFile settings;
            SpecBlock ins;
            ins.type = specfile::kInstrument;
            ins.isParams = true;
            ins.params["LWN"] = 11615.305517;
            settings.blocks = {ins};
            const SpecFile out = sum.file(settings);
            const double low = 32768 * out.param("MNY", specfile::kSampleIfgParams).toDouble();
            if (++n <= 2) qInfo() << i.fileName() << "peak" << low << "at" << sum.center(0) << "laser" << sum.laser();
            QVERIFY2(low < -17000 && low > -19000, qPrintable(QString::number(low)));   // (the original software's numbers are 1.26 times these)
        }
        QVERIFY(n > 10);
    }

    void strictSimulator() {
        HarrySimulator sim(M::Alfie);
        QString type;
        int status = 0;
        QVERIFY(!sim.handle(harry::measureRequest(ScanSettings()), &type, &status).contains("Call stat.htm"));
        QCOMPARE(harry::parseStatus(sim.handle("/stat.htm", &type, &status), true)["MSTCO"], QString("IDL"));
        QVERIFY(sim.handle("/msg.htm", &type, &status).contains("AMD"));
        QVERIFY(sim.handle(harry::measureRequest(harry::defaults(M::Alfie), false, 1, -1, M::Alfie), &type, &status).contains("Call stat.htm"));
    }

    void warningsInPlainWords() {
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        QCOMPARE(s.state()["health"].toObject()["level"].toString(), QString("green"));
        job(s, {{"cmd", "sim"}, {"fault", "warning"}});
        const QJsonObject h = s.state()["health"].toObject();
        QCOMPARE(h["level"].toString(), QString("yellow"));
        for (const auto& [id, word] : {std::pair<const char*, const char*>{"source", "noise"}, {"laser", "shifted"}, {"ready", "performance test"}}) {
            const QJsonObject p = partOf(h, id);
            QCOMPARE(p["level"].toString(), QString("yellow"));
            QCOMPARE(p["state"].toString(), QString("Warning"));   // known, not "Unknown"
            QString all = p["advice"].toString();
            for (const QJsonValue& v : p["values"].toArray()) all += " " + v.toObject()["value"].toString();
            QVERIFY2(all.contains(word), qPrintable(all));
            QVERIFY2(all.contains("polystyrene"), qPrintable(all));
        }
        for (const char* id : {"detector", "interferometer", "automation"}) QCOMPARE(partOf(h, id)["level"].toString(), QString("green"));
        const QJsonArray list = partOf(h, "messages")["values"].toArray();
        QCOMPARE(list.size(), 4);   // three messages and the counter
        QCOMPARE(list[0].toObject()["name"].toString(), QString("Message 60153"));
        job(s, {{"cmd", "sim"}, {"fault", "error"}});
        QCOMPARE(s.state()["health"].toObject()["level"].toString(), QString("red"));
        QCOMPARE(partOf(s.state()["health"].toObject(), "messages")["state"].toString(), QString("Unknown"));
    }

    void sessionOnSimulator() {
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        const QJsonObject st = s.state(), cap = st["capabilities"].toObject();
        QCOMPARE(st["instrument"].toString(), alfie::kKey);
        QVERIFY(!cap["vacuum"].toBool() && cap["check_signal"].toBool() && !cap["microscope"].toBool());
        QVERIFY(cap["film_check"].toBool());
        QCOMPARE(cap["resolutions"].toArray().size(), harry::resolutions(M::Alfie).size());
        QVERIFY(!cap["choices"].toObject().contains("APT") && !cap["choices"].toObject().contains("GNS"));
        // the window sends every field it has: what the bench does not have is left out, not refused
        const QJsonObject own = st["settings"].toObject();   // the bench's transmission method
        QVERIFY(own["resolution"].toDouble() == 4 && own["scans"].toInt() == 16 && own["low"].toDouble() == 700 && own["high"].toDouble() == 4000);
        const QJsonObject r = s.handle({{"cmd", "set"}, {"low", 400}, {"resolution", 2}, {"scans", 4}, {"aperture_um", 4000}, {"velocity", 7.5},
                                        {"low_pass", ""}, {"gain_sample", 0}, {"live_view", true}});
        QVERIFY2(r["ok"].toBool(), qPrintable(r["error"].toString()));
        QCOMPARE(r["settings"].toObject()["aperture_um"].toInt(), 0);
        QCOMPARE(r["settings"].toObject()["velocity"].toString(), QString("7.5"));
        QVERIFY(!r["settings"].toObject()["live_view"].toBool());
        QVERIFY(!s.handle({{"cmd", "set"}, {"velocity", 10}})["ok"].toBool());
        job(s, {{"cmd", "background"}});
        job(s, {{"cmd", "measure"}, {"name", "film"}});
        double x = 0, y = 0;
        QVERIFY(strongestBand(s.result(), &x, &y, 650, 750));
        QVERIFY2(std::abs(x - 698) < 1.5, qPrintable(QString::number(x)));
        // computed again with other calculation options, from its own file
        QVERIFY(s.handle({{"cmd", "set"}, {"zero_filling", 4}})["ok"].toBool());
        QVERIFY(strongestBand(s.result(), &x, &y, 650, 750) && std::abs(x - 698) < 1);
        // its file opens again with the same wavenumbers
        QDirIterator it(dir.path(), {"film_001.0"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(it.hasNext());
        Spectrum again;
        QString e;
        QVERIFY2(readSpectrumFile(it.next(), &again, &e), qPrintable(e));
        QCOMPARE(again.meta["laser_wavenumber"].toDouble(), alfie::kSimLaser);
    }

    // NIST SRM 1921b certificate (issue 15 September 2026), table 4: certified band minimum wavenumbers (vacuum) and
    // expanded uncertainties (k = 4) of the bands used
    void filmReferencesAsCertified() {
        const double cert[8][2] = {{3060.16, 0.25}, {2849.48, 0.49}, {1942.97, 0.66}, {1601.29, 0.10},
                                   {1582.98, 0.09}, {1154.50, 0.20}, {1028.27, 0.33}, {906.63, 0.36}};
        QCOMPARE(film::references().size(), 8);
        for (int i = 0; i < 8; ++i) {
            QCOMPARE(film::references()[i].position, cert[i][0]);
            QCOMPARE(film::references()[i].uncertainty, cert[i][1]);
        }
    }
    void filmCheck() {
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        QVERIFY(s.handle({{"cmd", "set"}, {"resolution", 8}, {"scans", 2}})["ok"].toBool());
        job(s, {{"cmd", "background"}});
        const Spectrum mine = s.background();
        job(s, {{"cmd", "film_check"}});
        QJsonObject r = s.state()["film_check"].toObject();
        QCOMPARE(r["bands"].toArray().size(), film::references().size());
        QVERIFY2(r["level"].toString() == "green", QJsonDocument(r).toJson());
        QVERIFY(std::abs(r["largest_shift"].toDouble()) < 0.4);
        QCOMPARE(r["laser_wavenumber"].toDouble(), alfie::kSimLaser);   // nominal
        QVERIFY(std::abs(r["laser_measured"].toDouble() - alfie::kSimLaser - 4.3) < 0.05);
        QVERIFY(film::toCsv(r).contains("Laser wavenumber measured"));
        QCOMPARE(s.state()["settings"].toObject()["low"].toDouble(), 700.0);
        // the operator's background and settings are as they were; the film is shown with its own background
        QCOMPARE(s.background().y, mine.y);
        QCOMPARE(s.state()["settings"].toObject()["resolution"].toDouble(), 8.0);
        QCOMPARE(s.result().title, QString("polystyrene_check_001"));
        QVERIFY(QFile::exists(r["file"].toString()));
        job(s, {{"cmd", "measure"}, {"name", "after"}});   // and still fits
        // the simulated warning: a scale 0.02 % off, inside the limit; the fault: 0.06 %, outside
        job(s, {{"cmd", "sim"}, {"fault", "warning"}});
        job(s, {{"cmd", "film_check"}});
        r = s.state()["film_check"].toObject();
        QVERIFY2(r["level"].toString() == "green", QJsonDocument(r).toJson());
        QVERIFY2(std::abs(r["scale_error"].toDouble() - 2e-4) < 0.4e-4, QJsonDocument(r).toJson());
        QVERIFY(r["advice"].toArray()[0].toString().contains("grows with the wavenumber"));
        job(s, {{"cmd", "sim"}, {"fault", "error"}});
        job(s, {{"cmd", "film_check"}});
        r = s.state()["film_check"].toObject();
        QCOMPARE(r["level"].toString(), QString("red"));
        QVERIFY(std::abs(r["scale_error"].toDouble() - 6e-4) < 0.4e-4);
        QVERIFY(r["advice"].toArray()[0].toString().contains("laser"));
        // a fault is not explained away by a milder message
        const QJsonObject fault{{"diag", QJsonArray{QJsonObject{{"id", "DIAG_RDY"}, {"name", "Ready"}, {"result", "ERROR"}}}},
                                {"messages", QJsonArray{QJsonObject{{"id", "60139"}, {"code", 60139}, {"text", "x"}}}}};
        const QJsonObject ready = partOf(health::evaluate(alfie::kKey, true, fault, BenchStatus()), "ready");
        QCOMPARE(ready["level"].toString(), QString("red"));
        QVERIFY(!QJsonDocument(ready).toJson().contains("Not a fault"));
        // not on the other benches
        Session h(dir.path());
        h.setSimTimeScale(0.01);
        h.setPollInterval(0);
        job(h, {{"cmd", "connect"}, {"host", "sim"}});
        QVERIFY(!h.handle({{"cmd", "film_check"}})["ok"].toBool());
    }

    // the calculation on made spectra
    void filmVerdicts() {
        auto make = [](double step, double width, double scale, double offset, double noise, bool film, double grey = 1) {
            Spectrum s;
            s.ordinate = kAbs;
            std::mt19937 rng(7);
            std::normal_distribution<double> n(0, 1);
            for (double x = 4000; x >= 400; x -= step) {
                const double w = (x - offset) / (1 + scale);
                double a = 0, sum = 0;   // seen through a Gaussian of this width
                for (double d = -2 * width; d <= 2 * width + 1e-9; d += width / 4) {
                    const double g = std::exp(-d * d / (width * width) * 2.77);
                    a += g * (film ? alfie::builtInFilm(w + d, 1) : 0);
                    sum += g;
                }
                const double t = grey * (std::pow(10.0, -a / sum) + noise / 100 * n(rng));
                s.x << x;
                s.y << -std::log10(t);
            }
            return s;
        };
        auto run = [&](double width, double scale, double offset, double noise, bool film = true) {
            return film::check(make(0.354, width, scale, offset, noise, film), make(1.418, width, scale, offset, noise, film));
        };
        film::Report r = run(2, 0, 0, 0.01);
        QCOMPARE(r.level, QString("green"));
        QVERIFY2(std::abs(r.noise - 0.01) < 0.003, qPrintable(QString::number(r.noise)));
        r = run(2, -5e-4, 0, 0.01);
        QCOMPARE(r.level, QString("red"));
        QVERIFY(std::abs(r.scale + 5e-4) < 0.3e-4 && r.advice[0].contains("grows with the wavenumber"));
        r = run(2, 0, 1.6, 0.01);   // the same everywhere: not the laser
        QCOMPARE(r.level, QString("red"));
        QVERIFY2(r.advice[0].contains("does not grow"), qPrintable(r.advice[0]));
        r = run(12, 0, 0, 0.01);
        QVERIFY2(r.level != "green", qPrintable(QString::number(r.a1583)));
        r = run(2, 0, 0, 0.3);
        QVERIFY(r.level != "green" && r.advice.join(' ').contains("noise"));
        r = run(2, 0, 0, 0.02, false);
        QCOMPARE(r.level, QString("red"));
        QVERIFY(!r.film && r.verdict.contains("No polystyrene"));
        QVERIFY(!film::check(Spectrum(), Spectrum()).film);
        // a grey film (20 % of the light everywhere): the same noise in absorbance, so the same bands placed; the %T noise
        // is a fifth, and is turned into absorbance at the measured 20 %, not at 100 %
        auto placed = [](const film::Report& x) { int k = 0; for (const auto& b : x.bands) k += std::isfinite(b.found); return k; };
        for (double noise : {0.05, 0.2, 0.5}) {
            const film::Report clear = run(2, 0, 0, noise), grey = film::check(make(0.354, 2, 0, 0, noise, true, 0.2), make(1.418, 2, 0, 0, noise, true, 0.2));
            QVERIFY2(std::abs(grey.noise - 0.2 * clear.noise) < 0.02 * clear.noise + 1e-3, qPrintable(QString("%1 %2").arg(grey.noise).arg(clear.noise)));
            QVERIFY2(std::abs(grey.noiseA - clear.noiseA) < 0.1 * clear.noiseA, qPrintable(QString("%1 %2").arg(grey.noiseA).arg(clear.noiseA)));
            QVERIFY2(placed(grey) == placed(clear), qPrintable(QString("noise %1: %2 placed, clear %3").arg(noise).arg(placed(grey)).arg(placed(clear))));
        }
        const QByteArray csv = film::toCsv(run(2, 0, 0, 0.01).toJson());
        QVERIFY(csv.contains("reference_cm-1,"));
        QVERIFY(!csv.contains("nan"));
    }

    void savedPages() {   // the real bench's pages, when they are on this computer
        const QString dir = qEnvironmentVariable("LIBREIR_ALFIE_PAGES");
        if (dir.isEmpty()) QSKIP("LIBREIR_ALFIE_PAGES not set");
        auto read = [&](const char* n) {
            QFile f(dir + "/" + n);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QString a, b, why;
        QVERIFY(alfie::identity(read("opuslinks.htm"), &a, &b));
        QVERIFY2(alfie::knownBench(read("cfg.htm"), &why), qPrintable(why));
        // the simulator lists exactly what the bench lists, for every parameter LibreIR sends or offers
        const auto real = alfie::values(read("cfg.htm")), sim = alfie::values(alfie::simStaticPage("/cfg.htm", "none", {}));
        for (auto it = sim.begin(); it != sim.end(); ++it) {
            if (it.key() == "BRK" || it.key() == "+_ITC") continue;
            QCOMPARE(it.value(), real.value(it.key()));
        }
        for (const char* k : {"AMD", "LPF", "APT", "PHR", "LCL", "LCH", "GNS", "DDM", "DLR"}) QVERIFY2(!real.contains(k), k);
        QCOMPARE(harry::parseStatus(read("stat.htm"), true)["MSTCO"], QString("IDL"));
        QVERIFY(!harry::parseStatus(read("stat.htm"), true).contains("DAFI"));
        const QJsonObject report{{"diag", harry::parseDiagnosticRows(read("diag.htm"))}, {"messages", harry::parseMessages(read("msg.htm"))}};
        QCOMPARE(report["messages"].toArray().size(), 3);
        const QJsonObject h = health::evaluate(alfie::kKey, true, report, BenchStatus());
        QCOMPARE(h["level"].toString(), QString("yellow"));
        for (const QJsonValue& p : h["parts"].toArray()) QVERIFY(p.toObject()["state"].toString() != "Unknown");
        for (const char* id : {"source", "laser", "ready"}) QCOMPARE(partOf(h, id)["level"].toString(), QString("yellow"));
        // the whole of a first try over the network, with the bench's own pages: connect, background, the check
        auto bench = std::make_shared<HarrySimulator>(M::Alfie);
        bench->setTimeScale(0.02);
        HttpEmulator emu(bench);
        emu.setPagesDir(dir);
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir data;
        Session s(data.path());
        s.setPollInterval(0);
        job(s, {{"cmd", "connect"}, {"host", alfie::kKey + "@127.0.0.1:" + QString::number(emu.port())}});
        QCOMPARE(s.state()["health"].toObject()["level"].toString(), QString("yellow"));
        job(s, {{"cmd", "background"}});
        job(s, {{"cmd", "film_check"}});
        QCOMPARE(s.state()["film_check"].toObject()["level"].toString(), QString("green"));
    }
};

QTEST_MAIN(TestAlfie)
#include "test_alfie.moc"
