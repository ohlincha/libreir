#include "core/sallywire.h"

#include "core/ft.h"
#include "core/trafficlog.h"

#include <QDateTime>
#include <QJsonArray>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QThread>
#include <QtEndian>
#include <algorithm>
#include <cmath>

namespace ir {

namespace {
bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}
QByteArray le16(int v) {
    QByteArray b(2, 0);
    qToLittleEndian<quint16>(quint16(v), b.data());
    return b;
}
QByteArray le32(quint32 v) {
    QByteArray b(4, 0);
    qToLittleEndian<quint32>(v, b.data());
    return b;
}
}  // namespace

namespace sally {

// ======================================================================= the link adapter

AdapterWire::AdapterWire(const QString& portName) : m_name(portName) {}
AdapterWire::~AdapterWire() = default;

QStringList AdapterWire::adapters() {
    QStringList out;
    for (const QSerialPortInfo& p : QSerialPortInfo::availablePorts())
        if (p.hasVendorIdentifier()) out << p.portName();   // USB serial ports only
    return out;
}

QString AdapterWire::describe() const {
    return QStringLiteral("link adapter on %1%2").arg(m_name, m_version.isEmpty() ? QString() : " (" + m_version + ")");
}

bool AdapterWire::open(QString* error) {
    m_port = std::make_unique<QSerialPort>();
    m_port->setPortName(m_name);
    m_port->setBaudRate(115200);   // USB: the rate is not used
    if (!m_port->open(QIODevice::ReadWrite)) return fail(error, QStringLiteral("Cannot open %1: %2").arg(m_name, m_port->errorString()));
    m_port->setDataTerminalReady(true);
    m_port->clear();
    QByteArray v;
    int st = 0;
    if (!frame('V', {}, 2000, -1, &v, &st, error) || !QString::fromLatin1(v).contains("link adapter"))
        return fail(error, QStringLiteral("No link adapter answers on %1 (flash it with the LibreIR link adapter firmware).").arg(m_name));
    m_version = QString::fromLatin1(v);
    if (!frame('L', QByteArray(1, 0), 2000, 0, nullptr, &st, error)) return false;   // listen to the cable, not to itself
    return true;
}

bool AdapterWire::readExactly(int n, QByteArray* out, int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (out->size() < n) {
        const QByteArray got = m_port->read(n - out->size());
        if (!got.isEmpty()) {
            *out += got;
            continue;
        }
        const int left = timeoutMs - int(t.elapsed());
        if (left <= 0 || !m_port->waitForReadyRead(left)) return false;
    }
    return true;
}

// one frame: the answer letter is the command's in lower case, then the status (for 'V' the text's length);
// replyLen: bytes after a status 0 (-1: 'V')
bool AdapterWire::frame(char cmd, const QByteArray& payload, int timeoutMs, int replyLen, QByteArray* reply, int* status,
                        QString* error) {
    if (!m_port || !m_port->isOpen()) return fail(error, QStringLiteral("The link adapter is not open."));
    QByteArray f(1, cmd);
    f += le16(int(payload.size()));
    f += payload;
    if (m_port->write(f) != f.size() || !m_port->waitForBytesWritten(2000))
        return fail(error, QStringLiteral("Cannot write to the link adapter."));
    QByteArray head;
    if (!readExactly(2, &head, timeoutMs + 2000)) return fail(error, QStringLiteral("The link adapter does not answer."));
    if (head[0] != char(cmd | 0x20)) return fail(error, QStringLiteral("Unexpected answer from the link adapter."));
    if (replyLen < 0) {
        QByteArray t;
        if (!readExactly(quint8(head[1]), &t, 1000)) return fail(error, QStringLiteral("The link adapter does not answer."));
        if (reply) *reply = t;
        *status = 0;
        return true;
    }
    *status = quint8(head[1]);
    if (*status == 0 && replyLen > 0) {
        QByteArray b;
        if (!readExactly(replyLen, &b, timeoutMs + 2000)) return fail(error, QStringLiteral("The link adapter does not answer."));
        if (reply) *reply = b;
    }
    return true;
}

bool AdapterWire::send(const QByteArray& bytes, QString* error) {
    for (int o = 0; o < bytes.size(); o += 4096) {   // the adapter takes at most 4096 bytes per write
        int st = 0;
        if (!frame('W', bytes.mid(o, 4096), 1000, 0, nullptr, &st, error)) return false;
        if (st == 1) return fail(error, QStringLiteral("Sally did not acknowledge a byte (is the bench on, the cable in?)."));
        if (st != 0) return fail(error, QStringLiteral("The link adapter reported an error (%1).").arg(st));
    }
    return true;
}

bool AdapterWire::receive(int n, QByteArray* out, int timeoutMs, QString* error) {
    out->clear();
    while (out->size() < n) {   // the adapter sends at most 16384 bytes per answer
        const int part = qMin(n - int(out->size()), 16384);
        QByteArray b;
        int st = 0;
        if (!frame('R', le32(quint32(part)) + le16(qMin(timeoutMs, 65535)), timeoutMs, part, &b, &st, error)) return false;
        if (st == 1) return fail(error, QStringLiteral("Sally sent fewer bytes than expected."));
        if (st != 0) return fail(error, QStringLiteral("The link adapter reported an error (%1).").arg(st));
        *out += b;
    }
    return true;
}

bool AdapterWire::waiting(int* n, QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('A', {}, 1000, 4, &r, &st, error) || st != 0) return fail(error, QStringLiteral("The link adapter does not answer."));
    *n = int(qFromLittleEndian<quint32>(r.constData()));
    return true;
}

