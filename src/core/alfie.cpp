#include "core/alfie.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace ir::alfie {

static bool no(QString* why, const QString& m) {
    if (why) *why = m;
    return false;
}

Choices choices() {
    static const Choices c = [] {
        Choices m;
        auto add = [&](const char* key, std::initializer_list<std::pair<const char*, const char*>> items) {
            for (const auto& [code, name] : items) m[key].append({QString::fromUtf8(code), QString::fromUtf8(name)});
        };
        add("OPF", {{"0", "Open"}, {"1", "Filter Polystyrene"}, {"2", "Poly50"}});
        add("SRC", {{"0", "Off"}, {"101", "MIR"}});
        add("DTC", {{"65120", "RT-DLaTGS [Internal Pos.1]"}});
        add("PGN", {{"1", "Standard"}});
        add("RDX", {{"0", "Off"}, {"2", "Detector"}, {"8", "Sample temperature"}, {"32", "Source"}, {"34", "Source and detector"},
                    {"42", "Source, detector, sample temperature"}});
        add("VEL", {{"7.5", "7.5 kHz"}});
        add("AQM", {{"DD", "Double Sided,Forward-Backward"}});
        add("BMS", {{"1", "KBr"}});
        add("CMA", {{"44", "On"}, {"0", "Off"}, {"8", "Vel"}});
        add("HPF", {{"0", "Off"}, {"1", "On"}});
        add("SON", {{"0", "Off"}, {"1", "Internal trigger"}, {"2", "External trigger"}, {"3", "Both triggers"}});
        add("CHN", {{"1", "Sample Compartment"}});
        return m;
    }();
    return c;
}

QStringList resolutions() { return {"4", "2", "8", "16", "32"}; }

ScanSettings defaults() {
    ScanSettings s;
    s.scans = 16;
    s.low = 700;          // its transmission method: 4000 to 700 cm-1
    s.source = 101;
    s.detector = 0xFE60;
    s.velocity = "7.5";
    s.filter = 0;
    s.preampSample = s.preampBackground = 1;
    s.highPass = 1;
    s.correlation = 44;   // files saved from this bench: the scan checks on
    s.waitReady = 42;     // source, detector and sample temperature, as the original software
    s.apertureUm = 0;     // none
    s.liveView = false;   // no progress files (DDM is not listed)
    return s;
}

QStringList unusedSettings() {
    return {"aperture_um", "low_pass", "gain_sample", "gain_background", "phase_resolution", "live_view", "channel",
            "sample_position", "background_position", "gain_switch", "gain_switch_width", "phase_correction",
            // one possible value
            "beamsplitter", "detector", "velocity", "acquisition", "preamp_sample", "preamp_background"};
}

void fit(ScanSettings* s) {
    const ScanSettings d = defaults();
    s->apertureUm = d.apertureUm;
    s->lowPass = d.lowPass;
    s->gainSample = d.gainSample;
    s->gainBackground = d.gainBackground;
    s->phaseResolution = d.phaseResolution;
    s->liveView = false;
    s->channel = d.channel;
    s->samplePosition = s->backgroundPosition = 0;
    s->gainSwitch = d.gainSwitch;
    s->gainSwitchWidth = d.gainSwitchWidth;
    s->phaseCorrection = d.phaseCorrection;
    bool ok = false;
    if (std::abs(s->velocity.toDouble(&ok) - 7.5) < 1e-6 && ok) s->velocity = d.velocity;   // "7.50" on Harry
}

