#include <atomic>
#include "core/harry.h"
#include "core/alfie.h"
#include "core/alfiescan.h"

#include "core/ft.h"
#include "core/trafficlog.h"

#include <QFile>
#include <QDateTime>
#include <QJsonArray>
#include <QSet>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTcpSocket>
#include <QThread>
#include <QTimeZone>
#include <QUrlQuery>
#include <algorithm>
#include <cmath>
#include <optional>
#include <cstring>
#include <random>

namespace ir {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

// ======================================================================= transport

void HttpTransport::note(const QString& text) {
    if (m_log) m_log->note(text);
}

bool TcpHttpTransport::get(const QString& pq, QByteArray* body, QString* contentType, int timeoutMs, QString* error) {
    QElapsedTimer t;   // timeoutMs: the whole exchange, the connection and the sending included
    t.start();
    QTcpSocket s;
    s.connectToHost(m_host, m_port);
    if (!s.waitForConnected(std::min(timeoutMs, 5000)))
        return fail(error, QStringLiteral("no answer from %1:%2 (%3). Is the spectrometer on, and this computer on "
                                          "its network (10.10.0.x)?").arg(m_host).arg(m_port).arg(s.errorString()));
    const QByteArray req = "GET " + pq.toLatin1() + " HTTP/1.1\r\nAccept: */*\r\nUser-Agent: Mozilla/4.0 (compatible; LibreIR)\r\n"
                           "Host: " + m_host.toLatin1() + "\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n";
    if (m_log) m_log->data("out", pq.toLatin1());
    s.write(req);
    s.waitForBytesWritten(int(std::clamp<qint64>(timeoutMs - t.elapsed(), 1, 2000)));
    QByteArray all;
    qint64 need = -1, headerEnd = -1;
    while (t.elapsed() < timeoutMs) {
        if (s.bytesAvailable() == 0 && !s.waitForReadyRead(int(std::clamp<qint64>(timeoutMs - t.elapsed(), 1, 200)))) {
            if (s.state() != QAbstractSocket::ConnectedState) break;
            continue;
        }
        all += s.readAll();
        if (headerEnd < 0 && (headerEnd = all.indexOf("\r\n\r\n")) >= 0) {
            const QRegularExpression cl("Content-Length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
            const auto m = cl.match(QString::fromLatin1(all.left(headerEnd)));
            if (m.hasMatch()) need = m.captured(1).toLongLong();
        }
        if (headerEnd >= 0 && need >= 0 && all.size() - headerEnd - 4 >= need) break;
    }
    if (headerEnd < 0) return fail(error, "no HTTP answer to " + pq);
    const QString head = QString::fromLatin1(all.left(headerEnd));
    *body = all.mid(headerEnd + 4);
    if (need >= 0 && body->size() < need)   // the link dropped or timed out mid-page: never a part of a page taken as whole
        return fail(error, QStringLiteral("incomplete answer to %1 (%2 of %3 bytes)").arg(pq).arg(body->size()).arg(need));
    const QRegularExpression ct("Content-Type:\\s*([^\\r\\n]+)", QRegularExpression::CaseInsensitiveOption);
    if (contentType) *contentType = ct.match(head).captured(1).trimmed();
    if (m_log) {
        if (body->startsWith("\x0a\x0a\xfe\xfe")) m_log->note(QStringLiteral("spectrometer file, %1 bytes").arg(body->size()));
        else m_log->data("in", body->left(400));
    }
    if (!head.startsWith("HTTP/1.0 200") && !head.startsWith("HTTP/1.1 200"))
        return fail(error, "the bench answered " + head.section("\r\n", 0, 0) + " to " + pq);
    return true;
}

bool SimHttpTransport::get(const QString& pq, QByteArray* body, QString* contentType, int, QString* error) {
    if (m_log) m_log->data("out", pq.toLatin1(), true);
    int st = 200;
    *body = m_sim->handle(pq, contentType, &st);
    if (m_log) {
        if (body->startsWith("\x0a\x0a\xfe\xfe")) m_log->note(QStringLiteral("spectrometer file, %1 bytes").arg(body->size()));
        else m_log->data("in", body->left(400));
    }
    return st == 200 || fail(error, QStringLiteral("simulator: %1 for %2").arg(st).arg(pq));
}

// ======================================================================= settings, allowlist, pages

QJsonObject ScanSettings::toJson() const {
    return {{"resolution", resolution}, {"scans", scans}, {"minutes", minutes}, {"aperture_um", apertureUm},
            {"low", low}, {"high", high}, {"source", source}, {"low_pass", lowPass}, {"high_pass", highPass},
            {"beamsplitter", beamsplitter}, {"detector", detector}, {"velocity", velocity}, {"acquisition", acquisition},
            {"wanted_high", wantedHigh}, {"wanted_low", wantedLow}, {"phase_resolution", phaseResolution},
            {"trigger", trigger}, {"preamp_sample", preampSample}, {"preamp_background", preampBackground},
            {"filter", filter}, {"correlation", correlation}, {"wait_ready", waitReady}, {"gain_sample", gainSample},
            {"gain_background", gainBackground}, {"delay_device", delayDevice}, {"delay_measure", delayMeasure},
            {"sample_position", samplePosition}, {"background_position", backgroundPosition},
            {"repeat", repeat}, {"repeat_delay", repeatDelay}, {"live_view", liveView}, {"gain_switch", gainSwitch},
            {"gain_switch_width", gainSwitchWidth}, {"phase_correction", phaseCorrection}, {"channel", channel}};
}

QJsonObject ScanSettings::backgroundKey() const {
    QJsonObject o = toJson();
    // what a background does not depend on: the sample's own gain, preamp and changer position, how long it is
    // measured, repeats
    for (const char* k : {"gain_sample", "preamp_sample", "sample_position", "scans", "minutes", "repeat", "repeat_delay", "live_view"}) o.remove(k);
    return o;
}

double ScanSettings::estimateSeconds() const {
    const double vel = std::max(0.1, velocity.toDouble());
    if (minutes > 0) return delayMeasure + minutes * 60 + 2;
    return delayMeasure + 2 + scans * 0.841 * 4 / resolution * 10 / vel;
}

// a code from a list given as a number (10 -> "10.0", 120 -> "120.") or as the code itself
static QString codeOf(const QJsonValue& v, const QString& key, const QString& dflt) {
    const QVector<Choice> list = harry::allowedChoices().value(key);
    if (v.isString()) {
        for (const Choice& c : list)
            if (c.code == v.toString()) return c.code;
        bool ok = false;
        const double d = v.toString().toDouble(&ok);
        if (!ok) return v.toString();   // refused by validate()
        return codeOf(QJsonValue(d), key, dflt);
    }
    if (v.isDouble()) {
        for (const Choice& c : list)
            if (std::abs(c.code.toDouble() - v.toDouble()) < 1e-6) return c.code;
        return QString::number(v.toDouble());
    }
    return dflt;
}

static int intOf(const QJsonValue& v, int dflt) {
    if (v.isString()) {   // "0x4020" or "16416"
        bool ok = false;
        const QString s = v.toString().trimmed();
        const int x = s.startsWith("0x", Qt::CaseInsensitive) ? s.mid(2).toInt(&ok, 16) : s.toInt(&ok);
        return ok ? x : dflt;
    }
    return v.isDouble() ? int(std::lround(v.toDouble())) : dflt;
}

ScanSettings ScanSettings::fromJson(const QJsonObject& o, const ScanSettings& b) {
    ScanSettings s = b;
    auto dbl = [&](const char* k, double* v) { if (o.contains(k)) *v = o[k].toDouble(*v); };
    auto in = [&](const char* k, int* v) { if (o.contains(k)) *v = intOf(o[k], *v); };
    dbl("resolution", &s.resolution);
    in("scans", &s.scans);
    dbl("minutes", &s.minutes);
    if (o.contains("scans") && !o.contains("minutes")) s.minutes = 0;   // scans given: count scans
    in("aperture_um", &s.apertureUm);
    if (o.contains("aperture_mm")) s.apertureUm = int(std::lround(o["aperture_mm"].toDouble() * 1000));
    dbl("low", &s.low);
    dbl("high", &s.high);
    in("source", &s.source);
    if (o.contains("low_pass")) s.lowPass = codeOf(o["low_pass"], "LPF", s.lowPass);
    in("high_pass", &s.highPass);
    if (o.contains("high_pass") && o["high_pass"].isBool()) s.highPass = o["high_pass"].toBool() ? 1 : 0;
    in("beamsplitter", &s.beamsplitter);
    in("detector", &s.detector);
    if (o.contains("velocity")) s.velocity = codeOf(o["velocity"], "VEL", s.velocity);
    if (o.contains("acquisition")) s.acquisition = o["acquisition"].toString(s.acquisition).toUpper();
    dbl("wanted_high", &s.wantedHigh);
    dbl("wanted_low", &s.wantedLow);
    dbl("phase_resolution", &s.phaseResolution);
    in("channel", &s.channel);
    in("trigger", &s.trigger);
    in("sample_position", &s.samplePosition);
    in("background_position", &s.backgroundPosition);
    in("preamp_sample", &s.preampSample);
    in("preamp_background", &s.preampBackground);
    in("filter", &s.filter);
    in("correlation", &s.correlation);
    in("wait_ready", &s.waitReady);
    in("gain_sample", &s.gainSample);
    in("gain_background", &s.gainBackground);
    in("delay_device", &s.delayDevice);
    in("delay_measure", &s.delayMeasure);
    in("repeat", &s.repeat);
    in("repeat_delay", &s.repeatDelay);
    if (o.contains("live_view")) s.liveView = o["live_view"].toBool(s.liveView);
    if (o.contains("gain_switch")) s.gainSwitch = o["gain_switch"].isBool() ? o["gain_switch"].toBool() : intOf(o["gain_switch"], 0) != 0;
    in("gain_switch_width", &s.gainSwitchWidth);
    if (o.contains("phase_correction")) s.phaseCorrection = o["phase_correction"].toString(s.phaseCorrection).toUpper();
    return s;
}

namespace harry {

QJsonObject parseDiagnostics(const QByteArray& html) {
    QJsonObject diag;
    static const QRegularExpression row(QStringLiteral("<TR[^>]*>\\s*<TD[^>]*>(.*?)</TD>\\s*<TD[^>]*>(.*?)</TD>"),
                                        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
    auto it = row.globalMatch(QString::fromLatin1(html));
    while (it.hasNext()) {
        const auto m = it.next();
        const QString name = QString(m.captured(1)).remove(tag).simplified();
        const QString result = QString(m.captured(2)).remove(tag).simplified();
        if (!name.isEmpty()) diag[name] = result;
    }
    return diag;
}

// each row: <TR><TD ID=DIAG_SRC><A HREF="/diag_SRC.htm">\nIR Source</A></TD>\n<TD BGCOLOR=#8FBC8F>OK</TD></TR>
QJsonArray parseDiagnosticRows(const QByteArray& html) {
    QJsonArray out;
    // row by row, so that a row with one cell (a heading, a button) never takes the next row's cells
    static const QRegularExpression rowRe(QStringLiteral("<TR[^>]*>(.*?)</TR>"),
                                          QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression row(
        QStringLiteral("^\\s*<TD([^>]*)>(.*?)</TD>\\s*<TD([^>]*)>(.*?)</TD>"),
        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
    static const QRegularExpression id(QStringLiteral("ID\\s*=\\s*\"?([A-Za-z0-9_]+)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression color(QStringLiteral("BGCOLOR\\s*=\\s*\"?(#?[A-Za-z0-9]+)"), QRegularExpression::CaseInsensitiveOption);
    auto it = rowRe.globalMatch(QString::fromLatin1(html));
    while (it.hasNext()) {
        const auto m = row.match(it.next().captured(1));
        if (!m.hasMatch()) continue;
        const QString name = QString(m.captured(2)).remove(tag).simplified();
        if (name.isEmpty()) continue;
        out.append(QJsonObject{{"id", id.match(m.captured(1)).captured(1)}, {"name", name},
                               {"result", QString(m.captured(4)).remove(tag).simplified()},
                               {"color", color.match(m.captured(3)).captured(1)}});
    }
    return out;
}

// <TR BGCOLOR=#8FBC8F>\n<TH ID=NOERR>No error</TH></TR> (the only form seen); other rows are taken the same way
QJsonArray parseMessages(const QByteArray& html, int max) {
    QJsonArray out;
    static const QRegularExpression row(QStringLiteral("<TR([^>]*)>(.*?)</TR>"),
                                        QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression cell(QStringLiteral("<T[HD]([^>]*)>(.*?)</T[HD]>"),
                                         QRegularExpression::CaseInsensitiveOption | QRegularExpression::DotMatchesEverythingOption);
    static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
    static const QRegularExpression id(QStringLiteral("ID\\s*=\\s*\"?([A-Za-z0-9_]+)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression color(QStringLiteral("BGCOLOR\\s*=\\s*\"?(#?[A-Za-z0-9]+)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression coded("\\bid\\s*=\\s*\"?ECOD\\b", QRegularExpression::CaseInsensitiveOption);
    const bool table = QString::fromLatin1(html).contains(coded);
    auto it = row.globalMatch(QString::fromLatin1(html));
    while (it.hasNext() && out.size() < max) {
        const auto r = it.next();
        if (r.captured(2).contains(coded)) {   // a table of messages (Alfie)
            const auto v = alfie::values(r.captured(2).toUtf8());
            out.append(QJsonObject{{"id", v["ECOD"]}, {"code", v["ECOD"].toInt()}, {"time", v["ERTI"]}, {"level", v["ELVL"]},
                                   {"sender", v["ESEN"]}, {"command", v["ECMD"]}, {"text", v["EMSG"]},
                                   {"color", color.match(r.captured(1)).captured(1)}});
            continue;
        }
        if (table && r.captured(2).contains("<th", Qt::CaseInsensitive)) continue;   // its column headings
        QStringList texts;
        QString rid, rcol = color.match(r.captured(1)).captured(1);
        auto cs = cell.globalMatch(r.captured(2));
        while (cs.hasNext()) {
            const auto c = cs.next();
            const QString t = QString(c.captured(2)).remove(tag).simplified();
            if (!t.isEmpty()) texts << t;
            if (rid.isEmpty()) rid = id.match(c.captured(1)).captured(1);
            if (rcol.isEmpty()) rcol = color.match(c.captured(1)).captured(1);
        }
        if (texts.isEmpty()) continue;
        out.append(QJsonObject{{"id", rid}, {"text", texts.join(" ")}, {"color", rcol}});
    }
    return out;
}

// "*!1=Open@*!2=Filter ...@"
static QVector<Choice> choiceList(const QString& text) {
    QVector<Choice> list;
    for (const QString& item : text.split('@', Qt::SkipEmptyParts)) {
        if (!item.startsWith("*!")) continue;
        const QString e = item.mid(2);
        const int eq = e.indexOf('=');
        if (eq <= 0) continue;
        list.append({e.left(eq), QString(e.mid(eq + 1)).replace("&amp;", "&")});
    }
    return list;
}

// cfg.htm, fieldset "COMBO Cmds": <TR><TD>OPF</TD><TD ID=OPF>*!1=Open@*!2=Filter ...@</TD></TR>
Choices parseChoices(const QByteArray& html) {
    Choices c;
    static const QRegularExpression row(QStringLiteral("<TD ID=([A-Z0-9_]+)>(\\*![^<]*)</TD>"));
    auto it = row.globalMatch(QString::fromLatin1(html));
    while (it.hasNext()) {
        const auto m = it.next();
        if (m.captured(1).startsWith("AAR_")) continue;   // component records, not choices
        const QVector<Choice> list = choiceList(m.captured(2));
        if (!list.isEmpty()) c[m.captured(1)] = list;
    }
    return c;
}

// the same from a page read already (Alfie: in whatever form its server writes it)
Choices choicesFrom(const QMap<QString, QString>& values) {
    Choices c;
    for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.key().startsWith("AAR_") || it.key().startsWith('+')) continue;
        const QVector<Choice> list = choiceList(it.value());
        if (!list.isEmpty()) c[it.key()] = list;
    }
    return c;
}

// Harry's lists (cfg.htm, 2026-12-01): what the vendor software offers in its dropdowns, so what LibreIR may send. AQM without SN
// and CMA as the vendor software's choices (0 off, 8 velocity, 44 on, 512 gate scans CTR): the values the vendor software was seen to send.
static Choices seleneChoices();
// the simulator's bench name (the page heading the driver reads the model and serial number from)
static QString simName(M model) { return model == M::Alfie ? alfie::kName + " SIM" : model == M::Selene ? QStringLiteral("SELENE SN_SIM") : QStringLiteral("VERTEX 80V SN_SIM"); }

Choices allowedChoices(M model) {
    if (model == M::Alfie) return alfie::choices();
    if (model == M::Selene) {
        static const Choices sc = seleneChoices();
        return sc;
    }
    static const Choices c = [] {
        Choices m;
        auto add = [&](const char* key, std::initializer_list<std::pair<const char*, const char*>> items) {
            for (const auto& [code, name] : items) m[key].append({QString::fromUtf8(code), QString::fromUtf8(name)});
        };
        add("OPF", {{"1", "Open"}, {"2", "Filter Polystyrene Foil"}, {"3", "Filter NG11"}, {"4", "Filter Polystyrene"},
                    {"5", "Filter NG9"}, {"6", "Filter NG4"}});
        add("SRC", {{"0", "Off"}, {"101", "MIR [left position]"}, {"103", "MIR"}, {"200", "Right Input"}});
        add("APT", {{"250", "0.25 mm"}, {"500", "0.5 mm"}, {"1000", "1 mm"}, {"1500", "1.5 mm"}, {"2000", "2 mm"},
                    {"2500", "2.5 mm"}, {"3000", "3 mm"}, {"3500", "3.5 mm"}, {"4000", "4 mm"}, {"5000", "5 mm"},
                    {"6000", "6 mm"}, {"8000", "8 mm"}});
        add("DTC", {{"16384", "LN-MCT Wide 2x2mm [Default address]"}, {"16416", "RT-DLaTGS [Internal Pos.1]"},
                    {"16448", "LN-MCT Wide [Internal Pos.2]"}});
        add("PGN", {{"0", "A"}, {"1", "B"}, {"2", "C"}, {"3", "Ref"}});
        add("LPF", {{"5.00", "5 KHz"}, {"10.0", "10 KHz"}, {"20.0", "20 KHz"}, {"40.0", "40 KHz"}, {"80.0", "Open"}});
        add("RDX", {{"0", "Off"}, {"2", "Detector cooled"}, {"8", "Sample temperature stable"}, {"16", "Vacuum control ready"}});
        add("VEL", {{"1.60", "1.6 kHz"}, {"2.50", "2.5 kHz"}, {"5.00", "5 kHz"}, {"7.50", "7.5 kHz"}, {"10.0", "10 kHz"},
                    {"20.0", "20 kHz"}, {"40.0", "40 kHz"}, {"60.0", "60 kHz"}, {"80.0", "80 kHz"}, {"120.", "120 kHz"},
                    {"140.", "140 kHz"}, {"160.", "160 kHz"}});
        add("AQM", {{"DD", "Double Sided,Forward-Backward"}, {"SD", "Single Sided,Forward-Backward"}, {"DN", "Double sided"}});
        add("BMS", {{"1", "KBr"}});
        add("CMA", {{"0", "Off"}, {"8", "Vel"}, {"44", "On"}, {"512", "Gate scans CTR"}});
        add("GNS", {{"1", "x1"}, {"2", "x2"}, {"4", "x4"}, {"8", "x8"}, {"16", "x16"}, {"-1", "Automatic"}});
        add("HPF", {{"0", "Open"}, {"1", "On"}});
        add("SON", {{"0", "Off"}, {"1", "On"}, {"4", "Trigger Measurement"}, {"8", "Trigger Sequence"}});
        add("CHN", {{"1", "Sample Compartment"}});
        return m;
    }();
    return c;
}

// Selene (the vendor's instrument file for the bench and its microscope configuration, 2026-12-09): one source, KBr,
// filter-wheel positions 1-6, apertures to 12 mm, velocities 5-40 kHz, low-pass 10 kHz or open, preamp A-D, the bench's
// DTGS or the microscope's MCT, CHN 0 sample compartment / 1 right exit (the microscope). AQM, CMA, SON, RDX as sent.
static Choices seleneChoices() {
    Choices m;
    auto add = [&](const char* key, std::initializer_list<std::pair<const char*, const char*>> items) {
        for (const auto& [code, name] : items) m[key].append({QString::fromUtf8(code), QString::fromUtf8(name)});
    };
    add("OPF", {{"1", "Open"}, {"2", "Filter Polystyrene Foil"}, {"3", "Filter NG11"}, {"4", "Filter 4"}, {"5", "Filter 5"},
                {"6", "Filter 6"}});
    add("SRC", {{"101", "MIR"}});
    add("APT", {{"250", "0.25 mm"}, {"500", "0.5 mm"}, {"1000", "1 mm"}, {"1500", "1.5 mm"}, {"2000", "2 mm"},
                {"2500", "2.5 mm"}, {"3000", "3 mm"}, {"3500", "3.5 mm"}, {"4000", "4 mm"}, {"5000", "5 mm"},
                {"6000", "6 mm"}, {"7000", "7 mm"}, {"8000", "8 mm"}, {"9000", "9 mm"}, {"10000", "10 mm"},
                {"12000", "12 mm"}});
    add("DTC", {{"16416", "RT-DLaTGS [Internal]"}, {"16480", "Microscope MCT [External]"}});
    add("CHN", {{"0", "Sample Compartment"}, {"1", "Right Exit"}});
    add("PGN", {{"0", "A"}, {"1", "B"}, {"2", "C"}, {"3", "D"}});
    add("LPF", {{"10.0", "10 KHz"}, {"40.0", "Open"}});
    add("RDX", {{"0", "Off"}, {"2", "Detector cooled"}});
    add("VEL", {{"5.00", "5 kHz"}, {"10.0", "10 kHz"}, {"20.0", "20 kHz"}, {"40.0", "40 kHz"}});
    add("AQM", {{"DD", "Double Sided,Forward-Backward"}, {"SD", "Single Sided,Forward-Backward"}, {"DN", "Double sided"}});
    add("BMS", {{"1", "KBr"}});
    add("CMA", {{"0", "Off"}});
    add("GNS", {{"1", "x1"}, {"2", "x2"}, {"4", "x4"}, {"8", "x8"}, {"16", "x16"}, {"-1", "Automatic"}});
    add("HPF", {{"0", "Open"}, {"1", "On"}});
    add("SON", {{"0", "Off"}, {"1", "On"}});
    return m;
}

ScanSettings defaults(M model) {
    ScanSettings s;
    if (model == M::Harry) return s;
    if (model == M::Alfie) return alfie::defaults();
    // the vendor software's request on Selene (VM, 2026-12-09): MIR 101, DTGS, sample compartment, 6 mm, 10 kHz,
    // high-pass open, preamp A
    s.source = 101;
    s.detector = 0x4020;
    s.channel = 0;
    s.apertureUm = 6000;
    s.highPass = 0;
    s.preampSample = s.preampBackground = 0;
    return s;
}

QString directCommandText(const QString& command) {
    static const QRegularExpression form("^([A-Za-z][A-Za-z0-9]{1,7})(?:[ \\t]*=[ \\t]*([A-Za-z0-9.,+\\-]{0,40}))?$");
    const auto m = form.match(command.trimmed());
    if (!m.hasMatch()) return QString();
    return m.captured(1).toUpper() + (m.capturedStart(2) >= 0 || command.contains('=') ? "=" + m.captured(2) : QString());
}

QString directRequest(const QString& command) {
    const QString c = directCommandText(command);
    if (c.isEmpty()) return QString();
    QString v = c.section('=', 1);
    v.replace('+', "%2b");   // a literal plus, not a space
    return "/cmd.htm?WRK=8&UNI=" + c.section('=', 0, 0) + (c.contains('=') ? "%3d" + v : QString());
}

QString microscopeRequest(const QString& what) {
    static const QMap<QString, QString> m{{"ir", "MOT56%3d1"}, {"vis", "MOT56%3d2"}, {"refl", "MOT56%3d4"},
                                          {"trans", "MOT56%3d5"}, {"panel", "MSR56%3d4"}, {"light", "MSR56%3d5"}};
    return m.contains(what) ? "/cmd.htm?WRK=8&UNI=" + m[what] : QString();
}

Choices offeredChoices(const Choices& bench, M model) {
    Choices out;
    const Choices allowed = allowedChoices(model);
    for (auto it = allowed.begin(); it != allowed.end(); ++it) {
        const QVector<Choice> fromBench = bench.value(it.key());
        if (fromBench.isEmpty() || it.key() == "CMA" || it.key() == "RDX") {   // CMA, RDX: bits; the vendor software's own choices
            out[it.key()] = it.value();
            continue;
        }
        for (const Choice& c : fromBench)
            for (const Choice& a : it.value())
                if (a.code == c.code) out[it.key()].append(c);
        if (out[it.key()].isEmpty()) out[it.key()] = it.value();
    }
    return out;
}

QJsonObject choicesToJson(const Choices& c) {
    QJsonObject o;
    for (auto it = c.begin(); it != c.end(); ++it) {
        QJsonArray a;
        // numbers (apertures, velocities) in rising order; what is not a number ("Open", "Automatic") stays before or after them
        QList<Choice> list(it.value().begin(), it.value().end());
        static const QRegularExpression number(QStringLiteral("^([0-9.]+) ?(k?Hz|mm|µm|um|cm|s|$)"));
        auto value = [](const Choice& x) { return number.match(x.name).captured(1).toDouble(); };
        auto isNumber = [](const Choice& x) { return number.match(x.name).hasMatch(); };
        const auto first = std::find_if(list.begin(), list.end(), isNumber);
        const auto last = std::stable_partition(first, list.end(), isNumber);
        std::stable_sort(first, last, [&](const Choice& p, const Choice& q) { return value(p) < value(q); });
        for (const Choice& x : list) a.append(QJsonObject{{"code", x.code}, {"name", x.name}});
        o[it.key()] = a;
    }
    return o;
}

QByteArray simulatedConfigPage(M model) {
    QString rows;
    // the bench's own lists (as the real bench's, with the choices LibreIR does not offer)
    Choices c = allowedChoices(model);
    c["AQM"].append(Choice{"SN", "Single sided"});
    c["CMA"] = {{"4", "ADC FS"}, {"8", "Vel"}, {"32", "IFG_Length_Diff"}, {"512", "Gate scans CTR"}};
    c["RDX"].removeFirst();
    if (model == M::Harry)
        c["VAC"] = {{"0", "Standby"}, {"1", "Evacuate instrument"}, {"2", "Vent instrument"},
                    {"3", "Evacuate interferometer compartment"}, {"4", "Evacuate sample compartment"},
                    {"5", "Vent sample compartment"}};
    else
        c["SRC"].prepend(Choice{"0", "Off"});
    c["SOT"] = {{"0", "Scans"}, {"1", "Minutes"}};
    for (auto it = c.begin(); it != c.end(); ++it) {
        QString list;
        for (const Choice& x : it.value()) list += "*!" + x.code + "=" + x.name + "@";
        rows += QStringLiteral("<TR><TD>%1</TD><TD ID=%1>%2</TD></TR>\n").arg(it.key(), list);
    }
    return ("<HTML><HEAD><TITLE>Optics Config</TITLE></HEAD><BODY><H2>" + simName(model) + " Optics Config</H2>\n"
            "<FIELDSET><LEGEND><B>COMBO Cmds</B></LEGEND>\n<TABLE BORDER>\n" + rows + "</TABLE></FIELDSET></BODY></HTML>").toLatin1();
}

QStringList resolutions(M model) { return model == M::Alfie ? alfie::resolutions() : QStringList{"2", "4"}; }
QList<int> apertures(M model) {
    QList<int> a;
    for (const Choice& c : allowedChoices(model).value("APT")) a << c.code.toInt();
    return a;
}

bool validate(const ScanSettings& s, QString* why, M model) {
    if (model == M::Alfie) return alfie::validate(s, why);
    auto no = [&](const QString& m) { return fail(why, m); };
    auto inList = [&](const char* key, const QString& code) {
        for (const Choice& c : allowedChoices(model).value(key))
            if (c.code == code) return true;
        return false;
    };
    const bool sel = model == M::Selene;
    if (!inList("CHN", QString::number(s.channel))) return no(sel ? "channel: 0 sample compartment, 1 microscope" : "channel: 1");
    // the microscope's exit goes with the microscope's detector (as the vendor software sent it), the bench's with the bench's
    if (sel && (s.channel == 1) != (s.detector == 0x4060)) return no("the microscope channel goes with the microscope detector (0x4060)");
    if (!resolutions(model).contains(QString::number(s.resolution))) return no("resolution: 4 or 2 cm-1");
    if (s.minutes <= 0 && (s.scans < 1 || s.scans > 1000)) return no("scans: 1 to 1000");
    if (s.minutes < 0 || s.minutes > 600 || (s.minutes > 0 && s.minutes < 0.1)) return no("minutes: 0.1 to 600 (0: count scans)");
    if (!inList("APT", QString::number(s.apertureUm))) return no(sel ? "aperture: one of the bench's (0.25 to 12 mm)" : "aperture: one of the bench's (0.25 to 8 mm)");
    if (s.low < 350 || s.high > 7900 || s.low >= s.high) return no("range: within 350 to 7900 cm-1, low below high");
    // a few points at every zero filling (factor 1: about one point per resolution)
    if (s.high - s.low < 4 * s.resolution) return no("range: at least 4 times the resolution wide");
    if (!inList("SRC", QString::number(s.source))) return no(sel ? "source: 101 MIR" : "source: 103 MIR, 101 MIR left, 200 right input, 0 off");
    if (!inList("LPF", s.lowPass)) return no(sel ? "low-pass filter: 10.0 or 40.0 (open) kHz" : "low-pass filter: 5.00, 10.0, 20.0, 40.0 or 80.0 (open) kHz");
    if (!inList("HPF", QString::number(s.highPass))) return no("high-pass filter: 1 on or 0 open");
    if (!inList("BMS", QString::number(s.beamsplitter))) return no("beamsplitter: 1 (KBr)");
    if (!inList("DTC", QString::number(s.detector)))
        return no(sel ? "detector: 0x4020 RT-DLaTGS, 0x4060 microscope MCT" : "detector: 0x4020 RT-DLaTGS, 0x4040 LN-MCT, 0x4000 LN-MCT 2x2 mm");
    if (!inList("VEL", s.velocity)) return no(sel ? "velocity: 5.00, 10.0, 20.0 or 40.0 kHz" : "velocity: one of the bench's (1.60 to 160. kHz)");
    if (!inList("AQM", s.acquisition)) return no("acquisition: DD, SD or DN");
    if (s.wantedLow < 0 || s.wantedHigh > 15800 || s.wantedLow >= s.wantedHigh) return no("wanted range: 0 to 15800 cm-1, low below high");
    if (s.phaseResolution != 16 && s.phaseResolution != 32) return no("phase resolution: 16 or 32 cm-1");
    if (!inList("SON", QString::number(s.trigger))) return no(sel ? "trigger: 0 off, 1 on" : "trigger: 0 off, 1 on, 4 measurement, 8 sequence");
    if (!inList("PGN", QString::number(s.preampSample)) || !inList("PGN", QString::number(s.preampBackground)))
        return no(sel ? "preamp: 0 A, 1 B, 2 C, 3 D" : "preamp: 0 A, 1 B, 2 C, 3 Ref");
    if (!inList("OPF", QString::number(s.filter))) return no("optical filter: 1 to 6");
    if (!inList("CMA", QString::number(s.correlation))) return no(sel ? "correlation: 0 off" : "correlation: 0 off, 8 velocity, 44 on, 512 gate scans CTR");
    if (!inList("RDX", QString::number(s.waitReady))) return no(sel ? "wait for: 0, 2 detector cooled" : "wait for: 0, 2 detector cooled, 8 sample temperature, 16 vacuum");
    if (!inList("GNS", QString::number(s.gainSample)) || !inList("GNS", QString::number(s.gainBackground)))
        return no("gain: 1, 2, 4, 8, 16 or -1 (automatic)");
    // DEL also carries the rest of a repeat interval (up to the 3600 s repeat delay)
    if (s.delayDevice < 0 || s.delayDevice > 3600 || s.delayMeasure < 0 || s.delayMeasure > 600) return no("delays: 0 to 600 s");
    if (s.repeat < 1 || s.repeat > 100) return no("repeat: 1 to 100");
    if (s.repeatDelay < 0 || s.repeatDelay > 3600) return no("repeat delay: 0 to 3600 s");
    return true;
}

static QString hex4(int v) { return "0x" + QString::number(v, 16).toUpper().rightJustified(4, '0'); }
static QString f6(double v) { return QString::number(v, 'f', 6); }

// The fixed head of the vendor software's request on Harry (2026-12-01): ITC=1, operator "Administrator", no sample name or form.
// Selene (VM, 2026-12-09): ITC=0.
static QString head(M model) {
    return QStringLiteral("AMD=7&UWN=1&ITC=%1&CNM=Administrator&SNM=&SFM=").arg(model == M::Selene ? 0 : 1);
}

QString measureRequest(const ScanSettings& s, bool sample, int repLeft, int del, M model) {
    if (model == M::Alfie) return alfie::measureRequest(s, sample, repLeft, del);
    // DEL: the bench's wait before scanning; the device-change delay, or (repeats after the first) what is left of the
    // repeat interval, start to start (the vendor software, 2026-12-08: DLR=30 -> DEL 22, 21, ...)
    const int delDevice = del >= 0 ? del : s.delayDevice;
    // The vendor software's order (Harry 2026-12-01, the vendor software 6.5 and 7.0 the same)
    QString q = QStringLiteral("/cmd.htm?WRK=1&") + head(model);
    q += QStringLiteral("&DLY=%1&DEL=%2&RES=%3&SRC=%4&LPF=%5&HPF=%6&BMS=%7&APT=%8&DTC=%9")
             .arg(s.delayMeasure).arg(delDevice).arg(f6(s.resolution)).arg(s.source).arg(s.lowPass)
             .arg(s.highPass).arg(s.beamsplitter).arg(hex4(s.apertureUm), hex4(s.detector));
    q += QStringLiteral("&VEL=%1&AQM=%2&HFW=%3&LFW=%4&PHR=%5&SON=%6&PGN=%7&OPF=%8&CMA=%9")
             .arg(s.velocity, s.acquisition, f6(s.wantedHigh), f6(s.wantedLow), f6(s.phaseResolution))
             .arg(s.trigger).arg(sample ? s.preampSample : s.preampBackground).arg(s.filter).arg(s.correlation);
    q += "&COR=1&LCL=0&LCH=32768&CHN=" + QString::number(s.channel);
    q += s.minutes > 0 ? "&SOT=1&MIN=" + f6(s.minutes) : "&SOT=0&NSS=" + QString::number(s.scans);
    q += QStringLiteral("&RDX=%1&FSS=0&TSR=256&GNS=%2&REP=%3&DDM=%4&DLR=%5")
             .arg(s.waitReady).arg(sample ? s.gainSample : s.gainBackground).arg(repLeft)
             .arg(sample && s.liveView ? 1 : 0).arg(s.repeatDelay);
    return q;
}

// The vendor software 6.5's Check Signal (emulated 2026-12-02): its own RES, AQM ("DN" as two bytes), range, one scan, gain x1,
// TSR=0; the optics as in the experiment (aperture, filters, phase resolution followed it). Delays, trigger, wait
// conditions and correlation off (as sent).
QString checkSignalRequest(const ScanSettings& s) {
    QString q = QStringLiteral("/cmd.htm?WRK=3&") + head(M::Harry);
    q += QStringLiteral("&DLY=0&DEL=0&RES=14.217618&SRC=%1&LPF=%2&HPF=%3&BMS=%4&APT=%5&DTC=%6&VEL=%7")
             .arg(s.source).arg(s.lowPass).arg(s.highPass).arg(s.beamsplitter).arg(hex4(s.apertureUm), hex4(s.detector), s.velocity);
    q += QStringLiteral("&AQM=0x4e44&HFW=15789.797586&LFW=10.000000&PHR=%1&SON=0&PGN=%2&OPF=%3&CMA=0")
             .arg(f6(s.phaseResolution)).arg(s.preampBackground).arg(s.filter);
    q += "&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=1&RDX=0&FSS=0&TSR=0&GNS=1&REP=1&DLR=0";
    return q;
}

bool parseMeasureRequest(const QString& pq, ScanSettings* out, bool* sample, int* repLeft, bool* preview) {
    if (!pq.startsWith("/cmd.htm?WRK=1&") && !pq.startsWith("/cmd.htm?WRK=3&")) return false;
    QMap<QString, QString> v;
    for (const QString& kv : pq.section('?', 1).split('&')) {
        const int eq = kv.indexOf('=');
        if (eq <= 0 || v.contains(kv.left(eq))) return false;   // repeated names (the vendor software's alignment steps): no
        v[kv.left(eq)] = kv.mid(eq + 1);
    }
    ScanSettings s;
    auto num = [&](const char* k, bool* ok) { return v.value(k).toDouble(ok); };
    auto toInt = [&](const char* k, int* x) {
        bool ok = false;
        const QString t = v.value(k);
        *x = t.startsWith("0x") ? t.mid(2).toInt(&ok, 16) : t.toInt(&ok);
        return ok;
    };
    bool ok = true, o;
    s.delayMeasure = int(num("DLY", &o)); ok &= o;
    s.delayDevice = int(num("DEL", &o)); ok &= o;
    s.resolution = num("RES", &o); ok &= o;
    ok &= toInt("SRC", &s.source) && toInt("HPF", &s.highPass) && toInt("BMS", &s.beamsplitter) &&
          toInt("APT", &s.apertureUm) && toInt("DTC", &s.detector) && toInt("SON", &s.trigger) &&
          toInt("PGN", &s.preampSample) && toInt("OPF", &s.filter) && toInt("CMA", &s.correlation) &&
          toInt("RDX", &s.waitReady) && toInt("GNS", &s.gainSample) && toInt("REP", repLeft) && toInt("DLR", &s.repeatDelay);
    s.preampBackground = s.preampSample;
    s.gainBackground = s.gainSample;
    s.lowPass = v.value("LPF");
    s.velocity = v.value("VEL");
    s.acquisition = v.value("AQM");
    s.wantedHigh = num("HFW", &o); ok &= o;
    s.wantedLow = num("LFW", &o); ok &= o;
    s.phaseResolution = num("PHR", &o); ok &= o;
    ok &= toInt("CHN", &s.channel);
    if (v.value("SOT") == "1") {
        s.minutes = num("MIN", &o);
        ok &= o;
    } else {
        ok &= toInt("NSS", &s.scans);
    }
    *preview = v.value("WRK") == "3";
    *sample = v.value("DDM") == "1";
    s.liveView = *sample;
    s.repeat = std::max(1, *repLeft);
    *out = s;
    return ok;
}

bool checkRequest(const QString& pq, QString* why, bool operatorAbort, M model) {
    if (model == M::Alfie) return alfie::checkRequest(pq, why, operatorAbort);
    static const QSet<QString> exact = {
        "/opuslinks.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm", "/stat.htm", "/cmd.htm?WRK=8&UNI=ITC%3d1",
        "/cmd.htm?WRK=8&BRK=2"};   // Stop
    static const QSet<QString> harryOnly = {
        "/cmd.htm?WRK=8&ABP=-1",   // leaving Check Signal (the vendor software 6.5)
        "/cmd.htm?WRK=8&UNI=VAC%3d1", "/cmd.htm?WRK=8&UNI=VAC%3d2", "/cmd.htm?WRK=8&UNI=VAC%3d4", "/cmd.htm?WRK=8&UNI=VAC%3d5"};
    if (exact.contains(pq)) return true;
    if (model == M::Harry && harryOnly.contains(pq)) return true;
    // Selene: the microscope's switches and reads (the vendor software's direct commands, VM 2026-12-09)
    if (model == M::Selene)
        for (const char* w : {"ir", "vis", "refl", "trans", "panel", "light"})
            if (pq == microscopeRequest(w)) return true;
    // Abort: the bench's answer to it crashed the vendor software on Harry; only when the operator asks for it explicitly
    if (pq == "/cmd.htm?WRK=8&BRK=1")
        return operatorAbort || fail(why, "Abort (BRK=1) only on the operator's explicit Abort");
    static const QRegularExpression cfg("^/cfg\\.htm\\?UTC=\\d{9,11}&TIZ=-?\\d{1,5}&DAL=0&IAM=DCG9YQ4J$"),
        file("^/[wda]\\d{1,9}\\.0$");
    if (cfg.match(pq).hasMatch() || file.match(pq).hasMatch()) return true;
    ScanSettings s;
    bool sample = false, preview = false;
    int rep = 1;
    if (parseMeasureRequest(pq, &s, &sample, &rep, &preview)) {
        if (preview) {   // Check Signal: its own fixed values, the experiment's optics (Harry only: not seen on Selene)
            if (model != M::Harry) return fail(why, "check signal: Harry only");
            ScanSettings opt;   // the fixed values are checked by the exact comparison below
            opt.source = s.source; opt.lowPass = s.lowPass; opt.highPass = s.highPass; opt.beamsplitter = s.beamsplitter;
            opt.apertureUm = s.apertureUm; opt.detector = s.detector; opt.velocity = s.velocity;
            opt.phaseResolution = s.phaseResolution; opt.preampBackground = s.preampSample; opt.filter = s.filter;
            if (!validate(opt, why)) return false;
            if (pq != checkSignalRequest(opt)) return fail(why, "not the allowed check-signal request");
            return true;
        }
        if (!validate(s, why, model)) return false;
        if (rep < 1 || rep > s.repeat) return fail(why, "REP: 1 to 100");
        if (pq != measureRequest(s, sample, rep, -1, model)) return fail(why, "not the allowed measure request");
        return true;
    }
    return fail(why, "not on the list of allowed requests");
}

QMap<QString, QString> parseStatus(const QByteArray& html, bool anyForm) {
    if (anyForm) return alfie::values(html);
    QMap<QString, QString> m;
    static const QRegularExpression td("ID=([A-Z0-9]+)>([^<]*)<");
    auto it = td.globalMatch(QString::fromLatin1(html));
    while (it.hasNext()) {
        const auto x = it.next();
        m[x.captured(1)] = x.captured(2).trimmed();
    }
    return m;
}

QString instrumentName(const QByteArray& page) {
    static const QRegularExpression re("([A-Z][A-Z0-9 ]*? SN_\\w+)");   // "<model> SN_<serial>"
    return re.match(QString::fromLatin1(page)).captured(1).trimmed();
}

}  // namespace harry

QJsonObject BenchStatus::toJson() const {
    auto num = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
    return {{"state", state}, {"scan", scan}, {"rest_scans", restScans}, {"rest_time_s", restTime},
            {"result_file", resultFile}, {"error_counter", error}, {"pressure_bench_hpa", num(pressureBench)},
            {"pressure_sample_hpa", num(pressureSample)}, {"vacuum_bench", vacuumText(vacuumBench)},
            {"vacuum_sample", vacuumText(vacuumSample)}, {"flaps_open", flaps == 1}};
}

QString vacuumText(int c) {
    if (c < 0) return QStringLiteral("unknown");
    const int low = c & 0xff;
    if (c & 0x100) return low == 1 ? QStringLiteral("venting") : QStringLiteral("evacuating");
    return low == 1 ? QStringLiteral("vented") : low == 2 ? QStringLiteral("evacuated") : QString::number(c);
}

// ======================================================================= driver

bool HarryDriver::req(const QString& pq, QByteArray* body, QString* error, int timeoutMs, QString* type) {
    QString why;
    if (!harry::checkRequest(pq, &why, false, m_model)) return fail(error, "refused (" + why + "): " + pq);
    QString t;
    if (m_model != BenchModel::Alfie) return m_io->get(pq, body, type ? type : &t, timeoutMs, error);
    // After a failed request the cable may lead to another bench (they share an address): nothing goes out before this one
    // has said again who it is. A cable can also be moved between two requests: after a pause, too, before a command or a
    // file is asked for
    const bool matters = pq.startsWith("/cmd.htm") || pq.startsWith("/cfg.htm?") || pq.endsWith(".0");
    if (m_sinceAnswer.isValid() && m_sinceAnswer.elapsed() > 2500) m_paused = true;   // (reading a page does not end it)
    if (matters && m_paused) m_doubt = true;
    if (pq != "/opuslinks.htm" && !sameBench(error)) return false;
    if (!m_deadline.isForever()) {
        if (m_deadline.hasExpired()) return fail(error, "no time left for " + pq);
        timeoutMs = int(std::min<qint64>(timeoutMs, std::max<qint64>(1, m_deadline.remainingTime())));
    }
    if (m_io->get(pq, body, type ? type : &t, timeoutMs, error)) {
        m_sinceAnswer.start();
        return true;
    }
    m_doubt = true;
    return false;
}

bool HarryDriver::sameBench(QString* error) {
    if (!m_doubt || m_heading.isEmpty()) return true;
    QByteArray b;
    QString model, serial;
    if (!req("/opuslinks.htm", &b, error, 5000)) return false;
    m_otherBench = !alfie::identity(b, &model, &serial) || model + " " + serial != m_heading;
    if (m_otherBench) return fail(error, "this address does not answer as the expected spectrometer");
    m_doubt = m_paused = false;
    return true;
}

// One line for each bench with such a run: "1" (a measurement) or "2" (Check signal), then its model and serial number
bool HarryDriver::remember(Unfinished u) {
    m_unfinished = u;
    if (m_memory.isEmpty()) return true;
    QStringList lines;
    QFile f(m_memory);
    if (f.open(QIODevice::ReadOnly)) lines = QString::fromUtf8(f.readAll()).split('\n', Qt::SkipEmptyParts);
    f.close();
    lines.removeIf([&](const QString& l) { return l.mid(2) == m_heading; });
    if (u != None) lines << QString::number(int(u)) + " " + m_heading;
    if (lines.isEmpty()) {
        if (!f.exists() || f.remove()) return true;
        m_io->note("not removed: " + m_memory);
        return false;
    }
    const QByteArray all = (lines.join('\n') + "\n").toUtf8();
    QSaveFile w(m_memory);   // the old file stays if the new one cannot be written
    if (w.open(QIODevice::WriteOnly) && w.write(all) == all.size() && w.commit()) return true;
    m_io->note("not written: " + m_memory);
    return false;
}

bool HarryDriver::recover(QString* error) {
    if (m_unfinished == None) return true;
    Cleanup time(this, m_io->isSimulated() ? 4000 : 25000);
    QString e;
    QByteArray b;
    const bool good = settle(0, true, false, &e) && (m_unfinished != Checking || req(alfie::checkSignalEnd(), &b, &e, 5000));
    if (!good) return fail(error, "an earlier measurement could not be ended on the spectrometer: " + e);
    remember(None);
    m_notice = "An earlier measurement had not been ended on the spectrometer. It was stopped and its files cleared.";
    m_io->note(m_notice);
    return true;
}

// Reading only: the pages, no command and nothing that sets the bench's clock (that comes before the first measurement)
bool HarryDriver::connectAlfie(QJsonObject* id, QString* error) {
    m_registered = false;
    m_pages.clear();
    auto page = [&](const char* name, QByteArray* b) {
        if (!req(QStringLiteral("/") + name, b, error)) return false;
        m_pages[name] = *b;
        return true;
    };
    QByteArray b, msg, diag;
    if (!page("opuslinks.htm", &b)) return false;
    QString model, serial, why;
    if (!alfie::identity(b, &model, &serial) || (!m_heading.isEmpty() && model + " " + serial != m_heading))   // (after a lost link: the same one)
        return fail(error, "this address does not answer as the expected spectrometer");
    (*id)["instrument"] = model;
    (*id)["serial"] = serial;
    if (!page("cfg.htm", &b)) return false;
    if (!alfie::knownBench(b, &why)) return fail(error, "not the expected spectrometer: " + why);
    const auto v = alfie::values(b);
    m_choices = harry::choicesFrom(v);
    (*id)["bench_lists"] = int(m_choices.size());
    m_listed = v;
    m_heading = model + " " + serial;
    m_doubt = m_paused = m_otherBench = false;
    if (QFile f(m_memory); !m_memory.isEmpty() && f.open(QIODevice::ReadOnly))
        for (const QString& l : QString::fromUtf8(f.readAll()).split('\n'))
            if (l.mid(2) == m_heading) m_unfinished = l.startsWith('2') ? Checking : Measuring;
    m_film = v["OPF"].contains(QRegularExpression("\\*!1=[^@]*polystyrene", QRegularExpression::CaseInsensitiveOption));
    if (v.contains("KLWN")) (*id)["laser_wavenumber"] = v["KLWN"].toDouble();
    if (v["OPAC"] == "Yes" && v.contains("MSTR") && v["MSTR"] != "Yes")
        return fail(error, "another computer is using the spectrometer. Close its program first");
    if (!recover(error)) return false;   // (the only case in which connecting does more than read)
    if (!page("msg.htm", &msg) || !page("opt_comp.htm", &b) || !page("diag.htm", &diag)) return false;
    keepHealth(msg, diag);
    QStringList texts;
    for (const QJsonValue& m : harry::parseMessages(msg)) texts << m.toObject()["text"].toString();
    (*id)["message"] = texts.join("; ").left(300);
    (*id)["diagnostics"] = harry::parseDiagnostics(diag);
    return true;
}

bool HarryDriver::connectBench(QJsonObject* id, QString* error) {
    if (m_model == BenchModel::Alfie) return connectAlfie(id, error);
    QByteArray b;
    if (!req("/opuslinks.htm", &b, error)) return false;
    const QString name = harry::instrumentName(b);
    if (name.isEmpty()) return fail(error, "this address does not answer as the expected spectrometer");
    (*id)["instrument"] = name.section(" SN_", 0, 0);
    (*id)["serial"] = name.section(" SN_", 1);
    const QDateTime now = QDateTime::currentDateTime();
    if (!req(QStringLiteral("/cfg.htm?UTC=%1&TIZ=%2&DAL=0&IAM=DCG9YQ4J").arg(now.toSecsSinceEpoch()).arg(now.offsetFromUtc()), &b, error)) return false;
    // the lists the vendor software fills its dropdowns from
    m_choices = harry::parseChoices(b);
    (*id)["bench_lists"] = int(m_choices.size());
    if (!req("/msg.htm", &b, error)) return false;
    {   // the bench's message log can be long (one line per request it refused): keep the start
        QString msg = QString::fromLatin1(b).remove(QRegularExpression("<[^>]*>")).simplified().section("Messages", 1).trimmed();
        if (msg.size() > 300) msg = msg.left(300) + " ...";
        (*id)["message"] = msg;
    }
    const QByteArray msgPage = b;
    if (!req("/opt_comp.htm", &b, error)) return false;
    if (!req("/diag.htm", &b, error)) return false;
    keepHealth(msgPage, b);
    // the diagnostics page: each checked function and OK / not OK
    // On Harry each name is a link inside its cell: <TD ID=DIAG_SCN><A HREF="/diag_scan.htm">\nScanner</A></TD>
    QJsonObject diag = harry::parseDiagnostics(b);
    (*id)["diagnostics"] = diag;
    if (!req("/cmd.htm?WRK=8&UNI=ITC%3d1", &b, error)) return false;
    return true;
}

void HarryDriver::keepHealth(const QByteArray& msg, const QByteArray& diag) {
    QMutexLocker l(&m_healthMx);
    m_health = {{"diag", harry::parseDiagnosticRows(diag)}, {"messages", harry::parseMessages(msg)},
                {"checked", QDateTime::currentDateTime().toString(Qt::ISODate)}};
}

QJsonObject HarryDriver::healthReport() const {
    QMutexLocker l(&m_healthMx);
    return m_health;
}

// the message and diagnostics pages again (both seen in the connect; the diagnostics page's own Refresh reloads it)
bool HarryDriver::checkHealth(QString* error) {
    QByteArray msg, diag;
    if (!req("/msg.htm", &msg, error) || !req("/diag.htm", &diag, error)) return false;
    keepHealth(msg, diag);
    return true;
}

bool HarryDriver::status(BenchStatus* st, QString* error) {
    QByteArray b;
    if (!req("/stat.htm", &b, error, 5000)) return false;
    const auto m = harry::parseStatus(b, m_model == BenchModel::Alfie);
    if (!m.contains("MSTCO")) return fail(error, "unexpected status page");
    auto num = [&](const char* k, double def = NAN) {
        bool ok = false;
        const double v = m.value(k).toDouble(&ok);
        return ok ? v : def;
    };
    st->state = m.value("MSTCO");
    st->scan = int(num("SCAN", 0));
    st->restScans = int(num("SRSC", 0));
    st->restTime = num("SRTI", 0);
    st->resultFile = m.value("DAFI");
    st->intermediateFile = m.value("IMDAFI");
    st->resultFiles = m_model == BenchModel::Alfie ? alfie::resultNames(b) : QStringList();
    st->error = int(num("NERR", 0));
    st->pressureBench = num("PRESIC");
    st->pressureSample = num("PRESSM");
    st->vacuumBench = int(num("STPRESIC", -1));
    st->vacuumSample = int(num("STPRESSM", -1));
    st->flaps = int(num("STFLAPS", -1));
    return true;
}

bool HarryDriver::stopScan(QString* error) {
    QByteArray b;
    return req("/cmd.htm?WRK=8&BRK=2", &b, error);
}

bool HarryDriver::abortScan(QString* error) {
    QString why;
    const QString pq = "/cmd.htm?WRK=8&BRK=1";
    if (!harry::checkRequest(pq, &why, true, m_model)) return fail(error, why);
    if (m_model == BenchModel::Alfie) {   // (as in req())
        if (m_paused || (m_sinceAnswer.isValid() && m_sinceAnswer.elapsed() > 2500)) m_doubt = true;
        if (!sameBench(error)) return false;
    }
    QByteArray b;
    QString t;
    if (m_io->get(pq, &b, &t, 8000, error)) return true;
    m_doubt = true;
    return false;   // the bench answers with its menu page (seen); not retried
}

bool HarryDriver::microscope(const QString& what, QString* answer, QString* error) {
    if (m_model != BenchModel::Selene) return fail(error, "no microscope on this bench");
    const QString pq = harry::microscopeRequest(what);
    if (pq.isEmpty()) return fail(error, "microscope: ir, vis, refl, trans, panel or light");
    QByteArray b;
    if (!req(pq, &b, error)) return false;
    // the vendor software looks for "STA 00 ANS MSR" and then 8 characters 0/1 (most significant bit first)
    static const QRegularExpression ans("STA\\s+00\\s+ANS\\s+MSR\\s*([01]{8})");
    const auto mm = ans.match(QString::fromLatin1(b));
    *answer = mm.hasMatch() ? mm.captured(1) : QString::fromLatin1(b).remove(QRegularExpression("<[^>]*>")).simplified().left(200);
    return true;
}

// Not in the allowlist on purpose: only the administrator's command line sends it (Session checks the administrator)
bool HarryDriver::directCommand(const QString& command, QString* answer, QString* error) {
    const QString pq = harry::directRequest(command);
    if (pq.isEmpty()) return fail(error, "a command is one name with an optional value, e.g. MSR56=4");
    QByteArray b;
    QString t;
    if (!m_io->get(pq, &b, &t, 8000, error)) return false;   // not retried: a command may act on the bench
    QString text = QString::fromLatin1(b);
    text.remove(QRegularExpression("<head\\b.*?</head>", QRegularExpression::CaseInsensitiveOption |
                                                          QRegularExpression::DotMatchesEverythingOption));
    text.replace(QRegularExpression("<(br|/p|/tr|/td|/div|/h\\d|/title)[^>]*>", QRegularExpression::CaseInsensitiveOption), "\n");
    text.remove(QRegularExpression("<[^>]*>"));
    QStringList lines;
    for (const QString& l : text.split('\n')) if (!l.simplified().isEmpty()) lines << l.simplified();
    if (answer) *answer = lines.join('\n').left(2000);
    return true;
}

bool HarryDriver::vacuum(int code, QString* error) {
    if (code != 1 && code != 2 && code != 4 && code != 5) return fail(error, "vacuum code 1, 2, 4 or 5");
    QByteArray b;
    return req(QStringLiteral("/cmd.htm?WRK=8&UNI=VAC%3d%1").arg(code), &b, error);
}

// the interferogram of a file from the bench: w/a files block 0x0807; progress files (d) block 0x500807 between a
// 32-byte header and a 152-byte trailer whose first int32 is the scans so far
static bool interferogram(const SpecFile& f, QVector<float>* ifg, int* scansSoFar, QString* error) {
    if (const QVector<float>* d = f.data(specfile::kSampleIfg)) {
        *ifg = *d;
        return true;
    }
    const QVector<float>* p = f.data(0x500807);
    const int npt = f.param("NPT", 0x500817).toInt();
    if (!p || npt <= 0 || p->size() < 8 + npt + 38) return fail(error, "the file has no interferogram");
    *ifg = p->mid(8, npt);
    if (scansSoFar) {
        qint32 n;
        std::memcpy(&n, p->constData() + 8 + npt, 4);
        *scansSoFar = n;
    }
    return true;
}

static bool fileToSingleChannel(const QByteArray& file, const ScanSettings& s, bool preview, Spectrum* sc, SpecFile* f,
                                int* scansSoFar, QString* error, const FtOptions& ft = {}, BenchModel model = BenchModel::Harry) {
    if (!parseSpecFile(file, f, error)) return false;
    QVector<float> ifg;
    if (!interferogram(*f, &ifg, scansSoFar, error)) return false;
    FtParams p;
    if (model == BenchModel::Alfie) {   // its own laser (a diode laser): never another bench's value
        const double lwn = f->param("LWN").toDouble();
        if (!(lwn >= 10000 && lwn <= 15000))   // (also not a number)
            return fail(error, QStringLiteral("the result file gives no usable laser wavenumber (%1)").arg(lwn));
        // the point spacing: half a laser fringe, as in every file saved from the bench (its highest wavenumber is the laser's)
        const QVariant hfl = f->param("HFL");
        if (hfl.isValid() && !(std::abs(hfl.toDouble() - lwn) < 1))
            return fail(error, QStringLiteral("the result file has another point spacing than expected (up to %1 cm-1, laser %2)")
                                   .arg(hfl.toDouble()).arg(lwn));
    }
    p.laserWavenumber = f->param("LWN").toDouble() > 0 ? f->param("LWN").toDouble() : p.laserWavenumber;
    const QVariant csf = f->param("CSF", specfile::kSampleIfgParams).isValid() ? f->param("CSF", specfile::kSampleIfgParams)
                                                                           : f->param("CSF", 0x500817);
    p.csf = csf.toDouble() > 0 ? csf.toDouble() : 1.0;
    // forward-backward modes hold two sweeps; previews (a files) one (seen)
    p.sweeps = preview ? 1 : sweepCount(*f, ifg.size());
    if (f->param("PHR").toDouble() > 0) p.phaseResolution = f->param("PHR").toDouble();
    p.low = s.low;
    p.high = s.high;
    p.zeroFill = ft.zeroFill;
    p.apodization = ft.apodization;
    p.mertzDoubleSided = ft.phase == QLatin1String("mertz");
    return singleChannel(ifg, p, sc, error);
}

bool harry::singleChannelFromFile(const QByteArray& file, double low, double high, const FtOptions& ft, Spectrum* sc,
                                  QString* error) {
    ScanSettings s;
    s.low = low;
    s.high = high;
    SpecFile f;
    return fileToSingleChannel(file, s, false, sc, &f, nullptr, error, ft);
}

bool HarryDriver::measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                           QByteArray* file, Spectrum* sc, QString* error) {
    if (m_model != BenchModel::Alfie) return measureRun(s, run, progress, stop, file, sc, error);
    BenchStatus before;
    QString e;
    if (!alfie::fitsLists(harry::measureRequest(s, run.sample, run.repLeft, run.del, m_model), m_listed, &e)) return fail(error, e);
    if (!readyAlfie(run, stop, &before, error)) return false;
    if (!measureScans(s, run, progress, stop, file, sc, &e)) {
        if (e != "stopped" && e != "aborted" && !e.contains("no answer from") && !e.contains("no HTTP answer"))
            explainFailure(before.error, &e);
        return fail(error, e);
    }
    BenchStatus after;   // new messages during a run that worked: the health shows them
    if (status(&after, &e) && after.error != before.error) checkHealth(&e);
    return true;
}

// Before every run: still the bench that was connected (Harry has the same address: a cable may have been moved), idle,
// and told once who measures. Nothing is sent after the operator's Stop or Abort.
bool HarryDriver::readyAlfie(const Run& run, const std::atomic_bool& stop, BenchStatus* before, QString* error) {
    auto ended = [&] {
        if (run.abort && *run.abort) return !fail(error, "aborted");
        return stop && !fail(error, "stopped");
    };
    QByteArray b;
    QString model, serial;
    if (ended() || !req("/opuslinks.htm", &b, error)) return false;
    m_pages["opuslinks.htm"] = b;
    if (!alfie::identity(b, &model, &serial) || model + " " + serial != m_heading)
        return fail(error, "this is not the spectrometer that was connected: disconnect and connect again");
    m_doubt = m_paused = false;
    if (m_unfinished != None) {   // the last run was not brought to rest: it would never become idle by itself
        if (!req("/cfg.htm", &b, error)) return false;   // but never while another computer is at work there now
        const auto owner = alfie::values(b);
        if (owner["OPAC"] == "Yes" && owner["MSTR"] != "Yes")
            return fail(error, "another computer is using the spectrometer. Close its program first");
        if (!recover(error)) return false;
    }
    QElapsedTimer t;
    t.start();
    while (true) {   // (it may need a moment after the last run)
        if (!status(before, error)) return false;
        if (before->state == "IDL") break;
        if (t.elapsed() > 10000 && req("/stat.htm", &b, error)) m_pages["stat.htm"] = b;
        if (t.elapsed() > 10000) return fail(error, "the spectrometer is busy (" + before->state + "); wait or press Stop");
        QThread::msleep(m_io->isSimulated() ? 40 : 700);
        if (ended()) return false;
    }
    if (ended()) return false;
    if (m_registered) return true;
    // not while its own computer is at work
    if (!req("/cfg.htm", &b, error)) return false;
    m_pages["cfg.htm"] = b;
    const auto owner = alfie::values(b);
    if (owner["OPAC"] == "Yes" && owner["MSTR"] != "Yes")
        return fail(error, "another computer is using the spectrometer. Close its program first");
    if (ended()) return false;
    // the clock and this program's name, as the original software gives them to Harry on connect
    const QDateTime now = QDateTime::currentDateTime();
    if (!req(alfie::registerRequest(now.toSecsSinceEpoch(), now.offsetFromUtc()), &b, error)) return false;
    m_pages["cfg.htm"] = b;
    QString master = alfie::values(b).value("MSTR");
    if (master.isEmpty()) {   // not the page expected: ask for it plainly
        if (!req("/cfg.htm", &b, error)) return false;
        m_pages["cfg.htm"] = b;
        master = alfie::values(b).value("MSTR");
    }
    if (master != "Yes")
        return fail(error, master.isEmpty() ? "the spectrometer does not say which computer it belongs to"
                                            : "another computer holds the spectrometer. Close its program and connect again");
    m_registered = true;
    return !ended();
}

// What the bench says after a run that failed: its status, message and result pages, kept whole (Session saves them),
// and its newest messages in the error. Pages only.
void HarryDriver::explainFailure(int errorsBefore, QString* error) {
    QString e;
    for (const char* name : {"stat.htm", "msg.htm", "datafile.htm"}) {
        QByteArray b;
        if (!req(QStringLiteral("/") + name, &b, &e)) {
            m_pages.remove(name);   // never an older page as if it were this failure's
            m_io->note(QStringLiteral("%1 not read: %2").arg(name, e));
            continue;
        }
        m_pages[name] = b;
    }
    bool ok = false;
    const int errors = harry::parseStatus(m_pages.value("stat.htm"), true).value("NERR").toInt(&ok);
    if (!ok || errors == errorsBefore) return;
    const QJsonArray msgs = harry::parseMessages(m_pages.value("msg.htm"), 1000);
    if (!msgs.isEmpty()) *error += ". The spectrometer's last message: " + msgs.last().toObject()["text"].toString();
}

constexpr int kFetchMs = 12000;   // a scan file takes 0.1 to 0.3 s
static QString laserOff(double measured, double nominal);

// Alfie: one file for every sweep (alfiescan.h). As its original software does it (recorded 2026-12-23): ask for twice the
// scans, fetch each file as it comes (five places: when they are full the bench waits), Stop after the last one wanted, then
// fetch the small file with the settings, which the bench lists only now. Nothing is left on the bench.
bool HarryDriver::measureScans(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                               QByteArray* file, Spectrum* sc, QString* error) {
    const bool sim = m_io->isSimulated();
    m_scans.clear();
    BenchStatus st;
    QByteArray b;
    QString e;
    if (!clearPlaces(error)) return false;
    if (run.abort && *run.abort) return fail(error, "aborted");
    if (stop) return fail(error, "stopped");
    // the bench to rest after a run that cannot go on, its scans kept for the report
    auto rest = [&](QString* why) {
        QString left;
        if (settle(0, true, true, &left)) remember(None);
        else *why += ". " + left;
    };
    std::optional<Cleanup> cleaning;   // from the Stop on
    const int cleanMs = sim ? 8000 : 60000;
    if (!remember(Measuring)) {
        m_unfinished = None;
        return fail(error, "the data folder cannot be written: " + m_memory);
    }
    QSet<QString> seen, lost;   // lost: scans of this measurement whose transfer failed
    if (!req(harry::measureRequest(s, run.sample, run.repLeft, run.del, m_model), &b, error)) {
        cleaning.emplace(this, cleanMs);
        rest(error);   // it may have been accepted, and only the answer lost
        keepScans();
        return false;
    }
    m_pages["cmd.htm"] = b;   // (it does not say whether the request was accepted: whether it starts decides)

    alfie::ScanSum sum(s.resolution);
    SpecFile settings;
    bool haveSettings = false, started = false, stopSent = false, stoppedEarly = false;
    QString failure, unusable, firstScan;
    QSet<int> numbers;
    bool saturated = false;
    QMap<QString, int> tries;
    QElapsedTimer t;
    t.start();
    const qint64 quiet = sim ? 400 : 3000, scanMs = qint64(1000 * s.estimateSeconds() / std::max(1, s.minutes > 0 ? 1 : s.scans));
    qint64 last = 0, stoppedAt = 0, firstAt = -1, newestAt = 0, idleSince = -1;   // last: when something new came
    int badStatus = 0, highest = -1;
    double sweepSeconds = 0, clock = 0;   // clock: from the first to the last sweep, by the bench's own times
    QTime firstTime, lastTime;
    int lowest = 1 << 30;
    QSet<QString> finished;   // listed when the bench was told to stop: they count
    auto sendStop = [&] {   // BRK=2, once (again when it did not get through)
        if (stopSent) return true;
        cleaning.emplace(this, cleanMs);
        stopSent = true;
        stoppedAt = last = t.elapsed();
        return stopScan(&e) || stopScan(&e) || stopScan(&e);
    };
    auto stopEarly = [&] {   // the operator's Stop: what the bench has finished by now counts, so ask once more
        stoppedEarly = true;
        BenchStatus latest;
        if (status(&latest, &e))
            for (const QString& n : latest.resultFiles) finished << n;
        return sendStop();
    };
    auto giveUp = [&](const QString& why) {
        if (failure.isEmpty()) failure = why;
        if (!sendStop()) failure += ". Stop did not reach the spectrometer (" + e + "): it may still be measuring";
    };
    auto aborted = [&] {   // the operator's Abort: BRK=1, nothing kept
        if (!(run.abort && *run.abort)) return false;
        m_scans.clear();
        if (!cleaning) cleaning.emplace(this, cleanMs);
        const bool sent = abortScan(&e);
        // sweeps already done are listed still. No answer to the Abort: it may have arrived or not, so Stop if it still runs
        QString left;
        if (settle(sent ? -1 : 0, true, false, &left)) {
            remember(None);
            return !fail(error, "aborted");
        }
        return !fail(error, (sent ? QStringLiteral("aborted, but not at rest. ") : "Abort was not answered (" + e + "). ") + left);
    };
    auto complete = [&] { return s.minutes > 0 ? !stoppedEarly && firstAt >= 0 && t.elapsed() - firstAt >= s.minutes * 60000 : numbers.size() >= s.scans; };
    auto wanted = [&](const QString& n) { return failure.isEmpty() && !complete() && (!stopSent || finished.contains(n)); };
    while (true) {
        QThread::msleep(sim ? 10 : 200);
        if (aborted()) return false;
        if (!status(&st, &e)) {
            if (++badStatus < 3) continue;
            if (!cleaning) cleaning.emplace(this, cleanMs);
            rest(&e);
            keepScans();
            return fail(error, e);
        }
        badStatus = 0;
        if (st.state != "IDL") started = true;
        bool news = false;
        if (!stopSent) finished = QSet<QString>(st.resultFiles.begin(), st.resultFiles.end());
        for (const QString& n : st.resultFiles) {
            if (seen.contains(n)) continue;
            started = news = true;
            last = t.elapsed();
            if (aborted()) return false;
            if (stop && !stopSent && !complete() && !stopEarly()) giveUp("stop: " + e);
            QByteArray f;
            if (!req("/" + n, &f, &e, kFetchMs)) {
                if (wanted(n)) lost << n;
                if (++tries[n] < 3) continue;
                seen << n;
                giveUp(n + " could not be fetched: " + e);
                continue;
            }
            seen << n;
            lost.remove(n);
            if (m_scans.size() < 300 || !alfie::isScan(f)) m_scans[n] = f;   // (0.17 MB each at 4 cm-1)
            else if (numbers.size() == 300) m_io->note("the raw scans after the first 300 are averaged, not kept");
            if (!alfie::isScan(f)) {
                SpecFile p;
                if (parseSpecFile(f, &p, &e) && p.param("LWN").isValid()) {
                    settings = p;
                    haveSettings = true;
                } else m_io->note(n + ": neither a scan nor the settings");
                continue;
            }
            if (!wanted(n)) {
                m_io->note(n + " fetched and not used: more scans than asked for");
                continue;
            }
            alfie::RawScan scan;
            if (!alfie::readScan(f, &scan, &e)) {
                giveUp(n + ": " + e);
                continue;
            }
            if (numbers.contains(scan.number)) {
                giveUp(n + QStringLiteral(": scan %1 came twice").arg(scan.number + 1));
                continue;
            }
            saturated = saturated || scan.saturated;
            numbers << scan.number;
            highest = std::max(highest, scan.number);
            if (scan.rate > 0) sweepSeconds = scan.signal.size() / scan.rate;
            newestAt = t.elapsed();
            if (const QTime at = QTime::fromString(scan.time.left(12), "HH:mm:ss.zzz"); at.isValid()) {
                if (scan.number < lowest) lowest = scan.number, firstTime = at;   // (one fetched again may come later)
                if (scan.number == highest) lastTime = at;
                const double d = firstTime.msecsTo(lastTime.isValid() ? lastTime : at) / 1000.0;
                clock = d < -43200 ? d + 86400 : d;
            }
            if (firstAt < 0) firstAt = t.elapsed(), firstScan = n;
            if (!sum.add(scan, &e)) {
                unusable = n + ": " + e;
                m_io->note("scan left out, " + unusable);
            }
            if (complete() && !sendStop()) giveUp("stop: " + e);   // the last one wanted: at once
            if (progress) progress(int(numbers.size()), s.minutes > 0 ? int(numbers.size()) + st.restScans : s.scans, st);
        }
        if (!news && progress) progress(int(numbers.size()), s.minutes > 0 ? int(numbers.size()) + st.restScans : s.scans, st);
        if (stop && !stopSent && !stopEarly()) giveUp("stop: " + e);
        if (!stopSent && complete() && !sendStop()) giveUp("stop: " + e);
        // the end: idle and nothing new; at once when the settings are here
        if (st.state != "IDL" || news) idleSince = -1;
        else if (idleSince < 0) idleSince = t.elapsed();
        const qint64 now = t.elapsed();
        if (idleSince >= 0 && now - idleSince >= (haveSettings ? quiet / 3 : started ? 2 * quiet : 4 * quiet)) break;
        if (stopSent && (now - std::max(stoppedAt, last) > (sim ? 5000 : 15000) || now - stoppedAt > 40000)) {
            const QString busy = "the spectrometer has not stopped (" + st.state + ")";
            failure = failure.isEmpty() ? busy : failure + "; " + busy;
            break;
        }
        // it waits for its source, detector and temperature before the first scan; then one comes every second or so
        const qint64 patience = sim ? 4000 : numbers.isEmpty() ? 90000 + 1000 * qint64(s.delayDevice + s.delayMeasure + s.repeatDelay) + 3 * scanMs
                                                                : 15000 + 3 * scanMs;
        if (!stopSent && now - last > patience)
            giveUp(QStringLiteral("no result in time (state %1, %2 of %3 scans)").arg(st.state).arg(numbers.size()).arg(s.scans));
    }
    const int n = sum.scans();
    if (st.state == "IDL" && st.resultFiles.isEmpty()) remember(None);
    if (failure.isEmpty() && stoppedEarly && numbers.isEmpty()) {
        m_scans.clear();
        if (m_unfinished == None || settle(0, true, false, &e)) {
            remember(None);
            return fail(error, "stopped");
        }
        return fail(error, e);
    }
    if (failure.isEmpty()) {
        if (!started) failure = "the spectrometer did not start the measurement";
        else if (numbers.isEmpty()) failure = "the measurement ran, but the spectrometer's status page names no result file";
        else if (n == 0 || n < 0.75 * numbers.size())
            failure = QStringLiteral("%1 of %2 scans could not be used (%3)").arg(numbers.size() - n).arg(numbers.size()).arg(unusable);
    }
    if (failure.isEmpty()) {
        if (!haveSettings) {   // the laser from the bench's own configuration page, or no result
            const double laser = alfie::storedLaser(m_listed.value("+_ITC"));
            m_io->note(QStringLiteral("no file with the settings came; laser wavenumber from the configuration page: %1").arg(laser, 0, 'f', 6));
            SpecBlock ins, acq;
            ins.type = specfile::kInstrument;
            acq.type = specfile::kAcquisition;
            ins.isParams = acq.isParams = true;
            if (laser > 0) ins.params["LWN"] = laser;
            acq.params["RES"] = s.resolution;
            settings.blocks = {ins, acq};
        }
        const double lwn = settings.param("LWN").toDouble();
        const QVariant res = settings.param("RES", specfile::kAcquisition);
        if (!(lwn >= 10000 && lwn <= 15000)) failure = QStringLiteral("the spectrometer gives no usable laser wavenumber (%1)").arg(lwn);
        else if (res.isValid() && std::abs(res.toDouble() - s.resolution) > 0.01 * s.resolution)
            failure = QStringLiteral("the result is not from this measurement (resolution %1 cm-1)").arg(res.toDouble());
        else if (!sum.fits(lwn)) failure = laserOff(sum.laser(), lwn);
    }
    SpecFile f;
    if (failure.isEmpty()) {
        *file = writeSpecFile(sum.file(settings));
        if (!fileToSingleChannel(*file, s, false, sc, &f, nullptr, &e, run.ft, m_model)) failure = e;
    }
    if (!failure.isEmpty()) {
        if (m_unfinished != None) {
            if (!cleaning) cleaning.emplace(this, cleanMs);
            rest(&failure);
        }
        keepScans();
        return fail(error, failure);
    }
    if (m_unfinished != None && settle(0, true, false, &e)) remember(None);   // (else: before the next run)
    sc->meta["result_file"] = firstScan;
    sc->meta["resolution"] = s.resolution;
    sc->meta["scans"] = n;
    // what the operator should know of this result: with the spectrum, in its table and in the window
    QStringList notes;
    sc->meta["half_length"] = sum.side();
    if (sum.laser() > 0) sc->meta["laser_measured"] = sum.laser();
    else notes << QStringLiteral("laser not measured: wavenumbers from its nominal value, may be 0.04 % off");
    // sweeps the bench numbered and that never came; a last one shows only by its failed transfer
    int missing = highest + 1 - int(numbers.size());
    if (haveSettings && missing == 0 && !lost.isEmpty()) missing = 1;
    if (missing > 0) {
        sc->meta["scans_missing"] = missing;
        notes << QStringLiteral("%1 %2 lost on the way from the spectrometer").arg(missing).arg(missing == 1 ? "scan" : "scans");
    }
    if (n < numbers.size()) sc->meta["scans_left_out"] = int(numbers.size()) - n;
    if (s.minutes > 0) {   // the time really measured: by the times of the sweeps (else by the clock here), or by their count
        const double between = firstTime.isValid() ? clock : (newestAt - firstAt) / 1000.0;
        const double real = std::max(between + sweepSeconds, (highest + 1) * sweepSeconds) / 60;
        const bool early = real < 0.9 * s.minutes - 2 * sweepSeconds / 60;
        sc->meta["minutes"] = std::round(real * 100) / 100;
        sc->meta["minutes_asked"] = s.minutes;
        if (early && !stoppedEarly) {
            sc->meta["ended_early"] = true;
        }
    }
    if (!stoppedEarly && s.minutes <= 0 && numbers.size() < s.scans) sc->meta["ended_early"] = true;   // kept, and said
    if (saturated) notes.prepend("Detector saturated. Reduce the signal.");
    if (!notes.isEmpty()) sc->meta["note"] = notes.join("; ");
    if (stoppedEarly) sc->meta["stopped_early"] = true;
    for (const char* k : {"SRC", "BMS", "DTC", "VEL", "INS", "SRN"})
        if (f.param(k).isValid()) sc->meta[QString::fromLatin1(k).toLower()] = f.param(k).toString();
    return true;
}

// Files left from an earlier run: fetched, so that their places are free and none is taken for a new one
bool HarryDriver::clearPlaces(QString* error) {
    BenchStatus st;
    QString e;
    for (int k = 0; k < 4; ++k) {
        if (!status(&st, error)) return false;
        if (st.resultFiles.isEmpty()) return st.state == "IDL" || fail(error, "the spectrometer is busy (" + st.state + "); wait or press Stop");
        for (const QString& n : st.resultFiles) {
            QByteArray b;
            if (req("/" + n, &b, &e, kFetchMs)) continue;
            m_io->note(n + " (left from an earlier run) not fetched: " + e);
            break;
        }
    }
    return fail(error, "an earlier result (" + st.resultFiles.join(", ") + ") is still on the spectrometer and could not be fetched" +
                           (e.isEmpty() ? QString() : ": " + e));
}

// The bench to rest: idle, and every file it lists fetched. Stop goes out after stopAfterMs if it still runs by then (-1:
// never). unsure: something went wrong or was broken off, so it must stay at rest for a second (a file may still come).
bool HarryDriver::settle(int stopAfterMs, bool unsure, bool keep, QString* error) {
    const bool sim = m_io->isSimulated();
    Cleanup time(this, sim ? 2500 : 15000);
    QElapsedTimer t;
    t.start();
    BenchStatus st;
    QString e;
    bool stopped = false;
    qint64 restSince = -1;
    while (true) {
        if (status(&st, &e)) {
            for (const QString& n : st.resultFiles) {
                QByteArray b;
                if (m_deadline.hasExpired() || t.elapsed() > (sim ? 2500 : 15000)) break;
                if (req("/" + n, &b, &e, kFetchMs) && keep && m_scans.size() < 300) m_scans[n] = b;
            }
            if (st.state != "IDL" || !st.resultFiles.isEmpty()) restSince = -1;
            else if (restSince < 0) restSince = t.elapsed();
            if (restSince >= 0 && (!unsure || t.elapsed() - restSince >= (sim ? 60 : 1200))) return true;
            if (st.state != "IDL" && !stopped && stopAfterMs >= 0 && t.elapsed() >= stopAfterMs) stopped = stopScan(&e);
        } else restSince = -1;
        if (m_otherBench) return fail(error, e);   // the cable leads elsewhere: nothing to do there
        if (m_deadline.hasExpired() || t.elapsed() > (sim ? 2500 : 15000)) {
            if (st.state.isEmpty() && stopAfterMs >= 0) stopScan(&e);   // it never answered: Stop all the same, it may be running
            return fail(error, "The spectrometer has not come to rest (" + (st.state.isEmpty() ? e : st.state) +
                                   "): LibreIR ends the run when it is next connected or measures");
        }
        QThread::msleep(sim ? 10 : 200);
    }
}

static QString laserOff(double measured, double nominal) {
    return QStringLiteral("the laser as measured (%1 cm-1) is more than 0.3 % from its nominal value (%2 cm-1): the wavenumbers would be wrong")
        .arg(measured, 0, 'f', 2).arg(nominal, 0, 'f', 2);
}

// One preview (recorded): the request; the sweep's file, fetched while the bench still says SCN; the small file with the
// settings; then the bench is idle. false with an empty error: stopped before the sweep.
bool HarryDriver::previewScan(const QString& request, const std::atomic_bool& stop, QByteArray* scan,
                              SpecFile* settings, QString* name, QString* error) {
    const bool sim = m_io->isSimulated();
    QByteArray b;
    QString e;
    if (!req(request, &b, error)) return false;
    QElapsedTimer t;
    t.start();
    QMap<QString, int> tries;
    bool started = false, haveSettings = false;
    int badStatus = 0;
    qint64 stoppedAt = -1, idleSince = -1, scanAt = -1;
    while (true) {
        QThread::msleep(sim ? 10 : 100);
        BenchStatus st;
        if (!status(&st, &e)) {
            if (++badStatus < 3) continue;
            return fail(error, e);
        }
        badStatus = 0;
        if (st.state != "IDL") started = true;
        for (const QString& n : st.resultFiles) {
            started = true;
            if (!req("/" + n, &b, &e, kFetchMs)) {
                if (++tries[n] >= 3) return fail(error, n + " could not be fetched: " + e);
                continue;
            }
            SpecFile p;
            if (alfie::isScan(b)) {
                *scan = b;
                *name = n;
                scanAt = t.elapsed();
            } else if (parseSpecFile(b, &p, &e) && p.param("LWN").isValid()) {
                *settings = p;
                haveSettings = true;
            } else m_io->note(n + ": neither a scan nor the settings");
        }
        const qint64 now = t.elapsed();
        if (st.state != "IDL" || !st.resultFiles.isEmpty()) idleSince = -1;
        else if (idleSince < 0) idleSince = now;
        if (idleSince >= 0) {
            if (scanAt >= 0 && (haveSettings || now - idleSince > (sim ? 400 : 3000))) return true;
            if (now - idleSince > (sim ? 1000 : 6000))
                return stop ? false : fail(error, started ? "the spectrometer stopped without a result" : "the spectrometer did not start");
        }
        // the operator's Stop: the sweep under way is waited for; not a source that is still warming up
        if (stop && stoppedAt < 0) stoppedAt = now;
        if (stop && scanAt < 0 && now - stoppedAt > (sim ? 500 : 4000)) return false;
        if (scanAt < 0 ? now > (sim ? 4000 : 90000) : now - scanAt > (sim ? 4000 : 15000))
            return fail(error, "no preview in time (state " + st.state + ")");
    }
}

bool HarryDriver::checkScans(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count, QString* error) {
    const double laser = alfie::storedLaser(m_listed.value("+_ITC"));
    const QString request = alfie::checkSignalRequest(s, laser);
    QString err, e;
    if (!(laser > 0)) return fail(error, "the spectrometer's pages give no laser wavenumber");
    if (!alfie::fitsLists(request, m_listed, &err)) return fail(error, err);
    BenchStatus st;
    if (!readyAlfie(Run(), stop, &st, &err)) return err == "stopped" || fail(error, err);   // nothing was started
    if (!clearPlaces(error)) return false;
    if (!remember(Checking)) {
        m_unfinished = None;
        return fail(error, "the data folder cannot be written: " + m_memory);
    }
    bool good = true;
    int shown = 0, unusable = 0;
    while (good && !stop && (count <= 0 || shown < count)) {
        QByteArray b;
        SpecFile settings, f;
        QString name;
        err.clear();
        if (!previewScan(request, stop, &b, &settings, &name, &err)) {
            good = err.isEmpty();
            break;
        }
        alfie::RawScan scan;
        alfie::ScanSum sum(alfie::kCheckResolution);
        alfie::Sweep sweep;
        if (!alfie::readScan(b, &scan, &e) || !alfie::resample(scan, &sweep, &e)) {   // (a knock at the bench spoils one)
            m_io->note("preview left out, " + name + ": " + e);
            if (++unusable >= 3) good = fail(&err, "three previews in a row could not be used (" + e + ")");
            continue;
        }
        Spectrum sc;
        const int points = std::max(1, sweep.last - sweep.first + 1);
        double mean = 0, square = 0;
        int at = sweep.first;
        for (int i = sweep.first; i <= sweep.last; ++i) mean += sweep.y[i] / points;
        for (int i = sweep.first; i <= sweep.last; ++i) {
            if (std::abs(sweep.y[i] - mean) > std::abs(sweep.y[at] - mean)) at = i;
            square += (sweep.y[i] - mean) * (sweep.y[i] - mean) / points;
            sc.detector << float(sweep.y[i] / 65536);
        }
        double peak = std::abs(sweep.y[at] - mean) / 65536;
        // noise without a centre burst: the beam is blocked. The interferogram alone, and the check goes on
        const bool centred = std::abs(sweep.y[at] - mean) > 8 * std::sqrt(square);
        if (centred && !sum.add(scan, &e)) {
            m_io->note("preview left out, " + name + ": " + e);
            if (++unusable >= 3) good = fail(&err, "three previews in a row could not be used (" + e + ")");
            continue;
        }
        unusable = 0;
        if (centred) peak = sum.peak(scan.number % 2);
        at -= sweep.first;
        if (!(settings.param("LWN").toDouble() > 0)) {   // the small file did not come
            SpecBlock ins;
            ins.type = specfile::kInstrument;
            ins.isParams = true;
            ins.params["LWN"] = laser;
            settings.blocks = {ins};
        }
        if (const double lwn = settings.param("LWN").toDouble(); centred && !sum.fits(lwn)) {
            good = fail(&err, laserOff(sum.laser(), lwn));
            break;
        }
        ScanSettings range = s;
        range.low = 400;
        range.high = 7500;
        if (centred) {
            const QVector<float> detector = sc.detector;
            if (!(good = fileToSingleChannel(writeSpecFile(sum.file(settings)), range, true, &sc, &f, nullptr, &err, {}, m_model))) break;
            sc.detector = detector;
        }
        sc.ordinate = kSingleChannel;
        sc.title = "Check signal";
        sc.meta["result_file"] = name;
        sc.meta["peak_full_scale"] = 32768;   // of the converter
        if (scan.saturated) sc.meta["saturated"] = true;
        if (sum.laser() > 0) sc.meta["laser_measured"] = sum.laser();
        ++shown;
        if (preview) preview(sc, peak, at);
    }
    // Whatever happened: the bench at rest, its files fetched, then the closing command. A sweep under way ends by itself
    QByteArray b;
    QString rest;
    Cleanup time(this, m_io->isSimulated() ? 4000 : 25000);
    const bool idle = settle(stop ? 0 : m_io->isSimulated() ? 300 : 3000, !good || stop, false, &rest);
    const bool left = req(alfie::checkSignalEnd(), &b, &e, 5000) || req(alfie::checkSignalEnd(), &b, &e, 5000);
    if (idle && left) remember(None);
    if (good && idle && left) return true;
    QStringList why;
    if (!good) why << err;
    if (!idle) why << rest;
    if (!left) why << "The end of the check did not reach the spectrometer (" + e + ")";
    return fail(error, why.join(". "));
}

// after a failure the scans go with the bench's pages (saved by Session)
void HarryDriver::keepScans() {
    for (auto it = m_scans.begin(); it != m_scans.end(); ++it) m_pages[it.key()] = it.value();
    m_scans.clear();
}

bool HarryDriver::measureRun(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                             QByteArray* file, Spectrum* sc, QString* error) {
    BenchStatus before;
    if (!status(&before, error)) return false;
    if (before.state != "IDL" && before.state != "SET")
        return fail(error, "the spectrometer is busy (" + before.state + "); wait or press Stop");
    QByteArray b;
    if (!req(harry::measureRequest(s, run.sample, run.repLeft, run.del, m_model), &b, error)) return false;
    if (!b.contains("Call stat.htm")) return fail(error, "the spectrometer did not accept the measurement");
    const bool sim = m_io->isSimulated();
    QElapsedTimer t;
    t.start();
    const qint64 limitMs = qint64(90 + 3 * s.estimateSeconds() + s.delayDevice + s.repeatDelay) * 1000;
    BenchStatus st;
    bool started = false, stopped = false;
    qint64 stoppedAt = 0;
    QString lastProgress;
    while (true) {
        QThread::msleep(sim ? 40 : 700);
        if (!status(&st, error)) return false;
        if (st.state != "IDL") started = true;
        const int total = s.minutes > 0 ? std::max(1, st.scan + st.restScans) : s.scans;
        if (progress) progress(std::max(0, total - st.restScans), total, st);
        if (run.abort && *run.abort) {   // the operator's Abort: BRK=1, nothing kept
            QString e;
            abortScan(&e);
            return fail(error, "aborted");
        }
        if (stop && !stopped) {   // The vendor software's Stop: BRK=2; the bench may still give the scans so far
            stopped = true;
            stoppedAt = t.elapsed();
            QString e;
            if (!stopScan(&e)) return fail(error, "stop: " + e);
        }
        // DDM=1: progress files while the run goes on (the bench waits in SFW until each is fetched)
        if (!st.intermediateFile.isEmpty() && st.intermediateFile != lastProgress && st.intermediateFile.startsWith('d')) {
            lastProgress = st.intermediateFile;
            QByteArray pf;
            if (!req("/" + st.intermediateFile, &pf, error, 30000)) return false;
            if (run.live) {
                Spectrum live;
                SpecFile f;
                int n = 0;
                QString e;
                if (fileToSingleChannel(pf, s, false, &live, &f, &n, &e, run.ft)) run.live(live, n);
            }
        }
        if (st.state == "IDL" && st.resultFile.startsWith('w') && st.resultFile != before.resultFile) break;
        if (stopped && (st.state == "IDL" || t.elapsed() - stoppedAt > 15000) && t.elapsed() - stoppedAt > 3000)
            return fail(error, "stopped");
        if (st.state == "IDL" && started && st.resultFile == before.resultFile && t.elapsed() > 3000)
            return fail(error, "the spectrometer stopped without a result");
        if (t.elapsed() > limitMs) return fail(error, "no result in time (state " + st.state + ")");
    }
    QString type;
    if (!req("/" + st.resultFile, file, error, 30000, &type)) return false;
    SpecFile f;
    if (!fileToSingleChannel(*file, s, false, sc, &f, nullptr, error, run.ft, m_model)) return false;
    const int done = f.param("NSS", specfile::kAcquisition).toInt();
    sc->meta["result_file"] = st.resultFile;
    sc->meta["resolution"] = s.resolution;
    sc->meta["scans"] = done > 0 ? done : s.scans;
    if (s.minutes > 0) sc->meta["minutes"] = s.minutes;
    if (stopped) sc->meta["stopped_early"] = true;
    sc->meta["aperture_mm"] = s.apertureUm / 1000.0;
    for (const char* k : {"SRC", "BMS", "DTC", "VEL", "INS", "SRN"})
        if (f.param(k).isValid()) sc->meta[QString::fromLatin1(k).toLower()] = f.param(k).toString();
    return true;
}

bool HarryDriver::checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                               QString* error) {
    if (m_model == BenchModel::Alfie) return checkScans(s, preview, stop, count, error);
    const bool sim = m_io->isSimulated();
    bool good = true;
    QString err;
    for (int i = 0; good && !stop && (count <= 0 || i < count); ++i) {
        BenchStatus before;
        if (!(good = status(&before, &err))) break;
        QByteArray b;
        if (!(good = req(harry::checkSignalRequest(s), &b, &err))) break;
        QElapsedTimer t;
        t.start();
        BenchStatus st;
        // one scan: wait for its a<N>.0 even if asked to stop meanwhile (the vendor software 6.5 leaves without BRK)
        while (true) {
            QThread::msleep(sim ? 20 : 1000);   // the vendor software: about every 2.5 s; a preview takes ~1.5 s
            if (!(good = status(&st, &err))) break;
            if (st.state == "IDL" && st.resultFile.startsWith('a') && st.resultFile != before.resultFile) break;
            if (t.elapsed() > 20000) {
                good = fail(&err, "no preview in time (state " + st.state + ")");
                break;
            }
        }
        if (!good) break;
        QByteArray file;
        if (!(good = req("/" + st.resultFile, &file, &err, 30000))) break;
        Spectrum sc;
        SpecFile f;
        ScanSettings range = s;
        range.low = 400;
        range.high = 7500;
        if (!(good = fileToSingleChannel(file, range, true, &sc, &f, nullptr, &err))) break;
        QVector<float> ifg;
        interferogram(f, &ifg, nullptr, &err);
        int at = 0;
        for (int k = 0; k < ifg.size(); ++k)
            if (std::abs(ifg[k]) > std::abs(ifg[at])) at = k;
        const QVariant pka = f.param("PKA", specfile::kInstrument);
        const double peak = pka.isValid() ? std::abs(pka.toDouble()) : (ifg.isEmpty() ? 0 : std::abs(ifg[at]) * 32768);
        sc.title = "Check signal";
        sc.meta["result_file"] = st.resultFile;
        sc.meta["peak_full_scale"] = 32768;
        if (peak >= 32764) sc.meta["saturated"] = true;
        // the file holds fractions of the converter's range
        for (float v : ifg) sc.detector << v * 32768;
        if (preview) preview(sc, peak, at);
    }
    // leaving Check Signal, as the vendor software 6.5 does
    QByteArray b;
    QString e2;
    const bool left = req("/cmd.htm?WRK=8&ABP=-1", &b, &e2);
    if (!good) return fail(error, err);
    return left || fail(error, e2);
}

// ======================================================================= simulator

HarrySimulator::HarrySimulator(BenchModel m) : m_model(m) { m_clock.start(); }

static QByteArray page(const QString& title, const QString& body, BenchModel m = BenchModel::Harry) {
    return QStringLiteral("<HTML><HEAD><TITLE>%1</TITLE></HEAD><BODY><H2>%3 %1</H2>%2</BODY></HTML>")
        .arg(title, body, harry::simName(m)).toLatin1();
}

void HarrySimulator::advanceVacuum() {}

QByteArray HarrySimulator::handle(const QString& pq, QString* type, int* status) {
    *type = "text/html";
    *status = 200;
    const double t = now();
    const bool teach = m_model == BenchModel::Alfie;
    if (teach) {
        const QByteArray b = alfie::simStaticPage(pq, m_fault, m_refused);
        if (!b.isEmpty()) return b;
        if (pq == "/datafile.htm") return alfie::simPage("Datafiles", "<p>" + m_listedScans.join(" ") + "</p>");
        const QByteArray scan = scanFile(pq.mid(1));
        if (!scan.isEmpty()) {
            *type = "opu";
            return scan;
        }
        if (pq.startsWith("/cmd.htm?WRK=8&UNI=") || pq.startsWith("/cmd.htm?WRK=8&ABP=")) return alfie::simPage("Measurement Page", {});
        const QStringList unknown = pq.startsWith("/cmd.htm?WRK=1&") || pq.startsWith("/cmd.htm?WRK=3&") ? alfie::notListed(pq.section('?', 1)) : QStringList();
        if (!unknown.isEmpty()) {   // strict: a parameter not in its list is refused, with a message
            m_errFlag += int(unknown.size());
            m_refused += unknown;
            return alfie::simPage("Menu", {});
        }
    }
    if (pq == "/opuslinks.htm") return page("Private links", "<TABLE><TR><TD>Status</TD><TD>stat.htm</TD></TR></TABLE>", m_model);
    if (pq.startsWith("/cfg.htm")) return harry::simulatedConfigPage(m_model);
    if (pq == "/msg.htm")   // the structure of Harry's page
        return page("Messages", "<FIELDSET><LEGEND><B>Messages</B></LEGEND>\n<TABLE BORDER>\n<TR BGCOLOR=#8FBC8F>\n"
                                "<TH ID=NOERR>No error</TH></TR></TABLE></FIELDSET>", m_model);
    if (pq == "/opt_comp.htm") return page("Beampath Definition", "<P>Harry (simulated)</P>", m_model);
    if (pq == "/diag.htm") {   // the structure Harry's page has (names inside links, coloured result cells)
        // the simulator's faults: texts of its own (the bench's own words for a fault have not been seen)
        QString rows;
        const struct { const char* id; const char* page; const char* name; } fs[] = {
            {"DIAG_SCN", "scan", "Scanner"}, {"DIAG_DTC", "DTC", "Detectors"}, {"DIAG_LSR", "HeNe", "HeNe Laser"},
            {"DIAG_SRC", "SRC", "IR Source"}, {"DIAG_AUU", "autom", "Automation Units"}, {"DIAG_RDY", "rdy", "Instrument Ready"}};
        for (const auto& f : fs) {
            QString res = QStringLiteral("OK"), col = QStringLiteral("#8FBC8F");
            if (m_fault == "warning" && QLatin1String(f.id) == QLatin1String("DIAG_SRC")) res = "Simulated warning", col = "#FFD700";
            if (m_fault == "error" && QLatin1String(f.id) == QLatin1String("DIAG_RDY")) res = "Simulated fault", col = "#FF6347";
            rows += QStringLiteral("<TR><TD ID=%1><A HREF=\"/diag_%2.htm\">\n%3</A></TD>\n<TD BGCOLOR=%4>%5</TD></TR>\n")
                        .arg(f.id, f.page, f.name, col, res);
        }
        return page("Diagnostics Page", "<FIELDSET><LEGEND><B>List of checked functions</B></LEGEND>\n<TABLE>\n" + rows +
                                        "</TABLE></FIELDSET>", m_model);
    }
    if (pq == "/stat.htm") return statPage();
    if (pq.startsWith("/cmd.htm?WRK=1&") || pq.startsWith("/cmd.htm?WRK=3&")) {   // measure / the vendor software's live preview
        const QUrlQuery q(pq.section('?', 1));
        m_meas.resolution = q.queryItemValue("RES").toDouble();
        if (m_meas.resolution <= 0) m_meas.resolution = 4;
        m_meas.apertureUm = q.queryItemValue("APT").mid(2).toInt(nullptr, 16);
        m_preview = pq.startsWith("/cmd.htm?WRK=3&");
        // one scan takes 0.841 s at 4 cm-1 and 10 kHz (recorded); half as long at 20 kHz
        const double vel = q.queryItemValue("VEL").toDouble() > 0 ? q.queryItemValue("VEL").toDouble() : 10.0;
        m_scanTime = (teach ? 0.746 : 0.841) * 4 / m_meas.resolution * 10 / vel;   // Alfie: 15.9 s for 16 (its saved files)
        m_meas.minutes = q.queryItemValue("SOT") == "1" ? q.queryItemValue("MIN").toDouble() : 0;
        m_meas.scans = m_meas.minutes > 0 ? std::max(1, int(m_meas.minutes * 60 / m_scanTime))
                                          : std::max(1, q.queryItemValue("NSS").toInt());
        m_setup = 0.5 + q.queryItemValue("DEL").toDouble();   // the delay before the measurement
        // a new run: an earlier result that was never fetched is no longer listed
        m_result.clear();
        m_progress = !m_preview && q.queryItemValue("DDM") == "1";
        m_measQuery = pq.section('?', 1);
        if (m_sampleFollowsDdm) m_sample = m_progress;
        m_lastProgressScan = 0;
        m_progressFile.clear();
        m_measuring = true;
        m_measStart = t;
        if (teach) {   // its files stay listed until they are fetched
            m_scansDone = 0;
            m_scanDue = t + m_setup + m_scanTime;
        }
        m_measDur = m_setup + m_meas.scans * m_scanTime;   // recorded: 8.41 s for 10 at 4 cm-1
        // the bench's answer (recorded): a page that sends a browser on to stat.htm
        return "<HTML><HEAD><META HTTP-EQUIV=\"refresh\" content=\"0; URL=stat.htm\">\n"
               "<META HTTP-EQUIV=\"PRAGMA\" CONTENT=\"NO-CACHE\"><BODY>\nCall stat.htm</BODY></HTML>";
    }
    if (pq == "/cmd.htm?WRK=8&BRK=2" || pq == "/cmd.htm?WRK=8&BRK=1") {   // Stop; Abort
        if (teach) {
            advanceScans();
            endScans(pq.endsWith("BRK=2") && !m_preview);
            return alfie::simPage("Measurement Page", {});
        }
        // Stop ends a measurement with the scans done so far (as the vendor software's Stop saves them; the real bench's answer to
        // a Stop during WRK=1 is not recorded); Abort and a stopped preview leave no result
        if (m_measuring && !m_preview && pq.endsWith("BRK=2")) {
            const int done = std::min(m_meas.scans, int(std::max(0.0, t - m_measStart - m_setup) / m_scanTime));
            if (done >= 1) {
                m_meas.scans = done;
                m_measDur = 0;   // the next stat.htm lists the result
                m_progressFile.clear();
                return page("EWS Menu", "", m_model);
            }
        }
        m_measuring = false;
        m_progressFile.clear();
        return page("EWS Menu", "", m_model);
    }
    if (m_model == BenchModel::Selene && pq.startsWith("/cmd.htm?WRK=8&UNI=M")) {
        // the microscope: MOT56=1 IR, 2 visible, 4 reflection, 5 transmission; MSR56=4 the panel, 5 the illumination.
        // The answer form is the one the vendor software parses ("STA 00 ANS MSR" + 8 bits); the real bits are not known yet.
        const QString c = pq.section("UNI=", 1);
        if (c == "MOT56%3d1") m_scopePanel = (m_scopePanel & ~0x03) | 0x01;
        else if (c == "MOT56%3d2") m_scopePanel = (m_scopePanel & ~0x03) | 0x02;
        else if (c == "MOT56%3d4") m_scopePanel = (m_scopePanel & ~0x0c) | 0x04;
        else if (c == "MOT56%3d5") m_scopePanel = (m_scopePanel & ~0x0c) | 0x08;
        const int v = c == "MSR56%3d5" ? 128 : m_scopePanel;
        const QString bits = QString::number(v, 2).rightJustified(8, '0');
        return page("Direct Command", "<P>STA 00 ANS MSR " + bits + "</P>", m_model);
    }
    if (m_model == BenchModel::Selene && pq.startsWith("/cmd.htm?WRK=8&UNI=VAC")) {   // no vacuum on Selene
        *status = 404;
        return page("Error", "<P>Unknown command</P>", m_model);
    }
    if (pq.startsWith("/cmd.htm?WRK=8&UNI=VAC%3d")) {
        const int code = pq.right(1).toInt();
        // the current state becomes the starting point
        const QByteArray cur = statPage();
        Q_UNUSED(cur);
        m_vacFromB = m_vacBench;
        m_vacFromS = m_vacSample;
        if (code == 1) m_vacBench = m_vacSample = 2;   // the flaps are open: the sample room follows the bench
        if (code == 2) m_vacBench = m_vacSample = 1;
        if (code == 4) m_vacSample = 2;
        if (code == 5) m_vacSample = 1;
        m_vacChange = t;
        return page("EWS Menu", "", m_model);
    }
    if (pq.startsWith("/cmd.htm?WRK=8&UNI=ITC")) return page("EWS Menu", "", m_model);
    if (pq.startsWith("/cmd.htm?WRK=8&")) return page("EWS Menu", "", m_model);   // other direct commands: the menu page, as above
    static const QRegularExpression file("^/([wda])(\\d+)\\.0$");
    const auto m = file.match(pq);
    if (m.hasMatch()) {
        int n = m.captured(2).toInt();
        if (m.captured(1) == "a") n = m_previewFiles.value(n, -1);
        if (m_files.contains(n)) {
            *type = "opu";
            // the bench lists a file in stat.htm (DAFI, IMDAFI) until it has been fetched (recorded)
            const QString name = pq.mid(1);
            if (name == m_result) m_result.clear();
            if (name == m_progressFile) m_progressFile.clear();
            return resultFile(n);
        }
    }
    *status = 404;
    return "Not found";
}

static double simBackground(double w);

// Alfie: a file for every sweep, five places; full, it waits. After Stop, or its last scan, one with the settings only.
void HarrySimulator::advanceScans() {
    const double t = now();
    while (m_measuring && t >= m_scanDue) {
        if (m_listedScans.size() >= 5) {
            m_scanDue = t + m_scanTime / 2;
            return;
        }
        const QString name = QStringLiteral("%1%2.0").arg(m_preview ? 'A' : 'W').arg(++m_fileNo);
        m_scanFiles[name] = {m_scansDone, m_sample, m_measQuery, m_meas.resolution};
        m_listedScans << name;
        m_scanDue += m_scanTime;
        if (++m_scansDone >= m_meas.scans) endScans(true);
    }
}

void HarrySimulator::endScans(bool withSettings) {
    if (!m_measuring) return;
    m_measuring = false;
    if (!withSettings) return;
    m_fileNo += m_preview ? 1 : 2;   // one number is lost at the Stop (recorded)
    const QString name = QStringLiteral("%1%2.0").arg(m_preview ? 'A' : 'W').arg(m_fileNo);
    m_scanFiles[name] = {-1, m_sample, m_measQuery, m_meas.resolution};
    m_listedScans << name;
}

QByteArray HarrySimulator::scanFile(const QString& name) {
    if (!m_listedScans.contains(name)) return {};
    advanceScans();
    m_listedScans.removeAll(name);
    const SimScan scan = m_scanFiles.take(name);
    const int fileNo = name.mid(1).section('.', 0, 0).toInt();
    const QUrlQuery q(scan.query);
    const double lwn = alfie::kSimLaser + 4.3 + 0.004 * (fileNo % 5);   // the laser as it is; the nominal one in the settings
    const QDateTime clock = QDateTime::currentDateTime();
    const QString date = clock.toString("dd/MM/yyyy"),
                  time = clock.toString("HH:mm:ss.zzz") + QStringLiteral(" (UTC+%1)").arg(clock.offsetFromUtc() / 3600);
    if (scan.number < 0) {
        SpecFile f;
        SpecBlock ins, acq, opt;
        ins.type = specfile::kInstrument;
        acq.type = specfile::kAcquisition;
        opt.type = specfile::kOptics;
        ins.isParams = acq.isParams = opt.isParams = true;
        ins.params = {{"LWN", alfie::kSimLaser}, {"RSN", fileNo}, {"INS", alfie::kName}, {"SRN", m_serial}, {"FOC", 33.0}, {"ABP", 999802}, {"HUM", 14}};
        acq.params = {{"AQM", QStringLiteral("DD")}, {"CMA", q.queryItemValue("CMA").toInt()}, {"HFW", q.queryItemValue("HFW").toDouble()},
                      {"LFW", q.queryItemValue("LFW").toDouble()}, {"RES", scan.resolution}, {"NSS", q.queryItemValue("NSS").toInt()}, {"DLY", q.queryItemValue("DLY").toInt()},
                      {"DEL", q.queryItemValue("DEL").toInt()}};
        opt.params = {{"VSC", 7500}, {"SRC", QStringLiteral("MIR")}, {"CHN", QStringLiteral("Sample Compartment")},
                      {"VEL", QStringLiteral("7.500000")}, {"DTC", QStringLiteral("RT-DLATGS [Internal Pos.1]")},
                      {"PGN", QStringLiteral("Standard")}, {"HPF", QStringLiteral("On")}, {"SON", QStringLiteral("Off")}};
        f.blocks = {ins, acq, opt};
        return writeSpecFile(f);
    }
    // the interferogram, 16 points for every half fringe, zero path difference first (one kept: a run asks for many alike)
    const double stretch = 1 + alfie::simScaleError(m_fault);
    const int film = q.queryItemValue("OPF").toInt(), side = int(5226 * 4 / scan.resolution) + 2080;
    const QString key = QStringLiteral("%1 %2 %3 %4 %5").arg(scan.resolution).arg(stretch, 0, 'g', 12).arg(film).arg(scan.sample).arg(simFilm());
    int N = 1;
    while (N < 2 * side + 64) N <<= 1;
    if (m_waveKey != key) {
        QVector<cplx> y(N * 16, cplx(0));
        double all = 0;
        for (int k = 1; k < N / 2; ++k) {
            const double w = k * 2 * lwn / N / stretch;
            double v = simBackground(w);
            all += v;
            if (film) v *= std::pow(10.0, -alfie::builtInFilm(w, film));
            if (scan.sample) v *= std::pow(10.0, -simFilmAbsorbance(w));
            y[k] = v;
        }
        fft(y);
        m_wave.resize(y.size());
        for (int i = 0; i < y.size(); ++i) m_wave[i] = float(1.2e9 * y[i].real() / all);
        m_waveKey = key;
    }
    // the mirror: slow at both ends, else a laser fringe every 2.888 samples; the centre differs a little from sweep to sweep
    const int samples = int(2 * side / 2 * 2.888) + 300;
    QVector<double> phase(samples);   // fringes since the start
    for (int i = 1; i < samples; ++i)
        phase[i] = phase[i - 1] + std::min({1.0, (i + 20) / 170.0, (samples - i + 20) / 170.0}) / 2.888;
    const double center = phase.last() / 2 + (scan.number % 2 ? 25 : -25) + (scan.number * 7) % 5;
    std::mt19937 rng(static_cast<unsigned>(fileNo));
    std::normal_distribution<double> noise(0, 1.5e4);
    QVector<qint32> values(2 * samples);
    double stamp = 0.5;
    const int wrap = int(m_wave.size());
    for (int i = 0; i < samples; ++i) {
        const double p = 2 * (phase[i] - center) * 16;
        const int at = int(std::floor(p));
        const double a = m_wave[((at % wrap) + wrap) % wrap], c = m_wave[(((at + 1) % wrap) + wrap) % wrap];
        values[2 * i] = qint32(std::lround(a + (p - at) * (c - a) + (scan.number % 2 ? -1.8e5 : 1.8e5) + noise(rng)));
        if (i && std::floor(phase[i]) > std::floor(phase[i - 1])) stamp = (std::floor(phase[i]) - phase[i - 1]) / (phase[i] - phase[i - 1]);
        values[2 * i + 1] = qint32(stamp * ((1 << 28) - 1));
    }
    return alfie::writeScan(scan.number, fileNo, samples, values, date, time, lwn);
}

QByteArray HarrySimulator::statPage() {
    const double t = now();
    QString state = "IDL";
    int scan = 0, rest = 0;
    double restTime = 0;
    if (m_model == BenchModel::Alfie) {
        advanceScans();
        if (m_measuring) {
            state = t < m_measStart + m_setup ? "SET" : "SCN";
            scan = m_scansDone;
            rest = m_meas.scans - m_scansDone;
            restTime = rest * m_scanTime;
        }
    } else if (m_measuring) {
        const double e = t - m_measStart;
        if (e >= m_measDur) {   // done: the result file appears
            m_measuring = false;
            ++m_fileNo;
            keepFile(m_fileNo, m_meas, m_preview ? 1 : 0);
            if (m_preview) {   // a<N>.0, numbered on its own
                m_previewFiles[++m_previewNo] = m_fileNo;
                m_result = QStringLiteral("a%1.0").arg(m_previewNo);
            } else {
                m_result = QStringLiteral("w%1.0").arg(m_fileNo);
            }
        } else if (e < m_setup) {
            state = "SET";
            rest = m_meas.scans;
        } else {
            state = "SCN";
            scan = std::min(m_meas.scans, int((e - m_setup) / m_scanTime));
            rest = m_meas.scans - scan;
            restTime = m_measDur - e;
            if (m_progress && scan >= m_lastProgressScan + 2 && rest > 0) {   // DDM=1: d<N>.0 about every 2 scans (SFW)
                m_lastProgressScan = scan;
                ++m_fileNo;
                keepFile(m_fileNo, m_meas, 2);
                m_fileDone[m_fileNo] = scan;
                m_progressFile = QStringLiteral("d%1.0").arg(m_fileNo);
                state = "SFW";
            }
        }
    }
    // vacuum: pressure and state over time (recorded: venting the sample room ~25 s, evacuating it ~35 s, venting the
    // bench ~42 s, evacuating it ~110 s)
    auto part = [&](int from, int to, double dur, double* p) {
        const double e = m_vacChange < 0 ? 1e9 : t - m_vacChange;
        if (from == to || e >= dur) {
            *p = to == 1 ? 1010 : 0;
            return to;
        }
        const double f = e / dur;
        *p = to == 1 ? 1010 * f : 1010 * std::pow(1 - f, 3) + 3;
        return 0x100 | to;
    };
    double pb, ps;
    const int vb = part(m_vacFromB, m_vacBench, m_vacBench == 1 ? 42 : 110, &pb);
    const int vs = part(m_vacFromS, m_vacSample, m_vacBench != m_vacFromB ? (m_vacBench == 1 ? 42 : 110) : (m_vacSample == 1 ? 25 : 35), &ps);
    const int flaps = (vb == 2 && vs == 2) || (vb == 1 && vs == 1) ? 1 : 0;
    auto row = [](const QString& name, const QString& id, const QString& v) {
        return QStringLiteral("<TR><TD>%1</TD><TD ID=%2>%3</TD></TR>\n").arg(name, id, v);
    };
    QString rows;
    rows += row("IStatus", "MSTCO", state);
    rows += row("#CfgPage", "NCFG", "63058");
    rows += row("#ErrFlag", "NERR", QString::number(m_errFlag));
    rows += row("#Scans", "SCAN", QString::number(scan));
    rows += row("#Rest Scans", "SRSC", QString::number(rest));
    rows += row("#Rest Time", "SRTI", QString::number(restTime, 'f', 2));
    for (const QString& n : m_listedScans) rows += row("Result", "DAFI", n);
    if (!m_result.isEmpty()) rows += row("Data File", "DAFI", m_result);
    if (!m_progressFile.isEmpty()) rows += row("Intermediate Data File", "IMDAFI", m_progressFile);
    if (m_model == BenchModel::Alfie) {
        rows += row("Ext Probe", "STSO", "0001");
        rows.replace(QRegularExpression("<TR><TD>([^<]*)</TD><TD ID=(\\w+)>([^<]*)</TD></TR>"),
                     "<tr>\n      <td>\\1</td>\n      <td id=\"\\2\">\\3</td>\n    </tr>");
        return alfie::simPage("Status Page", "<fieldset><legend><b>Instrument Status</b></legend><table border=\"1\"><tbody>" + rows +
                                                    "</tbody></table></fieldset>");
    }
    if (m_model == BenchModel::Harry) {   // Selene has no vacuum: no pressures (its real status page is not known yet)
        rows += row("#Pressure IF Comp", "PRESIC", QString::number(std::lround(pb)));
        rows += row("#Pressure Sample Comp", "PRESSM", QString::number(std::lround(ps)));
        rows += row("#Status IF Comp", "STPRESIC", QString::number(vb));
        rows += row("#Status Sample Comp", "STPRESSM", QString::number(vs));
        rows += row("#Status Flaps", "STFLAPS", QString::number(flaps));
    }
    return ("<HTML><HEAD><TITLE>OStat</TITLE></HEAD><BODY><FIELDSET><LEGEND><B>Instrument Status</B></LEGEND><TABLE BORDER>\n" +
            rows + "</TABLE></FIELDSET></BODY></HTML>").toLatin1();
}

// A synthetic single channel: a warm source through KBr onto a DLaTGS detector, with CO2 and water lines; with the
// sample in, a polystyrene-like film.
static double simBackground(double w) {
    if (w < 350 || w > 7600) return 0;
    double s = 0.069 * std::exp(-std::pow((w - 1900) / 1700, 2)) * (1 - std::exp(-(w - 350) / 120));
    s *= 1 - 0.55 * std::exp(-std::pow((w - 2349) / 12, 2)) - 0.25 * std::exp(-std::pow((w - 667) / 6, 2));
    for (double c : {1508.0, 1540.0, 1653.0, 1696.0, 3735.0, 3755.0, 3853.0})   // a little water vapour
        s *= 1 - 0.06 * std::exp(-std::pow((w - c) / 3, 2));
    return std::max(0.0, s);
}
namespace {
std::atomic<int> g_simFilm{0};   // 0 polystyrene, 1 protein
std::atomic_bool g_simBlocked{false}, g_simThick{false};
}
int simFilm() { return g_simBlocked ? 2 : int(g_simFilm) + (g_simThick ? 3 : 0); }
void setSimThick(bool on) { g_simThick = on; }
void setSimBlocked(bool on) { g_simBlocked = on; }
bool simBlocked() { return g_simBlocked; }
void setSimFilm(const QString& name) {
    const QString n = name.toLower();
    g_simFilm = n.contains("protein") || n.contains("bsa") ? 1 : 0;
}
static double thinFilmAbsorbance(double w);
double simFilmAbsorbance(double w) { return g_simBlocked ? 4 : (g_simThick ? 5 : 1) * thinFilmAbsorbance(w); }
static double thinFilmAbsorbance(double w) {
    struct B { double c, a, hw; };
    if (g_simFilm == 1) {   // a dried protein (BSA) film: amide A, B, I, II, III and the CH bands
        static const B prot[] = {{3290, .55, 110}, {3070, .12, 40}, {2960, .18, 14}, {2935, .14, 16},
                                 {2875, .08, 12},  {1655, .90, 22}, {1545, .55, 22}, {1452, .15, 14},
                                 {1395, .13, 16},  {1310, .06, 20}, {1240, .12, 30}, {1080, .06, 30}};
        double a = 0.02 + 0.06 * std::pow(w / 4000, 2);
        for (const B& b : prot) a += b.a / (1 + std::pow((w - b.c) / b.hw, 2));
        return a;
    }
    static const B bands[] = {{3082, .12, 7}, {3060, .25, 7}, {3026, .38, 7}, {2923, .48, 12}, {2850, .2, 10},
                              {1601, .22, 4}, {1583, .08, 4}, {1493, .55, 5}, {1452, .5, 6}, {1069, .1, 5},
                              {1028, .18, 4}, {906, .08, 5}, {757, .65, 6}, {698, .95, 7}, {540, .3, 8}};
    double a = 0.02 + 0.08 * std::pow(w / 4000, 2);   // scattering: a baseline rising to high wavenumber, as films have
    for (const B& b : bands) a += b.a / (1 + std::pow((w - b.c) / b.hw, 2));
    return a;
}

void HarrySimulator::keepFile(int n, const ScanSettings& s, int kind) {
    m_files[n] = s;
    m_fileSample[n] = m_sample;
    m_fileQuery[n] = m_measQuery;
    m_fileKind[n] = kind;
}

// AQM as the vendor software sends it: two letters ("DD"), or (seen from the vendor software 7.0's Check Signal) their codes as hex, low byte
// first ("0x4e44" = "DN")
static QString aqmText(const QString& v) {
    if (!v.startsWith("0x")) return v.isEmpty() ? QStringLiteral("DD") : v;
    const int c = v.mid(2).toInt(nullptr, 16);
    return QString(QChar(c & 0xff)) + QChar((c >> 8) & 0xff);
}

QByteArray HarrySimulator::resultFile(int n) {
    const ScanSettings s = m_files.value(n);
    const bool sample = m_fileSample.value(n);
    const int kind = m_fileKind.value(n);
    const QUrlQuery q(m_fileQuery.value(n));
    const QString aqm = aqmText(q.queryItemValue("AQM"));
    // two sweeps (forward and backward) for a forward-backward mode; recorded preview files (a) hold one
    const int sweeps = kind != 1 && (aqm == "DD" || aqm == "SD") ? 2 : 1;
    const double lwn = m_model == BenchModel::Selene ? 15798.0 : 15799.797586;   // Selene: its instrument file
    // recorded lengths at 4 and 2 cm-1; other resolutions scaled from 4 cm-1 (not seen)
    const int len = s.resolution == 4 ? 14730 : s.resolution == 2 ? 28950 : int(14730 * 4 / s.resolution),
              zpd = s.resolution == 4 ? 7377 : s.resolution == 2 ? 14487 : int(7377 * 4 / s.resolution);
    int N = 1;
    while (N < len) N <<= 1;
    const double apt = s.apertureUm >= 8000 ? 1.0 : 0.31;
    QVector<cplx> y(N, cplx(0));
    for (int k = 1; k < N / 2; ++k) {
        const double w = k * 2 * lwn / N;
        double v = simBackground(w) * apt;
        if (sample) v *= std::pow(10.0, -simFilmAbsorbance(w));
        y[k] = v;
        y[N - k] = v;
    }
    fft(y);   // real and even: the interferogram (up to a factor)
    QVector<float> ifg(sweeps * len);
    std::mt19937 rng(n);
    std::normal_distribution<double> noise(0, 2e-6 / std::sqrt(std::max(1, s.scans) / 10.0));
    for (int sw = 0; sw < sweeps; ++sw)
        for (int i = 0; i < len; ++i) {
            const int idx = ((i - zpd) % N + N) % N;
            ifg[sw * len + i] = float(y[idx].real() + noise(rng) * N);
        }
    // scale so LibreIR's FT gives the single channel above (as for the recorded files)
    FtParams p;
    p.sweeps = sweeps;
    Spectrum sc;
    QString e;
    const double csf = 2.0 / std::max(1, s.scans);
    p.csf = 1;
    if (singleChannel(ifg, p, &sc, &e)) {
        double want = 0, got = 0;
        for (int i = 0; i < sc.size(); ++i) {
            double v = simBackground(sc.x[i]) * apt;
            if (sample) v *= std::pow(10.0, -simFilmAbsorbance(sc.x[i]));
            want += v;
            got += sc.y[i];
        }
        const float k = got > 0 ? float(want / got / csf) : 1.0f;
        for (float& v : ifg) v *= k;
    }
    if (kind == 1)   // previews (a files): one scan as it is, CSF 1 (seen)
        for (float& v : ifg) v *= float(csf);
    float mx = -1e30f, mn = 1e30f;
    int pkl = 0;
    for (int i = 0; i < ifg.size(); ++i) {
        if (ifg[i] > mx) { mx = ifg[i]; if (i < len) pkl = i; }
        mn = std::min(mn, ifg[i]);
    }
    // the parameters a recorded file carries (names and meanings as in the bench's files; values from the request)
    auto num = [&](const char* k, double dflt) {
        bool ok = false;
        const double v = q.queryItemValue(k).toDouble(&ok);
        return ok ? v : dflt;
    };
    const QDateTime now = QDateTime::currentDateTime();
    const double dur = 0.841 * s.scans * 4 / s.resolution;
    SpecFile f;
    SpecBlock d;
    d.type = kind == 2 ? 0x500807 : specfile::kSampleIfg;   // progress files: 0x500807 (recorded)
    d.data = ifg;
    if (kind == 2) {
        // recorded progress files: the interferogram between a 32-byte header and a 152-byte trailer
        //   header  int32: 0, 1, 32, data bytes, 152, 1, k+1, k+1          (k: the progress file's count, from 1)
        //   trailer int32: scans so far, 0, RSN, NPT, forward scans, backward scans, 0, 0; then at byte 32 doubles
        //           LWN, 0 x5, LXV, MNY, MXY, CSF, PKA, PRA; int32 PKL, PRL; doubles start time, now (Unix s)
        const int done = m_fileDone.value(n, 2), k = std::max(1, done / 2);
        QByteArray h(32, '\0'), t(152, '\0');
        auto i32 = [](QByteArray& b, int at, qint32 v) { memcpy(b.data() + at, &v, 4); };
        auto f64 = [](QByteArray& b, int at, double v) { memcpy(b.data() + at, &v, 8); };
        const qint32 hv[8] = {0, 1, 32, qint32(ifg.size() * 4), 152, 1, k + 1, k + 1};
        for (int i = 0; i < 8; ++i) i32(h, 4 * i, hv[i]);
        const qint32 tv[8] = {done, 0, n, qint32(ifg.size()), (done + 1) / 2, done / 2, 0, 0};
        for (int i = 0; i < 8; ++i) i32(t, 4 * i, tv[i]);
        const double t0 = double(QDateTime::currentMSecsSinceEpoch()) / 1000;
        f64(t, 32, lwn);
        f64(t, 80, ifg.size() - 1);
        f64(t, 88, mn);
        f64(t, 96, mx);
        f64(t, 104, 1.0);
        f64(t, 112, std::lround(mx * 32768));
        f64(t, 120, std::lround(mn * 32768));
        i32(t, 128, pkl);
        i32(t, 132, pkl - 25);
        f64(t, 136, t0 - 0.841 * done * 4 / s.resolution);
        f64(t, 144, t0);
        QVector<float> words(8 + ifg.size() + 38);
        memcpy(words.data(), h.constData(), 32);
        for (int i = 0; i < ifg.size(); ++i) words[8 + i] = float(ifg[i] * csf);   // the average so far (CSF 1, seen)
        memcpy(words.data() + 8 + ifg.size(), t.constData(), 152);
        d.data = words;
    }
    SpecBlock dp;
    dp.type = kind == 2 ? 0x500817 : specfile::kSampleIfgParams;
    dp.isParams = true;
    dp.params = {{"DPF", 1}, {"NPT", int(ifg.size())}, {"NSN", -1}, {"TPX", -1}, {"FXV", 0.0},
                 {"LXV", double(ifg.size() - 1)}, {"CSF", kind == 0 ? csf : 1.0}, {"MXY", double(mx)}, {"MNY", double(mn)},
                 {"DXU", QString("PNT")}, {"DAT", now.toString("dd/MM/yyyy")},
                 {"TIM", now.toString("HH:mm:ss.zzz") + QStringLiteral(" (UTC%1%2)").arg(now.offsetFromUtc() < 0 ? "-" : "+").arg(std::abs(now.offsetFromUtc()) / 3600)}};
    SpecBlock ins;
    ins.type = specfile::kInstrument;
    ins.isParams = true;
    ins.params = {{"HFL", lwn}, {"LFL", 0.0}, {"ASS", s.scans}, {"ASG", 1}, {"DUR", dur},
                  {"SRT", double(now.toMSecsSinceEpoch()) / 1000 - dur}, {"PKA", int(std::lround(mx * 32768))}, {"PKL", pkl}, {"NFL", zpd - 12},
                  {"SSP", 1}, {"SSM", 1}, {"FOC", m_model == BenchModel::Selene ? 69.0 : 100.0}, {"ABP", 55142}, {"LWN", lwn}, {"GFW", (s.scans + 1) / 2},
                  {"GBW", s.scans / 2}, {"BFW", 0}, {"BBW", 0}, {"DAQ", 0}, {"AG2", 1}, {"CRR", 0}, {"RSN", n},
                  {"INS", QString("VERTEX 80V")}, {"SRN", m_serial}, {"HUM", 0}, {"PRS", 0.0}};
    SpecBlock acq;
    acq.type = specfile::kAcquisition;
    acq.isParams = true;
    acq.params = {{"SGN", int(num("GNS", 1))}, {"SG2", 1}, {"AQM", aqm}, {"COR", int(num("COR", 1))},
                  {"CMA", int(num("CMA", 0))}, {"HFW", num("HFW", 8000)}, {"LFW", num("LFW", 0)}, {"RES", s.resolution},
                  {"SOT", int(num("SOT", 0))}, {"NSS", s.scans}, {"REP", int(num("REP", 1))}, {"TDL", 2},
                  {"DLY", int(num("DLY", 0))}, {"DEL", int(num("DEL", 0))}};
    SpecBlock opt;
    opt.type = specfile::kOptics;
    opt.isParams = true;
    opt.params = {{"VSC", int(num("VEL", 10) * 1000)}, {"SRC", QString("MIR")},
                  {"APT", QStringLiteral("%1 mm").arg(s.apertureUm / 1000.0)}, {"CHN", QString(q.queryItemValue("CHN") == "1" && m_model == BenchModel::Selene ? "Right Exit" : "Sample Compartment")},
                  {"VEL", QString::number(num("VEL", 10), 'f', 1)}, {"DTC", QString(m_model == BenchModel::Harry ? "RT-DLaTGS [Internal Pos.1]" : q.queryItemValue("DTC") == "0x4060" ? "Microscope MCT [External]" : "RT-DLaTGS [Internal]")},
                  {"BMS", QString("KBr")}, {"PGN", int(num("PGN", 3))}, {"HPF", int(num("HPF", 1))},
                  {"LPF", QString::number(num("LPF", 10), 'f', 1)}, {"SON", QString("Off")}};
    SpecBlock ft;
    ft.type = specfile::kFt;
    ft.isParams = true;
    ft.params = {{"PHZ", QString("PW")}, {"APF", QString("BX")}, {"ZFF", 2}, {"HFQ", 262.0}, {"LFQ", 50.0},
                 {"PHR", num("PHR", 32)}};
    SpecBlock smp;
    smp.type = specfile::kSample;
    smp.isParams = true;
    smp.params = {{"SNM", q.queryItemValue("SNM", QUrl::FullyDecoded)}, {"SFM", q.queryItemValue("SFM", QUrl::FullyDecoded)},
                  {"CNM", q.queryItemValue("CNM", QUrl::FullyDecoded)}};
    if (kind == 2) f.blocks = {d, dp, acq};   // recorded progress files: the interferogram and acquisition only
    else f.blocks = {d, dp, ins, acq, opt, ft, smp};
    return writeSpecFile(f);
}

}  // namespace ir