bool AdapterWire::clear(QString* error) {
    int st = 0;
    return frame('X', {}, 1000, 0, nullptr, &st, error) && (st == 0 || fail(error, QStringLiteral("The link adapter reported an error.")));
}

bool AdapterWire::pinVolts(int pin, double* volts, QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('G', QByteArray(1, char(pin)), 1000, 2, &r, &st, error)) return false;
    if (st != 0) return fail(error, QStringLiteral("The link adapter cannot read pin %1.").arg(pin));
    *volts = qFromLittleEndian<quint16>(r.constData()) / 1000.0;
    return true;
}

bool AdapterWire::errorCounts(quint32 counts[4], QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('E', {}, 1000, 16, &r, &st, error) || st != 0) return fail(error, QStringLiteral("The link adapter does not answer."));
    for (int i = 0; i < 4; ++i) counts[i] = qFromLittleEndian<quint32>(r.constData() + 4 * i);
    return true;
}

// ======================================================================= the simulated bench

WireSimulator::WireSimulator(double timeScale, double laser) : m_scale(timeScale > 0 ? timeScale : 1.0), m_laser(laser) {
    m_clock.start();
}

void WireSimulator::queue(const QByteArray& b, double delayMs) {
    const qint64 last = m_chunks.empty() ? now() : std::max(now(), m_chunks.back().readyMs);
    m_chunks.push_back({b, last + qint64(std::llround(delayMs * m_scale))});
}

bool WireSimulator::send(const QByteArray& bytes, QString*) {
    for (int i = 0; i < bytes.size(); ++i) {
        const quint8 c = quint8(bytes[i]);
        if (m_inCommand) {
            if (c == 0x0d) {
                m_inCommand = false;
                command(QString::fromLatin1(m_cmd));
            } else {
                m_cmd.append(char(c));
            }
            continue;
        }
        switch (c) {
        case 0xc8: m_inCommand = true; m_cmd.clear(); break;
        case 0xa8: queue(m_pendingReply, 1); m_pendingReply.clear(); break;
        case 0x88: queue("1\r", 0.1); break;
        case 0xd8: queue(QByteArray(1, char(0xd8)), 0.1); break;
        case 0xb0: queue("TC VSN 1.86\r\r", 0.1); break;
        case 0xe0:
            if (i + 1 < bytes.size() && quint8(bytes[i + 1]) == 0x78) {
                ++i;
                startScans();
            } else {   // stop scanning: what has not arrived yet does not come
                while (!m_chunks.empty() && m_chunks.back().readyMs > now()) m_chunks.pop_back();
            }
            break;
        default: break;   // B3 and anything else: acknowledged, nothing more
        }
    }
    return true;
}