bool validate(const ScanSettings& s, QString* why) {
    auto in = [](const char* key, const QString& code) {
        for (const Choice& c : choices().value(key))
            if (c.code == code) return true;
        return false;
    };
    ScanSettings f = s;
    fit(&f);
    if (f.toJson() != s.toJson()) return no(why, "this bench has no aperture, low-pass, gain, phase resolution, live view or channel setting");
    if (!resolutions().contains(QString::number(s.resolution))) return no(why, "resolution: 2, 4, 8, 16 or 32 cm-1");
    if (s.minutes <= 0 && (s.scans < 1 || s.scans > 1000)) return no(why, "scans: 1 to 1000");
    if (s.minutes < 0 || s.minutes > 600 || (s.minutes > 0 && s.minutes < 0.1)) return no(why, "minutes: 0.1 to 600 (0: count scans)");
    if (s.low < 350 || s.high > 7900 || s.low >= s.high) return no(why, "range: within 350 to 7900 cm-1, low below high");
    if (s.high - s.low < 4 * s.resolution) return no(why, "range: at least 4 times the resolution wide");
    if (!in("SRC", QString::number(s.source))) return no(why, "source: 101 MIR or 0 off");
    if (!in("DTC", QString::number(s.detector))) return no(why, "detector: 0xFE60 RT-DLaTGS");
    if (!in("BMS", QString::number(s.beamsplitter))) return no(why, "beamsplitter: 1 (KBr)");
    if (!in("VEL", s.velocity)) return no(why, "velocity: 7.5 kHz");
    if (!in("AQM", s.acquisition)) return no(why, "acquisition: DD");
    if (!in("HPF", QString::number(s.highPass))) return no(why, "high-pass filter: 1 on or 0 off");
    if (!in("OPF", QString::number(s.filter))) return no(why, "optical filter: 0 open, 1 polystyrene, 2 polystyrene 50");
    if (!in("PGN", QString::number(s.preampSample)) || !in("PGN", QString::number(s.preampBackground))) return no(why, "preamp: 1 standard");
    if (!in("SON", QString::number(s.trigger))) return no(why, "trigger: 0 off, 1 internal, 2 external, 3 both");
    if (!in("CMA", QString::number(s.correlation))) return no(why, "correlation: 44 on, 0 off, 8 velocity");
    if (!in("RDX", QString::number(s.waitReady))) return no(why, "wait for: 0, 2 detector, 8 sample temperature, 32 source, or their sums 34 and 42");
    if (s.wantedLow < 0 || s.wantedHigh > 11000 || s.wantedLow >= s.wantedHigh) return no(why, "wanted range: 0 to 11000 cm-1, low below high");
    if (s.delayDevice < 0 || s.delayDevice > 3600 || s.delayMeasure < 0 || s.delayMeasure > 600) return no(why, "delays: 0 to 600 s");
    if (s.repeat < 1 || s.repeat > 100) return no(why, "repeat: 1 to 100");
    if (s.repeatDelay < 0 || s.repeatDelay > 3600) return no(why, "repeat delay: 0 to 3600 s");
    return true;
}

// ---- requests

static QString f6(double v) { return QString::number(v, 'f', 6); }

QString measureRequest(const ScanSettings& s, bool sample, int repLeft, int del) {
    // ITC picks one of the bench's two stored laser calibrations; 2 is the one its messages and its saved files name
    QString q = QStringLiteral("/cmd.htm?WRK=1&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=");
    q += QStringLiteral("&DLY=%1&DEL=%2&RES=%3&SRC=%4&HPF=%5&BMS=%6&DTC=0x%7")
             .arg(s.delayMeasure).arg(del >= 0 ? del : s.delayDevice).arg(f6(s.resolution)).arg(s.source).arg(s.highPass)
             .arg(s.beamsplitter).arg(QString::number(s.detector, 16).toUpper());
    q += QStringLiteral("&VEL=%1&AQM=%2&HFW=%3&LFW=%4&SON=%5&PGN=%6&OPF=%7&CMA=%8")
             .arg(s.velocity, s.acquisition, f6(s.wantedHigh), f6(s.wantedLow))
             .arg(s.trigger).arg(sample ? s.preampSample : s.preampBackground).arg(s.filter).arg(s.correlation);
    q += "&COR=0&CHN=" + QString::number(s.channel);
    q += s.minutes > 0 ? "&SOT=1&MIN=" + f6(s.minutes) : "&SOT=0&NSS=" + QString::number(2 * s.scans);   // twice the scans, then Stop: as the original software
    q += QStringLiteral("&RDX=%1&FSS=0&REP=%2").arg(s.waitReady).arg(repLeft);
    return q;
}

