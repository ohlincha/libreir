// LibreIRCLI: everything LibreIR does, as JSON on stdout, for people and AI agents.
//   LibreIRCLI help
//   LibreIRCLI <command> [--key value ...]            in this process (--host 10.10.0.1|sim connects first)
//   LibreIRCLI --remote <command> [--key value ...]   the running program's session (GUI or serve)
//   LibreIRCLI serve [--name N]                        a headless session for agents
#include "core/api.h"
#include "core/emulator.h"
#include "core/session.h"
#include "core/selenetest.h"
#include "core/spectrum.h"
#include "core/alfie.h"

#include <QDir>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <cstdio>

using namespace ir;

static void print(const QJsonObject& o) {
    const QByteArray b = QJsonDocument(o).toJson(QJsonDocument::Compact);
    fwrite(b.constData(), 1, b.size(), stdout);
    fputc('\n', stdout);
    fflush(stdout);
}
static int fail(const QString& m, int code = 1) {
    print({{"ok", false}, {"error", m}});
    return code;
}

static const char* kUsage = "LibreIRCLI " LIBREIR_VERSION " - FTIR spectrometers. C. André Ohlin, Umeå University\n"
R"(Output: one JSON object per line.

  help                          this text and the session commands
  open FILE [--csv] [--points]  a spectrometer file (.0, .1, ...), JCAMP-DX or CSV file as a spectrum. A CSV with several
                                data columns: each its own spectrum ("spectra"), in the first one's quantity (%T and A
                                converted); SD/error columns left out, other quantities "listed"; "notes" say so
  convert IN OUT                spectrometer/JCAMP-DX/CSV -> .csv or .jdx
  selene-test [--host 10.10.0.1|selene-sim] [--stage PORT|none] [--moves] [--step-um 1000] [--cooled] [--out DIR]
                                the Selene test (no camera here; the program's Help menu has it with the camera)
  serve [--name N] [--data-root DIR]
                                a headless session on a local socket (as the GUI has)
  emulate --http PORT [--bench harry|selene|alfie] [--bind ADDR] [--pages DIR] [--log FILE] [--time-scale S]
                                the simulated bench as a real HTTP server (for the vendor software or LibreIR on another
                                computer); every exchange printed as JSON. --pages: serve static pages
                                (cfg.htm, ...) from files. The film is in for runs with DDM=1 (the vendor software's samples),
                                or as set from this computer: GET /_emulator/sample=1 (or =0)
Session commands (state, connect, set, background, measure, stop, abort, check_signal, vacuum, spectrum, ...):
  in this process:  LibreIRCLI measure --host sim --name film --out film.csv
                    (--host connects first, sim = the simulator; jobs are waited for; --out saves the spectrum)
  in the program:   LibreIRCLI --remote measure --name film
  its window:       LibreIRCLI --remote commands [TEXT]    every control and menu entry, with its values and choices
                    LibreIRCLI --remote panel.scans 32     (a control's name: its value; with a value: sets it)
                    LibreIRCLI --remote window | page NAME | answer CHOICE | picture FILE.png | simulator on|off | quit
                    exit code: 0 done, 1 refused or a question is open, 2 wrong call or no program answers
  stopped early:    a background stopped before its last scan is saved but not used. background --use-stopped uses it;
                    afterwards: LibreIRCLI --remote stopped-background --use
  administrator:    venting or evacuating the bench and saving lab methods need the administrator's password:
                    LibreIRCLI vacuum --host sim --part bench --action vent --admin-password ...
                    (in the program: LibreIRCLI --remote admin --password ...)
)";

static QJsonValue parseValue(const QString& s) {
    if (s == "true") return true;
    if (s == "false") return false;
    bool okNum = false;
    const double d = s.toDouble(&okNum);
    return okNum ? QJsonValue(d) : QJsonValue(s);
}

static QJsonObject parseArgs(const QStringList& a, int from) {
    QJsonObject o;
    for (int i = from; i < a.size(); ++i) {
        if (!a[i].startsWith("--")) continue;
        QString key = a[i].mid(2);
        key.replace('-', '_');
        if (i + 1 < a.size() && !a[i + 1].startsWith("--")) o[key] = parseValue(a[++i]);
        else o[key] = true;
    }
    return o;
}

static const QSet<QString> kJobs = {"connect", "background", "measure", "vacuum", "check_signal"};

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("LibreIR");
    QStringList a = app.arguments();
    a.removeFirst();
    bool remote = false;
    QString server = defaultServerName();
    for (int i = 0; i < a.size();) {
        if (a[i] == "--remote") { remote = true; a.removeAt(i); }
        else if (a[i] == "--server" && i + 1 < a.size()) { server = a[i + 1]; remote = true; a.remove(i, 2); }
        else ++i;
    }
    if (a.isEmpty() || a[0] == "--help" || a[0] == "-h") {
        fputs(kUsage, stdout);
        return a.isEmpty() ? 2 : 0;
    }
    const QString cmd = QString(a[0]).replace("stopped-background", "stopped_background");
    const QJsonObject args = parseArgs(a, 1);
    QStringList pos;
    for (int i = 1; i < a.size(); ++i) {
        if (a[i].startsWith("--")) { if (i + 1 < a.size() && !a[i + 1].startsWith("--")) ++i; continue; }
        pos << a[i];
    }
    if (cmd == "version" || cmd == "--version") {
        print({{"ok", true}, {"version", LIBREIR_VERSION}, {"author", "C. André Ohlin, Umeå University"}});
        return 0;
    }
    if (cmd == "help") {
        fputs(kUsage, stdout);
        print({{"ok", true}, {"commands", Session::commandHelp()}});
        return 0;
    }
    if (cmd == "open" && !remote) {
        if (pos.isEmpty()) return fail("open FILE", 2);
        OpenedSpectra opened;   // the same reading, message and notes as the window's File > Open
        QString e;
        if (!openSpectra(pos[0], &opened, &e)) return fail(e);
        const Spectrum& s = opened.shown.first();
        if (args["csv"].toBool()) {
            const QByteArray b = toCsv(s);
            fwrite(b.constData(), 1, b.size(), stdout);
            return 0;
        }
        const bool points = args["points"].toBool(false);
        QJsonObject o{{"ok", true}, {"spectrum", s.toJson(points)}};
        if (opened.shown.size() > 1 || !opened.listed.isEmpty()) {
            QJsonArray all;
            for (const Spectrum& x : opened.shown) all.append(x.toJson(points));
            o["spectra"] = all;
            o["listed"] = QJsonArray::fromStringList(opened.listed);
        }
        if (!opened.notes.isEmpty()) o["notes"] = QJsonArray::fromStringList(opened.notes);
        if (!opened.message.isEmpty()) o["message"] = opened.message;
        QString text = opened.text();
        const QString on = s.meta["measured_on"].toString();
        if (on.startsWith("the simulator")) {
            o["note"] = "This spectrum was measured on " + on + ".";
            text = (text.isEmpty() ? QString() : text + " ") + o["note"].toString();
        }
        if (!text.isEmpty()) o["text"] = text;
        print(o);
        return 0;
    }
    if (cmd == "convert") {
        if (pos.size() < 2) return fail("convert IN OUT", 2);
        Spectrum s;
        QString e;
        if (!readSpectrumFile(pos[0], &s, &e) || !saveSpectrumFile(s, pos[1], &e)) return fail(e);
        print({{"ok", true}, {"path", pos[1]}, {"points", s.size()}});
        return 0;
    }
    if (cmd == "serve") {
        Session s(args["data_root"].toString());
        ApiServer api(&s);
        QString e;
        const QString name = args["name"].toString(defaultServerName());
        if (!api.listen(name, &e)) return fail(e);
        print({{"ok", true}, {"serving", name}, {"note", "drive it with LibreIRCLI --server " + name + " <command>"}});
        return app.exec();
    }
    if (cmd == "selene-test") {
        SeleneTestOptions o;
        o.host = args["host"].toString(o.host);
        o.stagePort = args["stage"].toString();
        o.stageMoves = args["moves"].toBool();
        o.stepUm = args["step_um"].toDouble(o.stepUm);
        o.cooled = args["cooled"].toBool();
        o.outDir = args["out"].toString(QDir::currentPath());
        SeleneTest t(o);
        QObject::connect(&t, &SeleneTest::line, [](const QString& l) { fprintf(stderr, "%s\n", qPrintable(l)); });
        t.run();
        print({{"ok", true}, {"report", t.reportPath()}});
        return 0;
    }
    if (cmd == "emulate") {
        const QString bench = args["bench"].toString("harry");
        if (!QStringList{"harry", "selene", alfie::kKey}.contains(bench)) return fail("--bench: harry, selene or " + alfie::kKey);
        const BenchModel model = bench == alfie::kKey ? BenchModel::Alfie : bench == "selene" ? BenchModel::Selene : BenchModel::Harry;
        auto sim = std::make_shared<HarrySimulator>(model);
        sim->setSampleFollowsDdm(model != BenchModel::Alfie);   // (that one is never asked for progress files)
        if (args.contains("time_scale")) sim->setTimeScale(args["time_scale"].toDouble(1));
        HttpEmulator emu(sim);
        emu.setPagesDir(args["pages"].toString());
        auto* log = new QFile(&emu);
        if (args.contains("log")) {
            log->setFileName(args["log"].toString());
            if (!log->open(QIODevice::Append)) return fail("cannot write " + log->fileName());
        }
        emu.onExchange = [log](const QJsonObject& o) {
            print(o);
            if (log->isOpen()) {
                log->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + "\n");
                log->flush();
            }
        };
        const QHostAddress addr(args["bind"].toString("127.0.0.1"));
        const int port = args["http"].toInt(8080);
        QString e;
        if (!emu.listen(addr, quint16(port), &e)) return fail(QStringLiteral("listen on %1:%2: %3").arg(addr.toString()).arg(port).arg(e));
        print({{"ok", true}, {"emulating", bench == "harry" ? QString("Harry (simulated)") : bench + " (simulated)"}, {"listen", addr.toString() + ":" + QString::number(emu.port())}});
        return app.exec();
    }
    QJsonObject req = args;
    req["cmd"] = cmd;
    if (remote) {
        static const QStringList window{"commands", "window", "page", "answer", "picture", "simulator", "quit"};
        const QString name = a[0].toLower();
        if (window.contains(name) || name.contains('.')) {   // the window's own commands: the words as they are
            req = {{"cmd", name}, {"args", QJsonArray::fromStringList(a.mid(1))}, {"cwd", QDir::currentPath()}, {"wait", true}};
        }
        ApiClient c(server);
        QJsonObject resp;
        QString e;
        if (!req.contains("wait")) req["wait"] = true;   // the server waits only for what starts a job
        if (!c.request(req, &resp, &e, 600000)) return fail(e + " (is LibreIR running? or: LibreIRCLI serve)", 2);
        print(resp);
        return resp["ok"].toBool() ? 0 : 1;
    }
    // in this process: connect first if asked, run, wait for the job, optionally save
    Session s(args["data_root"].toString());
    s.setPollInterval(0);
    if (args.contains("time_scale")) s.setSimTimeScale(args["time_scale"].toDouble(1));
    if (args.contains("host") && cmd != "connect") {
        QJsonObject c{{"cmd", "connect"}, {"host", args["host"].toString()}};
        if (args.contains("files")) c["files"] = args["files"];   // Sally's set-up folder
        QJsonObject r = s.handle(c);
        if (!r["ok"].toBool()) return fail(r["error"].toString());
        s.waitIdle(60000);
        if (!s.isConnected()) return fail("connect: " + s.state()["last_error"].toString());
        if (args.contains("sample_in")) s.handle({{"cmd", "sim"}, {"sample", args["sample_in"].toBool()}});
    }
    if (args.contains("admin_password")) {   // the bench vacuum and lab methods need the administrator
        const QJsonObject a = s.handle({{"cmd", "admin"}, {"password", args["admin_password"].toString()}});
        if (!a["ok"].toBool()) return fail("admin: " + a["error"].toString());
        req.remove("admin_password");
    }
    if (cmd == "measure" && args.contains("host") && !args["no_background"].toBool()) {   // one-shot: background first
        s.handle({{"cmd", "sim"}, {"sample", false}});
        s.handle({{"cmd", "background"}, {"use_stopped", args["use_stopped"].toBool()}});
        s.waitIdle(600000);
        if (!s.state()["last_ok"].toBool()) return fail("background: " + s.state()["last_error"].toString());
        const QJsonObject early = s.state()["last_stopped"].toObject();
        if (!early.isEmpty() && !early["in_use"].toBool()) return fail("background: " + early["text"].toString() + " Not used (--use-stopped uses it).");
        s.handle({{"cmd", "sim"}, {"sample", true}});
    }
    if (cmd == "check_signal" && !req.contains("count")) req["count"] = 3;   // in this process: not endless
    QJsonObject r = s.handle(req);
    if (r["ok"].toBool() && (kJobs.contains(cmd) || r["started"].toBool())) {   // any job (health check, sim fault ...)
        s.waitIdle(600000);
        const QJsonObject st = s.state();
        r = {{"ok", st["last_ok"].toBool()}, {"job", cmd}, {"state", st}};
        if (const QJsonObject early = st["last_stopped"].toObject(); !early.isEmpty()) {
            r["stopped"] = early["text"];
            r["in_use"] = early["in_use"];
        }
        if (!st["last_ok"].toBool()) r["error"] = st["last_error"];
    }
    if (r["ok"].toBool() && args.contains("out")) {
        QString e;
        if (!saveSpectrumFile(s.shown(), args["out"].toString(), &e)) return fail(e);
        r["out"] = args["out"].toString();
    }
    print(r);
    return r["ok"].toBool() ? 0 : 1;
}