void WireSimulator::command(const QString& text) {
    m_commands << text;
    double ms = 2;   // as recorded: VSN/TST ~2 ms, mechanical settings seconds
    QByteArray answer;
    const QString key = text.section('=', 0, 0), value = text.section('=', 1);
    if (text.contains('=')) {
        const bool changed = m_params.value(key) != value;
        if (key == "APT" && changed) ms = 7000;
        else if (key == "CHN" && changed) ms = 4000;
        else if (key == "DTC" && changed) ms = 20000;
        else if (key == "SRC" && changed) ms = 1400;
        else if (key == "SNR") ms = changed ? 10000 : 1200;
        m_params[key] = value;
        if (key == "CHK501") answer = "CHK490,22082,1,100,0";
    } else if (text == "VSN") {
        answer = "VSNI 66V/1.86";
    } else if (text == "TST") {
        answer = "TST0";
    } else if (text == "RDY") {
        answer = "RDY1";
    } else if (text == "LSO") {
        answer = "LSO0";
    }
    queue(QByteArray(1, 0), ms);
    m_pendingReply = "STA\r00\r" + (answer.isEmpty() ? QByteArray() : "ANS\r" + answer + "\r");
}

// one scan: a centreburst where the scan start puts it, the source's band shape (and a sample's bands), noise
QByteArray WireSimulator::scan(bool backward) {
    const bool full = m_params.value("XAS", "2") == "2";
    const int k = full ? 2 : 1;
    const int values = m_params.value("SCL", "2000").toInt() * k;
    const int base = m_base;
    const int zpd = std::clamp((base - m_params.value("SAS", QString::number(base - 1001)).toInt()) * k, 0, values - 1);
    const QString key = QStringLiteral("%1/%2/%3/%4").arg(values).arg(k).arg(zpd).arg(m_sample);
    if (!m_ifgCache.contains(key)) {
        int n = 1024;
        while (n < 2 * values) n *= 2;
        QVector<cplx> a(n);
        const double dnu = k * m_laser / n;   // cm-1 per bin
        for (int j = 1; j < n / 2; ++j) {
            const double nu = j * dnu;
            if (nu < 450 || nu > 5000) continue;
            double b = std::exp(-std::pow((nu - 1900) / 1400, 2)) * (1 - std::exp(-(nu - 450) / 150));
            b *= 1 - 0.25 * std::exp(-std::pow((nu - 2350) / 12, 2));   // CO2
            if (m_sample)
                for (auto [c, w, d] : {std::tuple{2920.0, 15.0, 0.6}, {2850.0, 12.0, 0.5}, {1730.0, 10.0, 0.7},
                                       {1450.0, 12.0, 0.4}, {1100.0, 25.0, 0.5}})
                    b *= 1 - d * std::exp(-std::pow((nu - c) / w, 2));
            a[j] = a[n - j] = b;
        }
        fft(a);   // real and symmetric: its transform is the interferogram, centred on point 0
        QVector<float> ifg(values);
        double peak = 0;
        for (int i = 0; i < values; ++i) {
            ifg[i] = float(a[((i - zpd) % n + n) % n].real());
            peak = std::max(peak, double(std::abs(ifg[i])));
        }
        for (float& v : ifg) v = float(v / (peak > 0 ? peak : 1));
        m_ifgCache.insert(key, ifg);
    }
    const QVector<float>& ifg = m_ifgCache[key];
    const double gain = std::pow(2.0, m_params.value("GNS", "3").toInt());
    QByteArray out(2 * ifg.size(), 0);
    for (int i = 0; i < ifg.size(); ++i) {
        m_noise = m_noise * 1664525u + 1013904223u;
        const double noise = (double((m_noise >> 8) & 0xffff) / 65536.0 - 0.5) * 24;
        const int v = int(std::clamp(std::lround(ifg[backward ? ifg.size() - 1 - i : i] * 1500 * gain + noise), -32768L, 32767L));
        qToLittleEndian<qint16>(qint16(v), out.data() + 2 * i);
    }
    return out;
}

void WireSimulator::startScans() {
    const bool both = m_params.value("SCM") == "3";   // forward-backward: a forward and a backward scan
    const int values = m_params.value("SCL", "2000").toInt() * (m_params.value("XAS", "2") == "2" ? 2 : 1);
    const double kHz = QMap<QString, double>{{"4", 5}, {"5", 7.5}, {"6", 10}, {"7", 20}, {"8", 40}}.value(m_params.value("VEL", "6"), 10);
    const double scanMs = values / (2 * kHz);   // two values per laser fringe; kHz fringes per millisecond
    ++m_scansStarted;
    queue(scan(false), 145 + scanMs);
    if (both) queue(scan(true), 150 + scanMs);
}

