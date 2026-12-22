// The teaching bench: its measure request against its own lists, its pages (both ways a page can be written), the
// warnings in plain words, a session on the simulated bench, the check with the built-in polystyrene.
// LIBREIR_TEACHING_PAGES=<folder with the bench's saved pages>: also those (they name the instrument: never in the repo).
#include "core/bench.h"
#include "core/emulator.h"
#include "core/filmcheck.h"
#include "core/harry.h"
#include "core/health.h"
#include "core/session.h"
#include "core/teaching.h"

#include <QDirIterator>
#include <QJsonArray>
#include <QTemporaryDir>
#include <QtTest>
#include <random>

using namespace ir;
using M = BenchModel;

static QJsonObject partOf(const QJsonObject& health, const QString& id) {
    for (const QJsonValue& p : health["parts"].toArray())
        if (p.toObject()["id"].toString() == id) return p.toObject();
    return {};
}

// a transport over the simulator that records, and can change the answers
class Wire : public SimHttpTransport {
public:
    using SimHttpTransport::SimHttpTransport;
    bool get(const QString& pq, QByteArray* body, QString* type, int timeoutMs, QString* error) override {
        sent << pq;
        const bool ok = SimHttpTransport::get(pq, body, type, timeoutMs, error);
        if (change) change(pq, body);
        return ok;
    }
    QStringList sent;
    std::function<void(const QString&, QByteArray*)> change;
};

class TestTeaching : public QObject {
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
        job(s, {{"cmd", "connect"}, {"host", teaching::kKey + "-sim"}});
    }