QString checkSignalRequest(const ScanSettings& s, double laser) {
    QString q = QStringLiteral("/cmd.htm?WRK=3&UWN=1&ITC=2&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0");
    q += QStringLiteral("&RES=%1&SRC=%2&HPF=%3&BMS=%4&DTC=0x%5").arg(f6(kCheckResolution)).arg(s.source).arg(s.highPass)
             .arg(s.beamsplitter).arg(QString::number(s.detector, 16).toUpper());
    q += QStringLiteral("&VEL=%1&AQM=%2&HFW=%3&LFW=10.000000&SON=0&PGN=%4&OPF=%5").arg(s.velocity, s.acquisition, f6(laser - 10))
             .arg(s.preampBackground).arg(s.filter);
    q += "&CMA=0&COR=0&CHN=1&SOT=0&NSS=1&RDX=42&FSS=0&REP=1";
    return q;
}

QString checkSignalEnd() { return QStringLiteral("/cmd.htm?WRK=8&ABP=-1"); }

QString registerRequest(qint64 utc, int offset) {
    return QStringLiteral("/cfg.htm?UTC=%1&TIZ=%2&DAL=0&IAM=LIBREIR").arg(utc).arg(offset);
}

QStringList resultNames(const QByteArray& page) {
    static const QRegularExpression td("<td\\s+id\\s*=\\s*\"?DAFI\"?[^>]*>(?:\\s*<a[^>]*>)?([^<]*)<", QRegularExpression::CaseInsensitiveOption);
    QStringList l;
    for (auto it = td.globalMatch(QString::fromUtf8(page)); it.hasNext();) {
        const QString name = it.next().captured(1).simplified();
        if (resultName(name) && !l.contains(name)) l << name;
    }
    return l;
}

bool resultName(const QString& name) {
    static const QRegularExpression re("^[A-Za-z][A-Za-z0-9_]{0,31}\\.\\d{1,3}$");
    return re.match(name).hasMatch();
}

static bool checkMeasure(const QString& pq, QString* why) {
    const bool preview = pq.startsWith("/cmd.htm?WRK=3&");
    QMap<QString, QString> v;
    for (const QString& kv : pq.section('?', 1).split('&')) {
        const QString k = kv.section('=', 0, 0);
        if (k.isEmpty() || v.contains(k)) return no(why, "not the allowed measure request");
        v[k] = kv.section('=', 1);
    }
    const QStringList unlisted = notListed(pq.section('?', 1));
    if (!unlisted.isEmpty()) return no(why, "not in this bench's list: " + unlisted.join(", "));
    ScanSettings s = defaults();
    if (preview) {   // its own fixed values; the optics as set
        s.source = v["SRC"].toInt();
        s.highPass = v["HPF"].toInt();
        s.filter = v["OPF"].toInt();
        const double laser = v["HFW"].toDouble() + 10;
        if (!(laser >= 10000 && laser <= 15000)) return no(why, "check signal: no usable laser wavenumber");
        return validate(s, why) && (pq == checkSignalRequest(s, laser) || no(why, "not the allowed check-signal request"));
    }
    s.delayMeasure = v["DLY"].toInt();
    s.delayDevice = v["DEL"].toInt();
    s.resolution = v["RES"].toDouble();
    s.source = v["SRC"].toInt();
    s.highPass = v["HPF"].toInt();
    s.beamsplitter = v["BMS"].toInt();
    s.detector = v["DTC"].startsWith("0x") ? v["DTC"].mid(2).toInt(nullptr, 16) : -1;
    s.velocity = v["VEL"];
    s.acquisition = v["AQM"];
    s.wantedHigh = v["HFW"].toDouble();
    s.wantedLow = v["LFW"].toDouble();
    s.trigger = v["SON"].toInt();
    s.preampSample = s.preampBackground = v["PGN"].toInt();
    s.filter = v["OPF"].toInt();
    s.correlation = v["CMA"].toInt();
    s.channel = v["CHN"].toInt();
    s.waitReady = v["RDX"].toInt();
    if (v["SOT"] == "1") s.minutes = v["MIN"].toDouble();
    else s.scans = v["NSS"].toInt() / 2;
    const int rep = v["REP"].toInt();
    if (rep < 1 || rep > 100) return no(why, "REP: 1 to 100");
    if (!validate(s, why)) return false;
    // whatever was not read above, or not in this form, makes the text differ
    return pq == measureRequest(s, false, rep, -1) || no(why, "not the allowed measure request");
}