bool WireSimulator::receive(int n, QByteArray* out, int timeoutMs, QString* error) {
    out->clear();
    QElapsedTimer t;
    t.start();
    for (;;) {
        int ready = 0;
        for (const Chunk& c : m_chunks) {
            if (c.readyMs > now()) break;
            ready += int(c.bytes.size());
        }
        if (ready >= n) break;
        if (t.elapsed() > qint64(timeoutMs) + 50) return fail(error, QStringLiteral("Sally sent fewer bytes than expected."));
        QThread::msleep(1);
    }
    while (out->size() < n) {
        Chunk& c = m_chunks.front();
        const int take = qMin(int(c.bytes.size()), n - int(out->size()));
        *out += c.bytes.left(take);
        c.bytes.remove(0, take);
        if (c.bytes.isEmpty()) m_chunks.pop_front();
    }
    return true;
}

bool WireSimulator::waiting(int* n, QString*) {
    *n = 0;
    for (const Chunk& c : m_chunks) {
        if (c.readyMs > now()) break;
        *n += int(c.bytes.size());
    }
    return true;
}

bool WireSimulator::clear(QString*) {
    while (!m_chunks.empty() && m_chunks.front().readyMs <= now()) m_chunks.pop_front();
    return true;
}

bool WireSimulator::pinVolts(int pin, double* volts, QString*) {
    *volts = pin == 8 ? 4.6 : 5.0;
    return true;
}

}  // namespace sally

// ======================================================================= Sally through the wire

using namespace sally;

SallyWireBench::SallyWireBench(std::unique_ptr<Wire> wire, const BoardFiles& files, TrafficLog* log)
    : SallyBench(std::make_unique<BoardSimulator>(), files, log), m_wire(std::move(wire)) {
    if (auto* sim = dynamic_cast<WireSimulator*>(m_wire.get())) sim->setStartBase(m_laser.startBase());
    // no automatic gain offered: its search was never seen on the wire
    if (m_choices.contains("GNS")) {
        auto& g = m_choices["GNS"];
        g.erase(std::remove_if(g.begin(), g.end(), [](const Choice& c) { return c.code.toInt() < 0; }), g.end());
    }
}

ScanSettings SallyWireBench::defaults() const {
    ScanSettings s = SallyBench::defaults();
    s.acquisition = "DD";
    s.resolution = 4;
    s.phaseResolution = 32;
    s.scans = 8;
    s.low = 400;
    s.high = 4000;
    s.wantedHigh = 8000;
    const QString x8 = code("GNS", "8").isEmpty() ? QString() : QStringLiteral("8");
    s.gainSample = s.gainBackground = x8.isEmpty() ? 1 : 8;
    if (!code("LPF", "1").isEmpty()) s.lowPass = "1";
    s.gainSwitch = true;
    s.gainSwitchWidth = 350;
    s.phaseCorrection = "MLP";
    return s;
}

bool SallyWireBench::validate(const ScanSettings& s, QString* why) const {
    if (!SallyBench::validate(s, why)) return false;
    if (s.gainSample < 0 || s.gainBackground < 0) return fail(why, QStringLiteral("gain: choose a fixed gain (automatic gain is not available on Sally yet)"));
    return true;
}

bool SallyWireBench::simSampleIn() const {
    auto* sim = dynamic_cast<WireSimulator*>(m_wire.get());
    return sim && sim->sampleIn();
}

void SallyWireBench::setSimSample(bool in) {
    if (auto* sim = dynamic_cast<WireSimulator*>(m_wire.get())) sim->setSample(in);
}

void SallyWireBench::setSimFault(const QString& f) {
    if (!m_wire->isSimulated()) return;
    m_simFaultText = f == "warning" ? QStringLiteral("Scanner in adjust mode") : f == "error" ? QStringLiteral("Laser A missing") : QString();
}

QJsonObject SallyWireBench::healthReport() const {
    QStringList faults = m_answers;
    if (!m_simFaultText.isEmpty()) faults << m_simFaultText;
    return {{"faults", QJsonArray::fromStringList(faults)}, {"checked", QDateTime::currentDateTime().toString(Qt::ISODate)}};
}