private slots:
    void request() {
        const ScanSettings s = harry::defaults(M::Teaching);
        QString why;
        QVERIFY2(harry::validate(s, &why, M::Teaching), qPrintable(why));
        const QString q = harry::measureRequest(s, false, 1, -1, M::Teaching);
        QCOMPARE(q, QString("/cmd.htm?WRK=1&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=4.000000&SRC=101&HPF=1&BMS=1"
                            "&DTC=0xFE60&VEL=7.5&AQM=DD&HFW=8000.000000&LFW=0.000000&SON=0&PGN=1&OPF=0&CMA=44&COR=1&CHN=1&SOT=0"
                            "&NSS=16&RDX=0&FSS=0&TSR=256&REP=1"));
        QVERIFY(harry::checkRequest(q, &why, false, M::Teaching));
        QVERIFY(teaching::notListed(q.section('?', 1)).isEmpty());
        // a sample is the same request; only the film's filter differs in the check
        QCOMPARE(harry::measureRequest(s, true, 1, -1, M::Teaching), q);
        // Harry's request has parameters this bench does not list, and the other way round it is refused on Harry
        const QString harrys = harry::measureRequest(ScanSettings());
        QCOMPARE(teaching::notListed(harrys.section('?', 1)),
                 (QStringList{"AMD", "LPF", "APT", "PHR", "LCL", "LCH", "GNS", "DDM", "DLR"}));
        QVERIFY(!harry::checkRequest(harrys, &why, false, M::Teaching));
        QVERIFY(!harry::checkRequest(q, &why, false, M::Harry));
        QVERIFY(!harry::checkRequest(q, &why, false, M::Selene));
        // every setting it may take goes out and is let through
        for (const QString& res : harry::resolutions(M::Teaching)) {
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
            const QString w = harry::measureRequest(t, true, 2, 40, M::Teaching);
            QVERIFY2(harry::checkRequest(w, &why, false, M::Teaching), qPrintable(w + ": " + why));
            QVERIFY(w.contains("&DEL=40&") && w.contains("&SOT=1&MIN=2.000000&") && w.endsWith("&REP=2"));
        }
    }

    void allowlist() {
        QString why;
        for (const char* bad : {"/cmd.htm?WRK=8&UNI=VAC%3d4", "/cmd.htm?WRK=8&UNI=ITC%3d1", "/cmd.htm?WRK=8&ABP=-1", "/cmd.htm?WRK=8&BRK=1",
                                "/cmd.htm?WRK=8&UNI=MOT56%3d1", "/upload.htm", "/cfg.htm?UTC=1796112536&TIZ=3600&DAL=0&IAM=DCG9YQ4J",
                                "/../w1.0", "/w1.0?x=1", "/cmd.htm?WRK=1&UWN=1"})
            QVERIFY2(!harry::checkRequest(bad, &why, false, M::Teaching), bad);
        for (const char* good : {"/opuslinks.htm", "/cfg.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm", "/stat.htm", "/datafile.htm",
                                 "/cmd.htm?WRK=8&BRK=2", "/w123.0"})
            QVERIFY2(harry::checkRequest(good, &why, false, M::Teaching), good);
        QVERIFY(harry::checkRequest("/cmd.htm?WRK=8&BRK=1", &why, true, M::Teaching));
        QVERIFY(harry::checkRequest(teaching::registerRequest(1796112536, -3600), &why, false, M::Teaching));
        QVERIFY(!harry::checkRequest("/cfg.htm", &why, false, M::Harry));   // Harry: as before
        QVERIFY(!harry::checkRequest("/datafile.htm", &why, false, M::Harry));
        ScanSettings s = harry::defaults(M::Teaching);
        s.source = 103;
        QVERIFY(!harry::validate(s, &why, M::Teaching));
        s = harry::defaults(M::Teaching);
        s.apertureUm = 4000;
        QVERIFY(!harry::validate(s, &why, M::Teaching));
        s = harry::defaults(M::Teaching);
        s.resolution = 1;
        QVERIFY(!harry::validate(s, &why, M::Teaching));
        QVERIFY(!harry::validate(ScanSettings(), &why, M::Teaching));
        QVERIFY(!harry::validate(harry::defaults(M::Teaching), &why, M::Harry));
    }

    // a page as a browser saves it (lower case, quotes, broken lines) and as Harry's server writes it
    void pagesBothWays() {
        const QByteArray saved = teaching::simStaticPage("/cfg.htm", "none", {});
        QByteArray raw = saved;
        raw.replace("<td id=\"", "<TD ID=").replace("\">", ">").replace("</td>", "</TD>");
        for (const QByteArray& p : {saved, raw}) {
            QString why;
            QVERIFY2(teaching::knownBench(p, &why), qPrintable(why));
            const Choices c = harry::choicesFrom(teaching::values(p));
            QCOMPARE(c["DTC"].size(), 1);
            QCOMPARE(c["DTC"][0].code, QString("65120"));
            QCOMPARE(c["OPF"].size(), 3);
            QCOMPARE(c["BRK"][2].name, QString("Skip current \"Waiting for Delay\""));
            QCOMPARE(teaching::values(p)["KLWN"], QString("11600.000000"));
        }
        QString why, a, b;
        QByteArray other = saved;
        other.replace("*!65120=", "*!16416=");
        QVERIFY(!teaching::knownBench(other, &why) && why.contains("DTC"));
        other = saved;
        other.replace("\"HFW\"", "\"XXX\"");
        QVERIFY(!teaching::knownBench(other, &why) && why.contains("HFW"));
        const QByteArray st = "<tr><td>IStatus</td>\n<td id=\"MSTCO\">IDL</td></tr><tr><td>x</td><td id=\"NERR\">18</td></tr>";
        QCOMPARE(harry::parseStatus(st, true)["MSTCO"], QString("IDL"));
        QCOMPARE(harry::parseStatus(st, true)["NERR"], QString("18"));
        QVERIFY(harry::parseStatus(st).isEmpty());   // Harry's driver does not take it for Harry's
        QVERIFY(teaching::identity(teaching::simStaticPage("/opuslinks.htm", "none", {}), &a, &b));
        QCOMPARE(b, QString("SIM"));
        // the other benches at the same address are recognised as not this one
        QString type;
        int status = 0;
        for (M m : {M::Harry, M::Selene})
            QVERIFY(!teaching::identity(HarrySimulator(m).handle("/opuslinks.htm", &type, &status), &a, &b));
        QVERIFY(harry::instrumentName(teaching::simStaticPage("/opuslinks.htm", "none", {})).isEmpty());
    }

    void connectingOnlyReads() {
        auto sim = std::make_shared<HarrySimulator>(M::Teaching);
        sim->setTimeScale(0.01);
        Wire io(sim);
        HarryDriver d(&io, M::Teaching);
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
        const ScanSettings s = harry::defaults(M::Teaching);
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QVERIFY2(d.measure(s, run, nullptr, stop, &file, &sc, &e), qPrintable(e));
        QCOMPARE(io.sent.filter("/cfg.htm?UTC=").size(), 1);
        QVERIFY(io.sent.indexOf(QRegularExpression("^/cfg\\.htm\\?UTC=.*")) < io.sent.indexOf(QRegularExpression("^/cmd\\.htm.*")));
        QCOMPARE(io.sent.filter("WRK=1&").size(), 2);
        QVERIFY(io.sent.filter("WRK=8").isEmpty());
        // the wavenumbers come from the file's own laser, never Harry's
        QCOMPARE(sc.meta["laser_wavenumber"].toDouble(), teaching::kSimLaser);
        QVERIFY(std::abs((sc.x[0] - sc.x[1]) - 2 * teaching::kSimLaser / 16384) < 1e-9);
        QVERIFY(!sc.meta.contains("aperture_mm"));
    }

    void whenSomethingDiffers() {
        struct Case { const char* what; const char* expect; std::function<void(const QString&, QByteArray*)> change; };
        const QList<Case> cases{
            {"no result file listed", "names no result file",
             [](const QString& pq, QByteArray* b) { if (pq == "/stat.htm") b->replace("DAFI", "OTHER"); }},
            {"no laser wavenumber", "laser wavenumber",
             [](const QString& pq, QByteArray* b) {
                 if (!pq.startsWith("/w")) return;
                 for (qsizetype i; (i = b->indexOf(QByteArray("LWN\0", 4))) >= 0;) b->replace(i, 3, "LWX");
             }},
            {"another bench on the cable", "not the spectrometer that was connected",
             [](const QString& pq, QByteArray* b) { if (pq == "/opuslinks.htm") b->replace("SIMULATED SIM", "VERTEX 80V SN_SIM"); }},
            {"another resolution in the file", "not from this measurement",
             [](const QString& pq, QByteArray* b) {
                 if (!pq.startsWith("/w")) return;
                 SpecFile f;
                 parseSpecFile(*b, &f, nullptr);
                 for (SpecBlock& x : f.blocks)
                     if (x.params.contains("RES")) x.params["RES"] = 8.0;
                 *b = writeSpecFile(f);
             }},
            {"another point spacing", "another point spacing",
             [](const QString& pq, QByteArray* b) {
                 if (!pq.startsWith("/w")) return;
                 SpecFile f;
                 parseSpecFile(*b, &f, nullptr);
                 for (SpecBlock& x : f.blocks)
                     if (x.params.contains("HFL")) x.params["HFL"] = teaching::kSimLaser / 2;
                 *b = writeSpecFile(f);
             }},
            {"held by another computer", "another computer",
             [](const QString& pq, QByteArray* b) { if (pq.startsWith("/cfg.htm?")) b->replace("<td id=\"MSTR\">Yes", "<td id=\"MSTR\">No"); }}};
        for (const Case& c : cases) {
            auto sim = std::make_shared<HarrySimulator>(M::Teaching);
            sim->setTimeScale(0.1);   // long enough to be seen running on a slow computer
            Wire io(sim);
            HarryDriver d(&io, M::Teaching);
            QJsonObject id;
            QString e;
            QVERIFY2(d.connectBench(&id, &e), qPrintable(e));
            io.change = c.change;
            std::atomic_bool stop{false};
            QByteArray file;
            Spectrum sc;
            QVERIFY(!d.measure(harry::defaults(M::Teaching), HarryDriver::Run(), nullptr, stop, &file, &sc, &e));
            QVERIFY2(e.contains(c.expect), qPrintable(e));
            bool kept = false;   // a result that cannot be read is kept
            for (const QString& k : d.pages().keys()) kept = kept || k.startsWith('w');
            QCOMPARE(kept, QString(c.what) == "no laser wavenumber" || QString(c.what).startsWith("another resolution") ||
                               QString(c.what).startsWith("another point"));
            if (QString(c.expect).contains("computer") || QString(c.expect).contains("connected"))
                QVERIFY(io.sent.filter("WRK=").isEmpty());   // nothing was started
        }
        // the operator's Stop or Abort before anything was sent: nothing is
        for (bool abort : {false, true}) {
            Wire io(std::make_shared<HarrySimulator>(M::Teaching));
            HarryDriver d(&io, M::Teaching);
            QJsonObject id;
            QString e;
            QVERIFY(d.connectBench(&id, &e));
            std::atomic_bool stop{!abort}, ab{abort};
            HarryDriver::Run run;
            run.abort = &ab;
            QByteArray file;
            Spectrum sc;
            QVERIFY(!d.measure(harry::defaults(M::Teaching), run, nullptr, stop, &file, &sc, &e));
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

    void failedRunKeepsThePages() {
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        // the operator's Abort is not a failure to report
        s.setSimTimeScale(0.5);   // long enough to be caught running
        job(s, {{"cmd", "connect"}, {"host", teaching::kKey + "-sim"}});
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
        QVERIFY(n.handle({{"cmd", "connect"}, {"host", teaching::kKey + "@127.0.0.1:" + QString::number(harry.port())}})["ok"].toBool());
        QVERIFY(n.waitIdle(30000));
        QVERIFY(!n.isConnected());
        QVERIFY2(n.state()["last_error"].toString().contains("bench-pages-"), qPrintable(n.state()["last_error"].toString()));
        QCOMPARE(asked, QStringList{"GET /opuslinks.htm HTTP/1.1"});
        QDirIterator kept(dir.path(), {"opuslinks.htm"}, QDir::Files, QDirIterator::Subdirectories);
        QVERIFY(kept.hasNext());
        QString e;
        Wire io(std::make_shared<HarrySimulator>(M::Harry));
        HarryDriver d(&io, M::Teaching);
        QJsonObject id;
        QVERIFY(!d.connectBench(&id, &e));
        QVERIFY(e.contains("expected spectrometer"));
        QCOMPARE(io.sent, QStringList{"/opuslinks.htm"});
        QVERIFY(!d.pages().value("opuslinks.htm").isEmpty());
    }

    // what is sent is held against the connected bench's own list, not only LibreIR's
    void againstItsOwnList() {
        auto listed = teaching::values(teaching::simStaticPage("/cfg.htm", "none", {}));
        ScanSettings s = harry::defaults(M::Teaching);
        s.filter = 1;
        s.waitReady = 34;
        QString why;
        QVERIFY2(teaching::fitsLists(harry::measureRequest(s, false, 1, -1, M::Teaching), listed, &why), qPrintable(why));
        listed["OPF"] = "*!0=Open@";
        QVERIFY(!teaching::fitsLists(harry::measureRequest(s, false, 1, -1, M::Teaching), listed, &why) && why.contains("OPF=1"));
        s.filter = 0;
        s.minutes = 1;
        listed.remove("MIN");
        QVERIFY(!teaching::fitsLists(harry::measureRequest(s, false, 1, -1, M::Teaching), listed, &why) && why.contains("MIN"));
    }

    void backgroundStaysWithItsBench() {
        HttpEmulator emu([] { auto s = std::make_shared<HarrySimulator>(M::Teaching); s->setTimeScale(0.01); return s; }());
        QString why;
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir dir;
        Session s(dir.path());
        connectSim(s);
        job(s, {{"cmd", "background"}});
        connectSim(s);
        QVERIFY(s.state()["background"].toObject()["valid"].toBool());   // the same simulator again
        job(s, {{"cmd", "connect"}, {"host", teaching::kKey + "@127.0.0.1:" + QString::number(emu.port())}});
        QVERIFY(!s.state()["background"].toObject()["valid"].toBool());
        QVERIFY(!s.state()["capabilities"].toObject()["direct_command"].toBool());
    }

    void strictSimulator() {
        HarrySimulator sim(M::Teaching);
        QString type;
        int status = 0;
        QVERIFY(!sim.handle(harry::measureRequest(ScanSettings()), &type, &status).contains("Call stat.htm"));
        QCOMPARE(harry::parseStatus(sim.handle("/stat.htm", &type, &status), true)["MSTCO"], QString("IDL"));
        QVERIFY(sim.handle("/msg.htm", &type, &status).contains("AMD"));
        QVERIFY(sim.handle(harry::measureRequest(harry::defaults(M::Teaching), false, 1, -1, M::Teaching), &type, &status).contains("Call stat.htm"));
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
        QCOMPARE(st["instrument"].toString(), teaching::kKey);
        QVERIFY(!cap["vacuum"].toBool() && !cap["check_signal"].toBool() && !cap["microscope"].toBool());
        QVERIFY(cap["film_check"].toBool());
        QCOMPARE(cap["resolutions"].toArray().size(), harry::resolutions(M::Teaching).size());
        QVERIFY(!cap["choices"].toObject().contains("APT") && !cap["choices"].toObject().contains("GNS"));
        // the window sends every field it has: what the bench does not have is left out, not refused
        const QJsonObject r = s.handle({{"cmd", "set"}, {"resolution", 2}, {"scans", 4}, {"aperture_um", 4000}, {"velocity", 7.5},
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
        QCOMPARE(again.meta["laser_wavenumber"].toDouble(), teaching::kSimLaser);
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
        const QJsonObject ready = partOf(health::evaluate(teaching::kKey, true, fault, BenchStatus()), "ready");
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
        auto make = [](double step, double width, double scale, double offset, double noise, bool film) {
            Spectrum s;
            s.ordinate = kAbs;
            std::mt19937 rng(7);
            std::normal_distribution<double> n(0, 1);
            for (double x = 4000; x >= 400; x -= step) {
                const double w = (x - offset) / (1 + scale);
                double a = 0, sum = 0;   // seen through a Gaussian of this width
                for (double d = -2 * width; d <= 2 * width + 1e-9; d += width / 4) {
                    const double g = std::exp(-d * d / (width * width) * 2.77);
                    a += g * (film ? teaching::builtInFilm(w + d, 1) : 0);
                    sum += g;
                }
                const double t = std::pow(10.0, -a / sum) + noise / 100 * n(rng);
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
        const QByteArray csv = film::toCsv(run(2, 0, 0, 0.01).toJson());
        QVERIFY(csv.contains("reference_cm-1,"));
        QVERIFY(!csv.contains("nan"));
    }

    void savedPages() {   // the real bench's pages, when they are on this computer
        const QString dir = qEnvironmentVariable("LIBREIR_TEACHING_PAGES");
        if (dir.isEmpty()) QSKIP("LIBREIR_TEACHING_PAGES not set");
        auto read = [&](const char* n) {
            QFile f(dir + "/" + n);
            return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
        };
        QString a, b, why;
        QVERIFY(teaching::identity(read("opuslinks.htm"), &a, &b));
        QVERIFY2(teaching::knownBench(read("cfg.htm"), &why), qPrintable(why));
        // the simulator lists exactly what the bench lists, for every parameter LibreIR sends or offers
        const auto real = teaching::values(read("cfg.htm")), sim = teaching::values(teaching::simStaticPage("/cfg.htm", "none", {}));
        for (auto it = sim.begin(); it != sim.end(); ++it) {
            if (it.key() == "BRK" || it.key() == "+_ITC") continue;
            QCOMPARE(it.value(), real.value(it.key()));
        }
        for (const char* k : {"AMD", "LPF", "APT", "PHR", "LCL", "LCH", "GNS", "DDM", "DLR"}) QVERIFY2(!real.contains(k), k);
        QCOMPARE(harry::parseStatus(read("stat.htm"), true)["MSTCO"], QString("IDL"));
        QVERIFY(!harry::parseStatus(read("stat.htm"), true).contains("DAFI"));
        const QJsonObject report{{"diag", harry::parseDiagnosticRows(read("diag.htm"))}, {"messages", harry::parseMessages(read("msg.htm"))}};
        QCOMPARE(report["messages"].toArray().size(), 3);
        const QJsonObject h = health::evaluate(teaching::kKey, true, report, BenchStatus());
        QCOMPARE(h["level"].toString(), QString("yellow"));
        for (const QJsonValue& p : h["parts"].toArray()) QVERIFY(p.toObject()["state"].toString() != "Unknown");
        for (const char* id : {"source", "laser", "ready"}) QCOMPARE(partOf(h, id)["level"].toString(), QString("yellow"));
        // the whole of a first try over the network, with the bench's own pages: connect, background, the check
        auto bench = std::make_shared<HarrySimulator>(M::Teaching);
        bench->setTimeScale(0.02);
        HttpEmulator emu(bench);
        emu.setPagesDir(dir);
        QVERIFY2(emu.listen(QHostAddress::LocalHost, 0, &why), qPrintable(why));
        QTemporaryDir data;
        Session s(data.path());
        s.setPollInterval(0);
        job(s, {{"cmd", "connect"}, {"host", teaching::kKey + "@127.0.0.1:" + QString::number(emu.port())}});
        QCOMPARE(s.state()["health"].toObject()["level"].toString(), QString("yellow"));
        job(s, {{"cmd", "background"}});
        job(s, {{"cmd", "film_check"}});
        QCOMPARE(s.state()["film_check"].toObject()["level"].toString(), QString("green"));
    }
};

QTEST_MAIN(TestTeaching)
#include "test_teaching.moc"