bool checkRequest(const QString& pq, QString* why, bool operatorAbort) {
    // pages: every one is linked from the bench's own first page
    static const QSet<QString> pages = {"/opuslinks.htm", "/cfg.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm", "/stat.htm",
                                        "/datafile.htm"};
    if (pages.contains(pq) || pq == "/cmd.htm?WRK=8&BRK=2" || pq == checkSignalEnd()) return true;
    if (pq == "/cmd.htm?WRK=8&BRK=1") return operatorAbort || no(why, "Abort (BRK=1) only on the operator's explicit Abort");
    static const QRegularExpression reg("^/cfg\\.htm\\?UTC=\\d{9,11}&TIZ=-?\\d{1,5}&DAL=0&IAM=LIBREIR$");
    if (reg.match(pq).hasMatch() || (pq.startsWith('/') && resultName(pq.mid(1)))) return true;
    if (pq.startsWith("/cmd.htm?WRK=1&") || pq.startsWith("/cmd.htm?WRK=3&")) return checkMeasure(pq, why);
    return no(why, "not on the list of allowed requests");
}

// ---- pages

bool identity(const QByteArray& page, QString* model, QString* serial) {
    static const QRegularExpression h2("<h2>\\s*([A-Za-z][\\w-]*)\\s+([\\w ]+?)\\s+-\\s+[^<]+</h2>", QRegularExpression::CaseInsensitiveOption);
    const auto m = h2.match(QString::fromUtf8(page));
    if (!m.hasMatch() || !page.contains("stat.htm") || !page.contains("cmd.htm")) return false;
    *model = m.captured(1);
    *serial = m.captured(2).simplified();
    return true;
}

QMap<QString, QString> values(const QByteArray& page) {
    QMap<QString, QString> m;
    static const QRegularExpression td("<td\\s+id\\s*=\\s*\"?([+_A-Z0-9]+)\"?[^>]*>([^<]*)<", QRegularExpression::CaseInsensitiveOption);
    auto it = td.globalMatch(QString::fromUtf8(page));
    while (it.hasNext()) {
        const auto x = it.next();
        // (some names stand twice, first as a value, then in the command list: the list wins)
        m[x.captured(1).toUpper()] = x.captured(2).simplified();
    }
    return m;
}

bool knownBench(const QByteArray& cfg, QString* why) {
    const QMap<QString, QString> v = values(cfg);
    QStringList missing;
    for (const QString& k : measureRequest(defaults(), false, 1, 0).section('?', 1).split('&')) {
        const QString name = k.section('=', 0, 0);
        if (name != "WRK" && !v.contains(name)) missing << name;
    }
    if (!missing.isEmpty()) return no(why, "this bench does not list: " + missing.join(", "));
    const struct { const char* key; const char* code; } fixed[] = {{"SRC", "101"}, {"DTC", "65120"}, {"BMS", "1"}, {"VEL", "7.5"},
                                                                   {"AQM", "DD"}, {"CHN", "1"}, {"PGN", "1"}, {"OPF", "0"},
                                                                   {"HPF", "1"}, {"UWN", "1"}, {"COR", "0"}};
    for (const auto& f : fixed)
        if (!v[f.key].contains(QStringLiteral("*!%1=").arg(QLatin1String(f.code))))
            return no(why, QStringLiteral("this bench does not offer %1=%2").arg(QLatin1String(f.key), QLatin1String(f.code)));
    // the stored laser calibrations: number 2 is asked for
    if (!v["+_ITC"].contains("*!2=")) return no(why, "this bench has no laser calibration 2");
    return true;
}