bool SallyWireBench::checkHealth(QString* error) {
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    QString a;
    if (!command("TST", &a, error)) return false;
    m_answers.clear();
    if (a != "TST0") m_answers << QStringLiteral("Self-test: %1").arg(a);
    return true;
}

bool SallyWireBench::status(BenchStatus* st, QString*) {
    *st = BenchStatus();
    st->state = QStringLiteral("IDL");
    return true;
}

bool SallyWireBench::drain(int quietMs, QString* error) {
    QElapsedTimer quiet;
    quiet.start();
    while (quiet.elapsed() < quietMs) {
        int n = 0;
        if (!m_wire->waiting(&n, error)) return false;
        if (n > 0) {
            QByteArray junk;
            if (!m_wire->receive(n, &junk, 200, error)) return false;
            quiet.restart();
        } else {
            QThread::msleep(m_wire->isSimulated() ? 1 : 5);
        }
    }
    return true;
}

bool SallyWireBench::command(const QString& text, QString* answer, QString* error, int waitMs) {
    if (answer) answer->clear();
    int stray = 0;   // a byte left over from a scan (one 0xff was recorded after a check-signal scan) would be read as the answer
    if (!m_wire->waiting(&stray, error)) return false;
    if (stray > 0) {
        QByteArray junk;
        if (!m_wire->receive(stray, &junk, 200, error)) return false;
        if (m_log) m_log->note(QStringLiteral("Sally: %1 stray byte(s) before %2 dropped").arg(stray).arg(text));
    }
    if (m_log) m_log->data("out", text.toLatin1());
    if (!m_wire->send("\xc8" + text.toLatin1() + "\r", error)) return false;
    QByteArray done;
    if (!m_wire->receive(1, &done, waitMs, error) || done != QByteArray(1, 0))
        return fail(error, QStringLiteral("Sally did not finish %1 in time.").arg(text));
    if (!m_wire->send("\xa8", error)) return false;
    // the reply: lines ended by 0D, a character every 6 ms at worst
    QList<QByteArray> lines;
    QByteArray line;
    for (;;) {
        QByteArray c;
        const bool more = lines.size() >= 2 ? m_wire->receive(1, &c, 120, nullptr) : m_wire->receive(1, &c, 2000, error);
        if (!more) {
            if (lines.size() >= 2) break;   // STA and its status: no ANS
            return fail(error, QStringLiteral("Sally's answer to %1 is incomplete.").arg(text));
        }
        if (c[0] == '\r') {
            lines << line;
            line.clear();
            if (lines.size() >= 4) break;
        } else {
            line += c;
        }
    }
    if (m_log) m_log->data("in", lines.join('|'));
    if (lines.value(0) != "STA") return fail(error, QStringLiteral("Unexpected answer from Sally to %1.").arg(text));
    const QString status = QString::fromLatin1(lines.value(1));
    if (lines.size() >= 4 && lines[2] == "ANS" && answer) *answer = QString::fromLatin1(lines[3]);
    if (status != "00") {
        m_answers << QStringLiteral("%1: status %2").arg(text, status);
        return fail(error, QStringLiteral("Sally refused %1 (status %2).").arg(text, status));
    }
    return true;
}

bool SallyWireBench::startUp(QString* error) {
    // as the vendor software at its start (recorded 2026-12-14): B3; 88 -> "1"; D8 -> D8; E0; B0 -> "TC VSN ..."
    auto pause = [this](int ms) { QThread::msleep(m_wire->isSimulated() ? 1 : ms); };
    auto expect = [&](const QByteArray& send, const QByteArray& want, int n) {
        QByteArray got;
        if (!m_wire->send(send, error)) return false;
        if (n == 0) return true;
        if (!m_wire->receive(n, &got, 2000, error) || !got.startsWith(want))
            return fail(error, QStringLiteral("Sally's start-up answer differs from the expected one."));
        return true;
    };
    if (!m_wire->clear(error)) return false;
    if (!expect("\xb3", {}, 0)) return false;
    pause(300);
    if (!expect("\x88", "1\r", 2)) return false;
    pause(200);
    if (!expect("\xd8", "\xd8", 1)) return false;
    pause(100);
    if (!expect("\xe0", {}, 0)) return false;
    pause(100);
    if (!m_wire->send("\xb0", error)) return false;
    QByteArray v;
    while (!v.endsWith("\r\r")) {   // "TC VSN 1.86" 0D 0D
        QByteArray c;
        if (!m_wire->receive(1, &c, 2000, error) || v.size() > 80) return fail(error, QStringLiteral("Sally does not give its version."));
        v += c;
    }
    m_benchVersion = QString::fromLatin1(v.trimmed());
    if (m_log) m_log->note("Sally: " + m_benchVersion);
    return command("CHK501=0", &m_check, error);
}

