#include "core/vertex.h"

#include "core/ft.h"
#include "core/trafficlog.h"

#include <QDateTime>
#include <QRegularExpression>
#include <QTcpSocket>
#include <QThread>
#include <QTimeZone>
#include <QUrlQuery>
#include <cmath>
#include <random>

namespace ir {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

// ======================================================================= transport

bool TcpHttpTransport::get(const QString& pq, QByteArray* body, QString* contentType, int timeoutMs, QString* error) {
    QTcpSocket s;
    s.connectToHost(m_host, m_port);
    if (!s.waitForConnected(std::min(timeoutMs, 5000)))
        return fail(error, QStringLiteral("no answer from %1:%2 (%3). Is the bench on, and this computer on its "
                                          "network (10.10.0.x)?").arg(m_host).arg(m_port).arg(s.errorString()));
    const QByteArray req = "GET " + pq.toLatin1() + " HTTP/1.1\r\nAccept: */*\r\nUser-Agent: Mozilla/4.0 (compatible; LibreIR)\r\n"
                           "Host: " + m_host.toLatin1() + "\r\nConnection: close\r\nCache-Control: no-cache\r\n\r\n";
    if (m_log) m_log->data("out", pq.toLatin1());
    s.write(req);
    s.waitForBytesWritten(2000);
    QByteArray all;
    QElapsedTimer t;
    t.start();
    qint64 need = -1, headerEnd = -1;
    while (t.elapsed() < timeoutMs) {
        if (s.bytesAvailable() == 0 && !s.waitForReadyRead(200)) {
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
    const QRegularExpression ct("Content-Type:\\s*([^\\r\\n]+)", QRegularExpression::CaseInsensitiveOption);
    if (contentType) *contentType = ct.match(head).captured(1).trimmed();
    if (m_log) {
        if (body->startsWith("\x0a\x0a\xfe\xfe")) m_log->note(QStringLiteral("OPUS file, %1 bytes").arg(body->size()));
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
        if (body->startsWith("\x0a\x0a\xfe\xfe")) m_log->note(QStringLiteral("OPUS file, %1 bytes").arg(body->size()));
        else m_log->data("in", body->left(400));
    }
    return st == 200 || fail(error, QStringLiteral("simulator: %1 for %2").arg(st).arg(pq));
}

// ======================================================================= settings, allowlist, pages

QJsonObject ScanSettings::toJson() const {
    return {{"resolution", resolution}, {"scans", scans}, {"aperture_um", apertureUm}, {"low", low}, {"high", high}};
}

ScanSettings ScanSettings::fromJson(const QJsonObject& o, const ScanSettings& b) {
    ScanSettings s = b;
    if (o.contains("resolution")) s.resolution = o["resolution"].toDouble(b.resolution);
    if (o.contains("scans")) s.scans = o["scans"].toInt(b.scans);
    if (o.contains("aperture_um")) s.apertureUm = o["aperture_um"].toInt(b.apertureUm);
    if (o.contains("aperture_mm")) s.apertureUm = int(std::lround(o["aperture_mm"].toDouble() * 1000));
    if (o.contains("low")) s.low = o["low"].toDouble(b.low);
    if (o.contains("high")) s.high = o["high"].toDouble(b.high);
    return s;
}

namespace vertex {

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


QStringList resolutions() { return {"4", "2"}; }
QList<int> apertures() { return {8000, 4000}; }

QString measureRequest(const ScanSettings& s) {
    // exactly OPUS's request (2026-12-01), with RES, APT and NSS from the settings
    return QStringLiteral("/cmd.htm?WRK=1&AMD=7&UWN=1&ITC=1&CNM=Administrator&SNM=&SFM=&DLY=0&DEL=0&RES=%1&SRC=103&LPF=10.0"
                          "&HPF=1&BMS=1&APT=0x%2&DTC=0x4020&VEL=10.0&AQM=DD&HFW=8000.000000&LFW=0.000000&PHR=32.000000"
                          "&SON=0&PGN=3&OPF=1&CMA=0&COR=1&LCL=0&LCH=32768&CHN=1&SOT=0&NSS=%3&RDX=0&FSS=0&TSR=256&GNS=1"
                          "&REP=1&DDM=0&DLR=0")
        .arg(s.resolution, 0, 'f', 6)
        .arg(QString::number(s.apertureUm, 16).toUpper().rightJustified(4, '0'))
        .arg(s.scans);
}

bool checkRequest(const QString& pq, QString* why) {
    static const QSet<QString> exact = {
        "/opuslinks.htm", "/msg.htm", "/opt_comp.htm", "/diag.htm", "/stat.htm", "/cmd.htm?WRK=8&UNI=ITC%3d1",
        "/cmd.htm?WRK=8&BRK=2",   // Stop. Never BRK=1 (Abort): OPUS crashed on the bench's answer to it
        "/cmd.htm?WRK=8&UNI=VAC%3d1", "/cmd.htm?WRK=8&UNI=VAC%3d2", "/cmd.htm?WRK=8&UNI=VAC%3d4", "/cmd.htm?WRK=8&UNI=VAC%3d5"};
    if (exact.contains(pq)) return true;
    static const QRegularExpression cfg("^/cfg\\.htm\\?UTC=\\d{9,11}&TIZ=-?\\d{1,5}&DAL=0&IAM=DCG9YQ4J$"),
        file("^/[wda]\\d{1,9}\\.0$"), wrk1("^/cmd\\.htm\\?WRK=1&.*RES=([0-9.]+)&.*APT=0x([0-9A-F]{4})&.*NSS=(\\d+)&");
    if (cfg.match(pq).hasMatch() || file.match(pq).hasMatch()) return true;
    const auto m = wrk1.match(pq);
    if (m.hasMatch()) {
        ScanSettings s;
        s.resolution = m.captured(1).toDouble();
        s.apertureUm = m.captured(2).toInt(nullptr, 16);
        s.scans = m.captured(3).toInt();
        if (!resolutions().contains(QString::number(s.resolution))) return fail(why, "resolution not seen from OPUS (4 or 2 cm-1)");
        if (!apertures().contains(s.apertureUm)) return fail(why, "aperture not seen from OPUS (8 or 4 mm)");
        if (s.scans < 1 || s.scans > 1000) return fail(why, "scans 1 to 1000");
        if (pq != measureRequest(s)) return fail(why, "not OPUS's measure request");
        return true;
    }
    return fail(why, "not a request OPUS was seen to send");
}

QMap<QString, QString> parseStatus(const QByteArray& html) {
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
    static const QRegularExpression re("(VERTEX[^<]*?SN_\\w+)");
    return re.match(QString::fromLatin1(page)).captured(1).trimmed();
}

}  // namespace vertex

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

bool VertexDriver::req(const QString& pq, QByteArray* body, QString* error, int timeoutMs, QString* type) {
    QString why;
    if (!vertex::checkRequest(pq, &why)) return fail(error, "refused (" + why + "): " + pq);
    QString t;
    return m_io->get(pq, body, type ? type : &t, timeoutMs, error);
}

bool VertexDriver::connectBench(QJsonObject* id, QString* error) {
    QByteArray b;
    if (!req("/opuslinks.htm", &b, error)) return false;
    const QString name = vertex::instrumentName(b);
    if (name.isEmpty()) return fail(error, "this does not look like a Bruker bench (no VERTEX ... SN_ in opuslinks.htm)");
    (*id)["instrument"] = name.section(" SN_", 0, 0);
    (*id)["serial"] = name.section(" SN_", 1);
    const QDateTime now = QDateTime::currentDateTime();
    if (!req(QStringLiteral("/cfg.htm?UTC=%1&TIZ=%2&DAL=0&IAM=DCG9YQ4J").arg(now.toSecsSinceEpoch()).arg(now.offsetFromUtc()), &b, error)) return false;
    if (!req("/msg.htm", &b, error)) return false;
    (*id)["message"] = QString::fromLatin1(b).remove(QRegularExpression("<[^>]*>")).simplified().section("Messages", 1).trimmed();
    if (!req("/opt_comp.htm", &b, error)) return false;
    if (!req("/diag.htm", &b, error)) return false;
    // the diagnostics page: each checked function and OK / not OK
    // On Harry each name is a link inside its cell: <TD ID=DIAG_SCN><A HREF="/diag_scan.htm">\nScanner</A></TD>
    QJsonObject diag = vertex::parseDiagnostics(b);
    (*id)["diagnostics"] = diag;
    if (!req("/cmd.htm?WRK=8&UNI=ITC%3d1", &b, error)) return false;
    return true;
}

bool VertexDriver::status(BenchStatus* st, QString* error) {
    QByteArray b;
    if (!req("/stat.htm", &b, error, 5000)) return false;
    const auto m = vertex::parseStatus(b);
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
    st->error = int(num("NERR", 0));
    st->pressureBench = num("PRESIC");
    st->pressureSample = num("PRESSM");
    st->vacuumBench = int(num("STPRESIC", -1));
    st->vacuumSample = int(num("STPRESSM", -1));
    st->flaps = int(num("STFLAPS", -1));
    return true;
}

bool VertexDriver::stopScan(QString* error) {
    QByteArray b;
    return req("/cmd.htm?WRK=8&BRK=2", &b, error);
}

bool VertexDriver::vacuum(int code, QString* error) {
    if (code != 1 && code != 2 && code != 4 && code != 5) return fail(error, "vacuum code 1, 2, 4 or 5");
    QByteArray b;
    return req(QStringLiteral("/cmd.htm?WRK=8&UNI=VAC%3d%1").arg(code), &b, error);
}

bool VertexDriver::measure(const ScanSettings& s, const Progress& progress, const std::atomic_bool& stop,
                           QByteArray* file, Spectrum* sc, QString* error) {
    BenchStatus before;
    if (!status(&before, error)) return false;
    if (before.state != "IDL" && before.state != "SET")
        return fail(error, "the bench is busy (" + before.state + "); wait or Stop");
    QByteArray b;
    if (!req(vertex::measureRequest(s), &b, error)) return false;
    if (!b.contains("Call stat.htm")) return fail(error, "the bench did not accept the measurement");
    const bool sim = m_io->isSimulated();
    QElapsedTimer t;
    t.start();
    const qint64 limitMs = qint64(60 + s.scans * 4.0 * (s.resolution < 4 ? 2 : 1)) * 1000;
    BenchStatus st;
    bool started = false;
    while (true) {
        QThread::msleep(sim ? 40 : 700);
        if (!status(&st, error)) return false;
        if (st.state != "IDL") started = true;
        if (progress) progress(std::max(0, s.scans - st.restScans), s.scans, st);
        if (stop) {
            QString e;
            stopScan(&e);
            return fail(error, "stopped");
        }
        if (st.state == "IDL" && st.resultFile.startsWith('w') && st.resultFile != before.resultFile) break;
        if (st.state == "IDL" && started && st.resultFile == before.resultFile && t.elapsed() > 3000)
            return fail(error, "the bench went idle without a result");
        if (t.elapsed() > limitMs) return fail(error, "no result in time (state " + st.state + ")");
    }
    QString type;
    if (!req("/" + st.resultFile, file, error, 30000, &type)) return false;
    OpusFile f;
    if (!parseOpus(*file, &f, error)) return false;
    const QVector<float>* ifg = f.data(opus::kSampleIfg);
    if (!ifg) return fail(error, "the result file has no interferogram");
    FtParams p;
    p.laserWavenumber = f.param("LWN").toDouble() > 0 ? f.param("LWN").toDouble() : p.laserWavenumber;
    p.csf = f.param("CSF", opus::kSampleIfgParams).toDouble() > 0 ? f.param("CSF", opus::kSampleIfgParams).toDouble() : 1.0;
    p.sweeps = f.param("AQM").toString().startsWith("DD") ? 2 : 1;
    p.low = s.low;
    p.high = s.high;
    if (!singleChannel(*ifg, p, sc, error)) return false;
    sc->meta["result_file"] = st.resultFile;
    sc->meta["resolution"] = s.resolution;
    sc->meta["scans"] = s.scans;
    sc->meta["aperture_mm"] = s.apertureUm / 1000.0;
    for (const char* k : {"SRC", "BMS", "DTC", "VEL", "INS", "SRN"})
        if (f.param(k).isValid()) sc->meta[QString::fromLatin1(k).toLower()] = f.param(k).toString();
    return true;
}

// ======================================================================= simulator

VertexSimulator::VertexSimulator() { m_clock.start(); }

static QByteArray page(const QString& title, const QString& body) {
    return QStringLiteral("<HTML><HEAD><TITLE>%1</TITLE></HEAD><BODY><H2>VERTEX 80V SN_SIM %1</H2>%2</BODY></HTML>")
        .arg(title, body).toLatin1();
}

void VertexSimulator::advanceVacuum() {}

QByteArray VertexSimulator::handle(const QString& pq, QString* type, int* status) {
    *type = "text/html";
    *status = 200;
    const double t = now();
    if (pq == "/opuslinks.htm") return page("OPUS private links", "<TABLE><TR><TD>Status</TD><TD>stat.htm</TD></TR></TABLE>");
    if (pq.startsWith("/cfg.htm")) return page("Config", "OK");
    if (pq == "/msg.htm") return page("Messages", "<P>No error</P>");
    if (pq == "/opt_comp.htm") return page("Beampath Definition", "<P>Vertex 80V (simulated)</P>");
    if (pq == "/diag.htm") {   // the structure Harry's page has (names inside links, coloured result cells)
        QString rows;
        for (const char* n : {"Scanner", "Detectors", "HeNe Laser", "IR Source", "Automation Units", "Instrument Ready"})
            rows += QStringLiteral("<TR><TD ID=DIAG_X><A HREF=\"/diag_x.htm\">\n%1</A></TD>\n<TD BGCOLOR=#8FBC8F>OK</TD></TR>\n").arg(n);
        return page("Diagnostics Page", "<FIELDSET><LEGEND><B>List of checked functions</B></LEGEND>\n<TABLE>\n" + rows +
                                        "</TABLE></FIELDSET>");
    }
    if (pq == "/stat.htm") return statPage();
    if (pq.startsWith("/cmd.htm?WRK=1&")) {
        const QUrlQuery q(pq.section('?', 1));
        m_meas.resolution = q.queryItemValue("RES").toDouble();
        m_meas.scans = q.queryItemValue("NSS").toInt();
        m_meas.apertureUm = q.queryItemValue("APT").mid(2).toInt(nullptr, 16);
        m_measuring = true;
        m_measStart = t;
        m_measDur = 0.5 + m_meas.scans * 0.841 * (m_meas.resolution < 4 ? 1.97 : 1.0);   // recorded: 8.41 s for 10 at 4 cm-1
        return "Call stat.htm";
    }
    if (pq == "/cmd.htm?WRK=8&BRK=2") {
        m_measuring = false;
        return page("EWS Menu", "");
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
        return page("EWS Menu", "");
    }
    if (pq.startsWith("/cmd.htm?WRK=8&UNI=ITC")) return page("EWS Menu", "");
    static const QRegularExpression file("^/w(\\d+)\\.0$");
    const auto m = file.match(pq);
    if (m.hasMatch() && m_files.contains(m.captured(1).toInt())) {
        *type = "opu";
        return resultFile(m.captured(1).toInt());
    }
    *status = 404;
    return "Not found";
}

QByteArray VertexSimulator::statPage() {
    const double t = now();
    QString state = "IDL";
    int scan = 0, rest = 0;
    double restTime = 0;
    if (m_measuring) {
        const double e = t - m_measStart;
        if (e >= m_measDur) {   // done: the result file appears
            m_measuring = false;
            ++m_fileNo;
            m_files[m_fileNo] = m_meas;
            m_fileSample[m_fileNo] = m_sample;
            m_result = QStringLiteral("w%1.0").arg(m_fileNo);
        } else if (e < 0.5) {
            state = "SET";
            rest = m_meas.scans;
        } else {
            state = "SCN";
            scan = std::min(m_meas.scans, int((e - 0.5) / (m_measDur - 0.5) * m_meas.scans));
            rest = m_meas.scans - scan;
            restTime = m_measDur - e;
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
    if (!m_result.isEmpty()) rows += row("Data File", "DAFI", m_result);
    rows += row("#Pressure IF Comp", "PRESIC", QString::number(std::lround(pb)));
    rows += row("#Pressure Sample Comp", "PRESSM", QString::number(std::lround(ps)));
    rows += row("#Status IF Comp", "STPRESIC", QString::number(vb));
    rows += row("#Status Sample Comp", "STPRESSM", QString::number(vs));
    rows += row("#Status Flaps", "STFLAPS", QString::number(flaps));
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
static double simAbsorbance(double w) {
    struct B { double c, a, hw; };
    static const B bands[] = {{3082, .12, 7}, {3060, .25, 7}, {3026, .38, 7}, {2923, .48, 12}, {2850, .2, 10},
                              {1601, .22, 4}, {1583, .08, 4}, {1493, .55, 5}, {1452, .5, 6}, {1069, .1, 5},
                              {1028, .18, 4}, {906, .08, 5}, {757, .65, 6}, {698, .95, 7}, {540, .3, 8}};
    double a = 0.02 + 0.08 * std::pow(w / 4000, 2);   // scattering: a baseline rising to high wavenumber, as films have
    for (const B& b : bands) a += b.a / (1 + std::pow((w - b.c) / b.hw, 2));
    return a;
}

QByteArray VertexSimulator::resultFile(int n) {
    const ScanSettings s = m_files.value(n);
    const bool sample = m_fileSample.value(n);
    const double lwn = 15799.797586;
    const int len = s.resolution < 4 ? 28950 : 14730, zpd = s.resolution < 4 ? 14487 : 7377;
    int N = 1;
    while (N < len) N <<= 1;
    const double apt = s.apertureUm >= 8000 ? 1.0 : 0.31;
    QVector<cplx> y(N, cplx(0));
    for (int k = 1; k < N / 2; ++k) {
        const double w = k * 2 * lwn / N;
        double v = simBackground(w) * apt;
        if (sample) v *= std::pow(10.0, -simAbsorbance(w));
        y[k] = v;
        y[N - k] = v;
    }
    fft(y);   // real and even: the interferogram (up to a factor)
    QVector<float> ifg(2 * len);
    std::mt19937 rng(n);
    std::normal_distribution<double> noise(0, 2e-6 / std::sqrt(std::max(1, s.scans) / 10.0));
    for (int sw = 0; sw < 2; ++sw)
        for (int i = 0; i < len; ++i) {
            const int idx = ((i - zpd) % N + N) % N;
            ifg[sw * len + i] = float(y[idx].real() + noise(rng) * N);
        }
    // scale so LibreIR's FT gives the single channel above (as for the recorded files)
    FtParams p;
    Spectrum sc;
    QString e;
    const double csf = 2.0 / std::max(1, s.scans);
    p.csf = 1;
    if (singleChannel(ifg, p, &sc, &e)) {
        double want = 0, got = 0;
        for (int i = 0; i < sc.size(); ++i) {
            double v = simBackground(sc.x[i]) * apt;
            if (sample) v *= std::pow(10.0, -simAbsorbance(sc.x[i]));
            want += v;
            got += sc.y[i];
        }
        const float k = got > 0 ? float(want / got / csf) : 1.0f;
        for (float& v : ifg) v *= k;
    }
    OpusFile f;
    OpusBlock d;
    d.type = opus::kSampleIfg;
    d.data = ifg;
    OpusBlock dp;
    dp.type = opus::kSampleIfgParams;
    dp.isParams = true;
    dp.params = {{"DPF", 1}, {"NPT", int(ifg.size())}, {"FXV", 0.0}, {"LXV", double(ifg.size() - 1)}, {"CSF", csf},
                 {"DAT", QDateTime::currentDateTime().toString("dd/MM/yyyy")},
                 {"TIM", QDateTime::currentDateTime().toString("HH:mm:ss.zzz")}, {"DXU", QString("PNT")}};
    OpusBlock ins;
    ins.type = opus::kInstrument;
    ins.isParams = true;
    ins.params = {{"INS", QString("VERTEX 80V")}, {"SRN", QString("SIM")}, {"LWN", lwn}};
    OpusBlock acq;
    acq.type = opus::kAcquisition;
    acq.isParams = true;
    acq.params = {{"NSS", s.scans}, {"RES", s.resolution}, {"AQM", QString("DD")}, {"HFW", 8000.0}, {"LFW", 0.0}};
    OpusBlock opt;
    opt.type = opus::kOptics;
    opt.isParams = true;
    opt.params = {{"APT", QStringLiteral("%1 mm").arg(s.apertureUm / 1000)}, {"SRC", QString("MIR")}, {"BMS", QString("KBr")},
                  {"DTC", QString("RT-DLaTGS [Internal Pos.1]")}, {"VEL", QString("10.0")}};
    OpusBlock ft;
    ft.type = opus::kFt;
    ft.isParams = true;
    ft.params = {{"PHR", 32.0}};
    f.blocks = {d, dp, ins, acq, opt, ft};
    return writeOpus(f);
}

}  // namespace ir