bool fitsLists(const QString& pq, const QMap<QString, QString>& listed, QString* why) {
    for (const QString& kv : pq.section('?', 1).split('&')) {
        const QString k = kv.section('=', 0, 0), v = kv.section('=', 1);
        if (k == "WRK") continue;
        if (!listed.contains(k)) return no(why, "this bench does not list " + k);
        const QString l = listed[k];
        if (!l.startsWith("*!")) continue;   // a number or text
        const QString code = v.startsWith("0x") ? QString::number(v.mid(2).toInt(nullptr, 16)) : v;
        bool ok = l.contains("*!" + code + "=");
        if (!ok && (k == "CMA" || k == "RDX")) {
            int rest = code.toInt();
            for (int bit = 1; bit <= rest; bit <<= 1)
                if ((rest & bit) && l.contains(QStringLiteral("*!%1=").arg(bit))) rest &= ~bit;
            ok = rest == 0;
        }
        if (!ok) return no(why, QStringLiteral("this bench does not offer %1=%2").arg(k, code));
    }
    return true;
}

const Message* message(int code) {
    static const Message m[] = {
        {40650, "source", "The infrared source is near the end of its expected life.",
         "Spectra measured now stay valid. An ageing source gives less light, so more noise, and drifts more between "
         "background and sample. When it fails there is no signal at all.",
         "Order a spare source. Until it is changed, measure a new background often (every 10 to 15 min) and check the "
         "noise now and then with Instrument ▸ Check with the built-in polystyrene."},
        {60153, "laser", "The laser's wavenumber needs calibrating.",
         "The laser sets the wavenumber scale: every band may be shifted, all by the same fraction (largest at high "
         "wavenumber). Heights and areas are not affected, and spectra from this bench still compare with each other. "
         "Matches with a library or another instrument may be off.",
         "Run Instrument ▸ Check with the built-in polystyrene: it measures the shift. Within 1 cm⁻¹ the bench can be used "
         "as it is; if not, have the instrument responsible calibrate the laser."},
        {60139, "ready", "The regular performance test is due.",
         "Not a fault: the bench measures. Its noise, resolution and wavenumber scale have not been tested lately, so "
         "nothing vouches for them.",
         "Run Instrument ▸ Check with the built-in polystyrene and keep its result. The bench keeps this message until its own "
         "test has been run."},
    };
    for (const Message& x : m)
        if (x.code == code) return &x;
    return nullptr;
}

// ---- simulator

// the bench's command list (cfg.htm): the names LibreIR's request may hold
static const QMap<QString, QString>& commandList() {
    static const QMap<QString, QString> m{
        {"AAR", "@string"}, {"ABP", "@int"}, {"ADM", "*!0=Reinit@*!1=Fast Adjust Mode@*!2=Stop@*!3=Slow Adjust Mode@"},
        {"AQM", "*!DD=Double Sided,Forward-Backward@"}, {"BMS", "*!1=KBr@"},
        {"BRK", "*!1=Abort measurement@*!2=Stop measurement@*!4=Skip \ncurrent \"Waiting for Delay\"@"},
        {"CHN", "*!1=Sample Compartment@"}, {"CMA", "*!4=ADC FS@*!8=Vel@*!32=IFG_Length_Diff@"}, {"CNM", "@string"},
        {"COR", "*!0=Off@*!1=On@"}, {"DEL", "@int"}, {"DLY", "[0, ]@int"}, {"DTC", "*!65120=RT-DLATGS [Internal Pos.1]@"},
        {"FSS", "@int"}, {"HFW", "@float"}, {"HPF", "*!0=Off@*!1=On@"}, {"ITC", "[-2, ]@int"}, {"LFW", "@float"},
        {"LWN", "[10000.000, 15000.000]@float"}, {"MIN", "@float"}, {"NSS", "[1, ]@int"},
        {"OPF", "*!0=Open@*!1=Filter Polystyrene@*!2=Poly50@"}, {"PGN", "*!1=Standard@"},
        {"RDX", "*!2=Detector@*!8=Sample Temperature@*!32=Source@*!34=Ovp@"}, {"RDY", "@int"}, {"REP", "@int"},
        {"RES", "[2.000, 256.000]@float"}, {"SFM", "@string"}, {"SNM", "@string"},
        {"SON", "*!0=Off@*!1=Internal Trigger@*!2=External Trigger@*!3=Both Trigger@"},
        {"SOT", "*!0=Scans@*!1=Minutes@"}, {"SRC", "*!0=Off@*!101=MIR@"}, {"TSR", "@int"}, {"UWN", "*!0=Off@*!1=On@"},
        {"VEL", "*!7.5=7.5 KHz@"}, {"WRK", "@int"},
        {"+_DTC", "*!65120=0.000000; 1.000000@"}, {"+_ITC", "*!2=11615.000000cm-1@*!1=11613.500000cm-1@"}};
    return m;
}