bool SallyWireBench::connectBench(QJsonObject* identity, QString* error) {
    double pin8 = 0;
    if (!m_wire->pinVolts(8, &pin8, error)) return false;
    if (pin8 < 3.0) return fail(error, QStringLiteral("Sally seems to be off (no voltage on the cable). Switch the bench on."));
    if (!startUp(error)) return false;
    QString vsn;
    if (!command("VSN", &vsn, error)) return false;
    m_started = true;
    m_sent.clear();
    if (identity) *identity = {{"instrument", "Sally"}, {"version", vsn}, {"link", m_wire->describe()}, {"check", m_check}};
    return true;
}

bool SallyWireBench::tst(QString* error) {
    int good = 0;
    QElapsedTimer t;
    t.start();
    while (good < 2) {   // the vendor software: TST until TST0, then once more
        QString a;
        if (!command("TST", &a, error)) return false;
        if (a == "TST0") {
            ++good;
            continue;
        }
        good = 0;
        if (t.elapsed() > 60000) return fail(error, QStringLiteral("Sally stays busy (self-test %1).").arg(a));
        QThread::msleep(m_wire->isSimulated() ? 1 : 400);
    }
    return true;
}

QVector<QPair<QString, QString>> SallyWireBench::setup(const ScanSettings& s, bool sample, int gainCode) const {
    const bool twoSided = s.acquisition.startsWith('D');
    const bool full = fullLaser(s);
    const int k = full ? 2 : 1;
    const Geometry g = geometry(s.resolution, s.phaseResolution, twoSided, laserFor(1), m_laser.startBase(), full,
                                s.gainSwitch ? s.gainSwitchWidth : 0);
    QVector<QPair<QString, QString>> out = {
        {"APT", code("APT", QString::number(s.apertureUm))},
        {"CHN", "1"},
        {"DTC", code("DTC", QString::number(s.detector))},
        {"LPF", code("LPF", s.lowPass)},
        {"SRC", code("SRC", QString::number(s.source))},
        {"VEL", code("VEL", s.velocity)},
        {"GNS", QString::number(gainCode)},
        {"SGP", QString::number(g.switchStart / k)},
        {"SGW", QString::number(g.switchWidth / k)},
        {"XAS", full ? "2" : "4"},
        {"SAS", QString::number(g.start)}};
    if (hasChanger()) out.push_back({"SNR", QString::number(sample ? s.samplePosition : s.backgroundPosition)});
    out.push_back({"SCM", QString::number(modeWord(s.acquisition))});
    out.push_back({"SCL", QString::number(g.fringes)});
    return out;
}

QVector<QPair<QString, QString>> SallyWireBench::checkSetup(const ScanSettings& s) const {
    // as recorded: the measurement's optics, full laser, no gain switch, the scan start 1001 fringes before the peak,
    // single direction, 2000 fringes
    QVector<QPair<QString, QString>> out = setup(s, true, s.gainSample >= 0 ? code("GNS", QString::number(s.gainSample)).toInt() : 0);
    for (auto& [key, value] : out) {
        if (key == "SGP" || key == "SGW") value = "0";
        else if (key == "XAS") value = "2";
        else if (key == "SAS") value = QString::number(m_laser.startBase() - 1001);
        else if (key == "SCM") value = "4";
        else if (key == "SCL") value = "2000";
    }
    return out;
}

int SallyWireBench::valuesPerScan(const QMap<QString, QString>& sent) const {
    return sent.value("SCL").toInt() * (sent.value("XAS") == "2" ? 2 : 1);
}

double SallyWireBench::valueRate(const QString& velocity) const {
    const double kHz = velocity.toDouble();
    return 2 * (kHz > 0 ? kHz : 10) * 1000;   // two values per laser fringe
}

bool SallyWireBench::sendSettings(const QVector<QPair<QString, QString>>& list, bool force, QString* error) {
    for (const auto& [key, value] : list) {
        if (value.isEmpty()) return fail(error, QStringLiteral("Sally has no code for this %1 setting.").arg(key));
        if (!force && m_sent.value(key) == value) continue;
        QString a;
        if (!command(key + "=" + value, &a, error, 90000)) return false;
        m_sent[key] = value;
    }
    return true;
}

// the vendor software's order (recorded): the settings that changed, then the changer's position (always), the
// acquisition mode if it changed, for a background the gain switch again, then RDY, the scan length if it changed,
// and TBW
static bool prepare(SallyWireBench* b, const QVector<QPair<QString, QString>>& want, bool background,
                    QMap<QString, QString>* sent, const std::function<bool(const QVector<QPair<QString, QString>>&, bool)>& put,
                    const std::function<bool(const QString&, QString*)>& cmd) {
    Q_UNUSED(b);
    QVector<QPair<QString, QString>> first, position, mode, sw, length;
    for (const auto& p : want) {
        if (p.first == "SNR") position << p;
        else if (p.first == "SCM") mode << p;
        else if (p.first == "SCL") length << p;
        else first << p;
        if (p.first == "SGP" || p.first == "SGW") sw << p;
    }
    if (!put(first, false) || !put(position, true) || !put(mode, false)) return false;
    if (background && !position.isEmpty() && !put(sw, true)) return false;
    QString rdy;
    if (!cmd("RDY", &rdy)) return false;
    if (rdy != "RDY1") return false;
    if (!put(length, false)) return false;
    QString tbw;
    Q_UNUSED(sent);
    return cmd("TBW", &tbw);
}

bool SallyWireBench::readScan(int values, QVector<qint16>* out, int timeoutMs, QString* error) {
    QByteArray b;
    if (!m_wire->receive(2 * values, &b, timeoutMs, error)) return false;
    out->resize(values);
    for (int i = 0; i < values; ++i) (*out)[i] = qFromLittleEndian<qint16>(b.constData() + 2 * i);
    return true;
}

bool SallyWireBench::endScans(QString* error) {
    if (!m_wire->send("\xe0", error) || !drain(m_wire->isSimulated() ? 5 : 100, error)) return false;
    QString lso;
    if (!command("LSO", &lso, error)) return false;
    if (!command("SCL=2000", nullptr, error)) return false;
    m_sent["SCL"] = "2000";
    return true;
}

bool SallyWireBench::transform(const QVector<double>& forward, const QVector<double>& backward, double laser, bool fullLaser,
                               const ScanSettings& s, const FtOptions& ft, Spectrum* out, QString* error) {
    QVector<float> ifg;
    ifg.reserve(forward.size() + backward.size());
    for (double v : forward) ifg << float(v);
    for (double v : backward) ifg << float(v);
    FtParams p;
    p.laserWavenumber = fullLaser ? laser : laser / 2;   // point spacing: half a fringe with both zero crossings
    p.sweeps = backward.isEmpty() ? 1 : 2;
    p.zeroFill = ft.zeroFill;
    p.apodization = ft.apodization;
    p.low = s.low;
    p.high = s.high;
    p.csf = 1.0 / 32768;   // the raw values as a fraction of the converter's full scale
    if (!singleChannel(ifg, p, out, error)) return false;
    out->meta["instrument"] = "Sally";
    return true;
}