QStringList notListed(const QString& query) {
    QStringList out;
    for (const QString& kv : query.split('&', Qt::SkipEmptyParts)) {
        const QString k = kv.section('=', 0, 0);
        if (!commandList().contains(k)) out << k;
    }
    return out;
}

QByteArray simPage(const QString& name, const QString& body) {
    return QStringLiteral("<!DOCTYPE html PUBLIC \"-//W3C//DTD HTML 4.01 Transitional//EN\" \"http://www.w3.org/TR/html4/loose.dtd\">\n"
                          "<html><head>\n<title>%1</title>\n</head>\n<body bgcolor=\"#ECECE4\">\n<h2>SIMULATED SIM - %1</h2>\n<hr>\n"
                          "%2\n<hr>\n<h4>Page generated by the simulator</h4>\n</body></html>").arg(name, body).toUtf8();
}

static QString table(const QString& legend, const QString& rows) {
    return QStringLiteral("<fieldset>\n  <legend><b>%1</b></legend>\n  <table border=\"1\">\n    <tbody>%2</tbody></table>\n</fieldset>\n")
        .arg(legend, rows);
}
static QString row(const QString& name, const QString& id, const QString& v) {
    return QStringLiteral("<tr>\n      <td>%1</td>\n      <td id=\"%2\">%3</td>\n    </tr>\n").arg(name, id, v);
}