bool SallyWireBench::measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                             QByteArray* specFile, Spectrum* sc, QString* error) {
    if (specFile) specFile->clear();   // no spectrometer file: LibreIR computes the spectrum itself
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    m_answers.clear();
    QString why;
    if (!validate(s, &why)) return fail(error, why);
    const int gain = run.sample ? s.gainSample : s.gainBackground;
    const QString gainCode = code("GNS", QString::number(gain));
    if (gain < 0 || gainCode.isEmpty()) return fail(error, QStringLiteral("Choose a fixed gain for Sally."));
    if (!tst(error)) return false;
    const auto want = setup(s, run.sample, gainCode.toInt());
    auto put = [&](const QVector<QPair<QString, QString>>& l, bool force) { return sendSettings(l, force, error); };
    auto cmd = [&](const QString& t, QString* a) { return command(t, a, error); };
    if (!prepare(this, want, !run.sample, &m_sent, put, cmd)) {
        if (error && error->isEmpty()) *error = QStringLiteral("Sally is not ready to measure.");
        return false;
    }
    const bool full = fullLaser(s);
    const int values = valuesPerScan(m_sent);
    const int perStart = s.acquisition.endsWith('D') ? 2 : 1;   // forward-backward: two scans per E0 78
    const double rate = valueRate(s.velocity) / (full ? 1 : 2);
    const int timeoutMs = 10000 + int(1000.0 * values / rate);
    QVector<double> fwd(values, 0.0), bwd(perStart == 2 ? values : 0, 0.0);
    int nf = 0, nb = 0, done = 0;
    bool aborted = false;
    auto mean = [](const QVector<double>& sum, int n) {
        QVector<double> m(sum);
        for (double& v : m) v /= std::max(1, n);
        return m;
    };
    while (done < s.scans) {
        if (stop || (run.abort && *run.abort)) {
            aborted = run.abort && *run.abort;
            break;
        }
        if (!m_wire->clear(error) || !m_wire->send(QByteArray("\xe0\x78", 2), error)) return false;
        for (int i = 0; i < perStart && done < s.scans; ++i) {
            QVector<qint16> scan;
            if (!readScan(values, &scan, timeoutMs, error)) {
                QString ignore;
                endScans(&ignore);
                return false;
            }
            QVector<double>& sum = i == 0 ? fwd : bwd;
            for (int j = 0; j < values; ++j) sum[j] += scan[j];
            (i == 0 ? nf : nb) += 1;
            ++done;
            if (progress) {
                BenchStatus st;
                st.state = "SCN";
                st.scan = done;
                st.restScans = s.scans - done;
                progress(done, s.scans, st);
            }
        }
        if (run.live && done < s.scans) {
            Spectrum live;
            QString ignore;
            if (transform(mean(fwd, nf), nb ? mean(bwd, nb) : QVector<double>(), laserFor(1), full, s, run.ft, &live, &ignore))
                run.live(live, done);
        }
    }
    if (!endScans(error)) return false;
    if (aborted) return fail(error, QStringLiteral("aborted"));
    if (done == 0) return fail(error, QStringLiteral("stopped"));
    if (!transform(mean(fwd, nf), nb ? mean(bwd, nb) : QVector<double>(), laserFor(1), full, s, run.ft, sc, error)) return false;
    sc->title = run.sample ? QStringLiteral("Sample") : QStringLiteral("Background");
    sc->time = QDateTime::currentDateTime();
    sc->meta["scans"] = done;
    sc->meta["gain"] = gain;
    return true;
}

bool SallyWireBench::checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                                 QString* error) {
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    m_answers.clear();
    if (!tst(error)) return false;
    auto put = [&](const QVector<QPair<QString, QString>>& l, bool force) { return sendSettings(l, force, error); };
    auto cmd = [&](const QString& t, QString* a) { return command(t, a, error); };
    if (!prepare(this, checkSetup(s), false, &m_sent, put, cmd)) {
        if (error && error->isEmpty()) *error = QStringLiteral("Sally is not ready.");
        return false;
    }
    const int values = valuesPerScan(m_sent);
    const int timeoutMs = 10000 + int(1000.0 * values / valueRate(s.velocity));
    ScanSettings range = s;
    range.low = 400;
    range.high = std::min(7500.0, laserFor(1) - 1);
    for (int n = 0; !stop && (count <= 0 || n < count); ++n) {
        // as recorded: E0 78, one scan, E0 ~12 ms later, the next E0 78 0.2 s after that
        if (!m_wire->clear(error) || !m_wire->send(QByteArray("\xe0\x78", 2), error)) return false;
        QVector<qint16> scan;
        if (!readScan(values, &scan, timeoutMs, error)) return false;
        QThread::msleep(m_wire->isSimulated() ? 1 : 12);
        if (!m_wire->send("\xe0", error)) return false;
        QVector<double> ifg(values);
        int at = 0;
        for (int j = 0; j < values; ++j) {
            ifg[j] = scan[j];
            if (std::abs(scan[j]) > std::abs(scan[at])) at = j;
        }
        Spectrum sc;
        if (!transform(ifg, {}, laserFor(1), true, range, FtOptions(), &sc, error)) return false;
        sc.title = "Check signal";
        if (preview) preview(sc, std::abs(scan[at]), at);
        QThread::msleep(m_wire->isSimulated() ? 1 : 200);
    }
    return true;
}

}  // namespace ir