QByteArray simStaticPage(const QString& path, const QString& fault, const QStringList& refused) {
    const QString p = path.section('?', 0, 0);
    if (p == "/opuslinks.htm") {
        QString r;
        for (const auto& [name, id, link] : {std::tuple<const char*, const char*, const char*>{"Config", "CFLK", "cfg.htm"},
                                             {"Status", "MSLK", "stat.htm"}, {"Command", "CMLK", "cmd.htm"},
                                             {"Messages", "ERLK", "msg.htm"}, {"Diagnostics", "DIAG", "diag.htm"},
                                             {"Optical Components", "OPT_COMP", "opt_comp.htm"},
                                             {"Result Files", "RESULT", "datafile.htm"}})
            r += row(name, id, link);
        return simPage("private links", table("Links", r));
    }
    if (p == "/cfg.htm") {
        QString g = row("Max Resolution", "MAXRES", "2.000") + row("Laser Wavenumber", "KLWN", "11600.000000"),
                o = row("Are above addresses identical?", "MSTR", "Yes"), c, a;
        for (auto it = commandList().begin(); it != commandList().end(); ++it)
            (it.key().startsWith('+') ? a : c) += row(QString(it.key()).remove("+_"), it.key(), it.value());
        return simPage("Optics Config", table("General Information", g) + table("Owner Information", o) +
                                            table("ComboBox Commands", c) + table("Additional Parameters for Commands", a));
    }
    if (p == "/opt_comp.htm") return simPage("Optical Components", "<p>Simulated</p>");
    if (p == "/msg.htm") {
        struct M { const char* time; QString code, sender, command, text; };
        QList<M> ms;
        if (fault == "warning")
            ms << M{"12:00:00", "60153", "Interpreter", "UWN", "Laser wavelength calibration is required"}
               << M{"12:00:40", "40650", "SourceUnit", "Expected lifetime elapsed, unreliable operation",
                    "End of lifetime is nearly reached, spare part will be required"}
               << M{"12:05:00", "60139", "ITC 2:Time Interval=168.000 hours", "ITC=2", "Performance qualification is required"};
        if (fault == "error") ms << M{"12:00:00", "99999", "Simulator", "", "Simulated fault"};
        for (const QString& r : refused) ms << M{"12:10:00", "99998", "Simulator", r, "Unknown parameter"};
        if (ms.isEmpty())   // (the page without messages has not been seen on this bench: Harry's form)
            return simPage("Messages", table("Messages", "<tr bgcolor=\"#90C090\">\n<th id=\"NOERR\">No error</th></tr>"));
        QString r = "<tr>\n<th>Timestamp</th>\n<th>Code</th>\n<th>Level</th>\n<th>Sender/Answer</th>\n<th>Command</th>\n<th>Message</th>\n</tr>\n";
        for (const M& m : ms)
            r += QStringLiteral("<tr bgcolor=\"#FFFF60\">\n<td id=\"ERTI\">%1</td>\n<td id=\"ECOD\">%2</td>\n<td id=\"ELVL\">U</td>\n"
                                "<td id=\"ESEN\">%3</td>\n<td id=\"ECMD\">%4</td>\n<td id=\"EMSG\">%5</td>\n</tr>\n")
                     .arg(QLatin1String(m.time), m.code, m.sender, m.command, m.text);
        return simPage("Messages", table("Messages", r));
    }
    if (p == "/diag.htm") {
        QString r;
        for (const auto& [id, name] : {std::pair<QString, QString>{"DIAG_SCN", "Scanner"}, {"DIAG_DTC", "Detectors"},
                                       {"DIAG_LSR", "Diode Laser"}, {"DIAG_SRC", "IR Source"}, {"DIAG_AUU", "Automation Units"},
                                       {"DIAG_RDY", "Instrument Ready"}}) {
            QString res = "OK", col = "#90C090";
            if (fault == "warning" && (id == "DIAG_SRC" || id == "DIAG_RDY")) res = "WARNING", col = "#FFFF60";
            if (fault == "error" && id == "DIAG_RDY") res = "Simulated fault", col = "#FF6060";
            r += QStringLiteral("<tr>\n      <td id=\"%1\"><a href=\"/diag/%1.htm\">%2</a></td>\n      <td bgcolor=\"%3\">%4</td>\n    </tr>\n")
                     .arg(id, name, col, res);
        }
        return simPage("Diagnostics Page", table("List of Checked Functions", r));
    }
    return {};
}

double simScaleError(const QString& fault) { return fault == "warning" ? 2.0e-4 : fault == "error" ? 6.0e-4 : 0; }

double builtInFilm(double w, int filter) {
    if (filter != 1 && filter != 2) return 0;
    struct B { double c, a, hw; };
    // positions: NIST SRM 1921b, band minima (certified ones); heights and widths roughly those of a 38 um film
    static const B bands[] = {{3082.26, .15, 6},  {3060.16, .34, 6},   {3025.99, .62, 6.5}, {3001.20, .11, 5},  {2923.5, .95, 11},
                              {2849.48, .55, 8},  {1942.97, .10, 9},   {1870, .06, 8},      {1801, .05, 8},     {1743, .06, 8},
                              {1601.29, .36, 3},  {1582.98, .19, 2.6}, {1492.6, .95, 4.5},  {1451.9, .80, 6},   {1154.50, .09, 4},
                              {1069.22, .16, 6},  {1028.27, .35, 4},   {906.63, .17, 6},    {841.79, .06, 7},   {756, 1.6, 7},
                              {698, 2.2, 7},      {539.41, .6, 8}};
    double a = 0;
    for (const B& b : bands) a += b.a / (1 + std::pow((w - b.c) / b.hw, 2));
    return 0.03 + a * (filter == 2 ? 1.3 : 1.0);
}

}  // namespace ir::alfie
