#include "core/sallywire.h"

#include "core/ft.h"
#include "core/trafficlog.h"

#include <QDateTime>
#include <QJsonArray>
#include <QMutexLocker>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QSet>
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
    qToLittleEndian<quint16>(quint16(std::clamp(v, 0, 65535)), b.data());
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
    m_lost = false;
    QByteArray v;
    int st = 0;
    if (!frame('V', {}, 2000, -1, &v, &st, error) || !QString::fromLatin1(v).contains("link adapter"))
        return fail(error, QStringLiteral("No link adapter answers on %1 (flash it with the LibreIR link adapter firmware).").arg(m_name));
    m_version = QString::fromLatin1(v);
    if (!frame('L', QByteArray(1, 0), 2000, 0, nullptr, &st, error)) return false;   // listen to the cable, not to itself
    if (st != 0) return fail(error, QStringLiteral("The link adapter refused to leave its loopback test."));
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

bool AdapterWire::frame(char cmd, const QByteArray& payload, int hostWaitMs, int replyLen, QByteArray* reply, int* status,
                        QString* error) {
    if (!m_port || !m_port->isOpen() || m_lost)
        return fail(error, QStringLiteral("The link adapter is not open (connect again)."));
    QByteArray f(1, cmd);
    f += le16(int(payload.size()));
    f += payload;
    // a frame or an answer that does not go or come whole leaves the USB stream out of step: nothing more until reopened
    auto lostIt = [&]() {
        m_lost = true;
        m_port->close();
        return fail(error, QStringLiteral("The link adapter stopped answering (unplug it, plug it in and connect again)."));
    };
    if (m_port->write(f) != f.size()) return lostIt();
    QElapsedTimer w;
    w.start();
    while (m_port->bytesToWrite() > 0) {   // all of it out before waiting for the answer
        if (w.elapsed() >= 3000 || !m_port->waitForBytesWritten(int(3000 - w.elapsed()))) return lostIt();
    }
    QByteArray head;
    if (!readExactly(2, &head, hostWaitMs)) return lostIt();
    if (head[0] != char(cmd | 0x20)) return lostIt();
    if (replyLen < 0) {
        QByteArray t;
        if (!readExactly(quint8(head[1]), &t, 1000)) return lostIt();
        if (reply) *reply = t;
        *status = 0;
        return true;
    }
    *status = quint8(head[1]);
    if (*status == 0 && replyLen > 0) {
        QByteArray b;
        if (!readExactly(replyLen, &b, 5000)) return lostIt();
        if (reply) *reply = b;
    }
    return true;
}

bool AdapterWire::send(const QByteArray& bytes, QString* error) {
    for (int o = 0; o < bytes.size(); o += 4096) {   // the adapter takes at most 4096 bytes per write
        const QByteArray part = bytes.mid(o, 4096);
        int st = 0;
        // each byte acknowledged within 200 ms or the write ends with status 1
        if (!frame('W', part, 3000 + int(part.size()), 0, nullptr, &st, error)) return false;
        if (st == 1) return fail(error, QStringLiteral("Sally does not answer on the cable. Check that the bench is on and its cable is plugged into the adapter."));
        if (st != 0) return fail(error, QStringLiteral("The link adapter reported a fault (%1). Unplug it, plug it in and connect again.").arg(st));
    }
    return true;
}

bool AdapterWire::receive(int n, QByteArray* out, int timeoutMs, QString* error, bool* timedOut) {
    out->clear();
    if (timedOut) *timedOut = false;
    while (out->size() < n) {   // the adapter sends at most 16384 bytes per answer
        const int part = qMin(n - int(out->size()), 16384);
        // the adapter's wait (at most 65535 ms) runs from the last byte; bytes that came stay waiting if not enough
        // came, so a longer wait is several reads; the host allows for the stream (Sally: >= 40 kB/s) on top
        int left = std::max(0, timeoutMs);
        for (;;) {
            const int t = std::min(left, 60000);
            QByteArray b;
            int st = 0;
            // the adapter may wait t for the first byte, stream (>= 10 kB/s at the slowest velocity), then wait t again
            if (!frame('R', le32(quint32(part)) + le16(t), 2 * t + part / 10 + 5000, part, &b, &st, error)) return false;
            if (st == 0) {
                *out += b;
                break;
            }
            if (st == 1 && left > t) {
                left -= t;
                continue;
            }
            if (st == 1) {
                if (timedOut) *timedOut = true;
                return fail(error, QStringLiteral("Sally stopped answering. Check that the bench is on and the cable is in, then try again."));
            }
            return fail(error, QStringLiteral("The link adapter reported a fault (%1). Unplug it, plug it in and connect again.").arg(st));
        }
    }
    return true;
}

bool AdapterWire::waiting(int* n, QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('A', {}, 2000, 4, &r, &st, error)) return false;
    if (st != 0) return fail(error, QStringLiteral("The link adapter reported a fault (%1). Unplug it, plug it in and connect again.").arg(st));
    *n = int(qFromLittleEndian<quint32>(r.constData()));
    return true;
}

bool AdapterWire::clear(QString* error) {
    int st = 0;
    if (!frame('X', {}, 2000, 0, nullptr, &st, error)) return false;
    return st == 0 || fail(error, QStringLiteral("The link adapter reported a fault (%1). Unplug it, plug it in and connect again.").arg(st));
}

bool AdapterWire::pinVolts(int pin, double* volts, QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('G', QByteArray(1, char(pin)), 2000, 2, &r, &st, error)) return false;
    if (st != 0) return fail(error, QStringLiteral("The link adapter cannot read pin %1.").arg(pin));
    *volts = qFromLittleEndian<quint16>(r.constData()) / 1000.0;
    return true;
}

void AdapterWire::close() {
    if (m_port) m_port->close();
    m_lost = true;
}

bool AdapterWire::faults(quint64* n, QString* error) {
    quint32 c[4];
    if (!errorCounts(c, error)) return false;
    *n = quint64(c[0]) + c[1];   // broken and lost bytes
    return true;
}

bool AdapterWire::errorCounts(quint32 counts[4], QString* error) {
    QByteArray r;
    int st = 0;
    if (!frame('E', {}, 2000, 16, &r, &st, error)) return false;
    if (st != 0) return fail(error, QStringLiteral("The link adapter reported a fault (%1). Unplug it, plug it in and connect again.").arg(st));
    for (int i = 0; i < 4; ++i) counts[i] = qFromLittleEndian<quint32>(r.constData() + 4 * i);
    return true;
}

// ======================================================================= the simulated bench

WireSimulator::WireSimulator(double timeScale, double laser) : m_scale(timeScale >= 0 ? timeScale : 1.0), m_laser(laser) {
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
        if (c != 0xc8 && c != 0xa8) m_sent.append(char(c));   // the command framing left out
        if (m_pendingE0) {   // E0 at the end of the last write: 78 now makes it a start
            m_pendingE0 = false;
            if (c == 0x78) {
                startScans();
                continue;
            }
        }
        switch (c) {
        case 0xc8: m_inCommand = true; m_cmd.clear(); break;
        case 0xa8: queue(m_pendingReply, 6.0 * m_pendingReply.size()); m_pendingReply.clear(); break;
        case 0x88: queue("1\r", 0.1); break;
        case 0xd8: queue(QByteArray(1, char(0xd8)), 0.1); break;
        case 0xb0: queue("TC VSN 1.86\r\r", 0.1); break;
        case 0xe0:
            // stop scanning: what has not arrived yet does not come
            while (!m_chunks.empty() && m_chunks.back().readyMs > now()) m_chunks.pop_back();
            if (i + 1 < bytes.size() && quint8(bytes[i + 1]) == 0x78) {
                m_sent.append(char(0x78));
                ++i;
                startScans();
            } else if (i + 1 == bytes.size()) {
                m_pendingE0 = true;
            }
            break;
        default: break;   // B3 and anything else: acknowledged, nothing more
        }
    }
    return true;
}

void WireSimulator::command(const QString& text) {
    static const QSet<QString> kSettings = {"APT", "CHN", "DTC", "LPF", "SRC", "VEL", "GNS", "SGP", "SGW", "XAS",
                                            "SAS", "SNR", "SCM", "SCL", "CHK501"};
    m_commands << text;
    double ms = 2;   // as recorded: VSN/TST ~2 ms, mechanical settings seconds
    QByteArray answer, status = "00";
    const QString key = text.section('=', 0, 0), value = text.section('=', 1);
    if (text.contains('=') && kSettings.contains(key)) {
        const bool changed = m_params.value(key) != value;
        if (key == "APT" && changed) ms = 8700;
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
    } else if (text == "TBW") {
    } else {
        status = "01";   // not a command the bench was seen to take
    }
    queue(QByteArray(1, 0), ms);
    if (key == m_fault14) {   // as recorded 12-15/16: the setting's own name, then 14
        m_pendingReply = key.toLatin1() + "\r14\r";
        return;
    }
    m_pendingReply = "STA\r" + status + "\r" + (answer.isEmpty() ? QByteArray() : "ANS\r" + answer + "\r");
}

// XAS -> laser fringes per two values (2 -> 1, 4 -> 2, 6 -> 3)
static int stepOf(const QString& xas) { return xas == "6" ? 3 : xas == "4" ? 2 : 1; }

// one scan: a centreburst where the scan start puts it, the source's band shape (and a sample's bands), the gain, the
// gain switch (x8 outside its window), noise
QByteArray WireSimulator::scan(bool backward) {
    const int step = stepOf(m_params.value("XAS", "2"));   // laser fringes per two values
    const int values = m_params.value("SCL", "2000").toInt() * 2 / step;
    const int zpd = std::clamp((m_base - m_params.value("SAS", QString::number(m_base - 1001)).toInt()) * 2 / step, 0, values - 1);
    const bool sample = m_sample;
    const QString key = QStringLiteral("%1/%2/%3/%4").arg(values).arg(zpd).arg(sample).arg(step);
    if (!m_ifgCache.contains(key)) {
        int n = 1024;
        while (n < 2 * values) n *= 2;
        QVector<cplx> a(n);
        const double dnu = 2 * m_laser / step / n;   // cm-1 per bin
        for (int j = 1; j < n / 2; ++j) {
            const double nu = j * dnu;
            if (nu < 450 || nu > 5000 || nu >= m_laser / step) continue;
            double b = std::exp(-std::pow((nu - 1900) / 1400, 2)) * (1 - std::exp(-(nu - 450) / 150));
            b *= 1 - 0.25 * std::exp(-std::pow((nu - 2350) / 12, 2));   // CO2
            if (sample)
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
    const int ws = m_params.value("SGP", "0").toInt() * 2 / step, ww = m_params.value("SGW", "0").toInt() * 2 / step;
    QByteArray out(2 * ifg.size(), 0);
    for (int i = 0; i < ifg.size(); ++i) {
        const int at = backward ? int(ifg.size()) - 1 - i : i;   // the position along the scan
        const double sw = ww > 0 && (at < ws || at >= ws + ww) ? 8.0 : 1.0;
        m_noise = m_noise * 1664525u + 1013904223u;
        const double noise = (double((m_noise >> 8) & 0xffff) / 65536.0 - 0.5) * 24;
        const long v = std::lround((ifg[at] * 1500 * gain + noise / 8) * sw);
        qToLittleEndian<qint16>(qint16(std::clamp(v, -32768L, 32767L)), out.data() + 2 * i);
    }
    return out;
}

void WireSimulator::startScans() {
    const bool both = m_params.value("SCM") == "3";   // forward-backward: a forward and a backward scan
    const int fringes = m_params.value("SCL", "2000").toInt();
    const double kHz = QMap<QString, double>{{"4", 5}, {"5", 7.5}, {"6", 10}, {"7", 20}, {"8", 40}}.value(m_params.value("VEL", "6"), 10);
    const double scanMs = fringes / kHz;   // kHz laser fringes per millisecond
    ++m_scansStarted;
    if (m_cut < 100) {   // a scan that stops part-way (tests)
        const QByteArray s = scan(false);
        if (m_cut > 0) queue(s.left(int(s.size()) * m_cut / 100), 145 + scanMs * m_cut / 100);
        return;
    }
    queue(scan(false), 145 + scanMs);
    if (both) queue(scan(true), 150 + scanMs);
    if (m_stray) queue(QByteArray(1, char(0xff)), 1);   // after the scans of this start
}

bool WireSimulator::receive(int n, QByteArray* out, int timeoutMs, QString* error, bool* timedOut) {
    out->clear();
    if (timedOut) *timedOut = false;
    QElapsedTimer t;
    t.start();
    for (;;) {
        int ready = 0;
        for (const Chunk& c : m_chunks) {
            if (c.readyMs > now()) break;
            ready += int(c.bytes.size());
        }
        if (ready >= n) break;
        // the wait runs from the last byte: a chunk still on its way counts as coming (its bytes stream in)
        int coming = 0;
        bool streaming = false;
        for (const Chunk& c : m_chunks) {
            coming += int(c.bytes.size());
            if (coming >= n) {
                streaming = true;
                break;
            }
        }
        if (!streaming && t.elapsed() > qint64(timeoutMs) + 50) {
            if (timedOut) *timedOut = true;
            return fail(error, QStringLiteral("Sally stopped answering. Check that the bench is on and the cable is in, then try again."));
        }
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

namespace {
// what a bench command does, in the window's words
QString whatOf(const QString& text) {
    static const QMap<QString, QString> names = {
        {"APT", "the aperture"}, {"CHN", "the beam path"}, {"DTC", "the detector"}, {"LPF", "the low-pass filter"},
        {"SRC", "the source"}, {"VEL", "the scanner velocity"}, {"GNS", "the gain"}, {"SGP", "the gain switch"},
        {"SGW", "the gain switch"}, {"XAS", "the laser sampling"}, {"SAS", "the scan range"}, {"SCL", "the scan length"},
        {"SNR", "the sample changer"}, {"SCM", "the acquisition mode"}, {"TST", "its self-test"},
        {"RDY", "the ready check"}, {"TBW", "the start of the measurement"}, {"LSO", "the end of the scans"},
        {"VSN", "its version"}, {"CHK501", "the start-up check"}};
    return names.value(text.section('=', 0, 0), QStringLiteral("a setting"));
}
}  // namespace

bool SallyWireBench::failLog(QString* error, const QString& plain, const QString& detail) {
    if (m_log && !detail.isEmpty()) m_log->error("Sally: " + detail);
    return fail(error, plain);
}

SallyWireBench::SallyWireBench(std::unique_ptr<Wire> wire, const BoardFiles& files, TrafficLog* log)
    : SallyBench(std::make_unique<BoardSimulator>(), files, log), m_wire(std::move(wire)) {
    if (auto* sim = dynamic_cast<WireSimulator*>(m_wire.get())) sim->setStartBase(m_laser.startBase());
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
    s.gainSample = s.gainBackground = code("GNS", "8").isEmpty() ? 1 : 8;
    if (!code("LPF", "1").isEmpty()) s.lowPass = "1";
    s.gainSwitch = true;
    s.gainSwitchWidth = 350;
    s.phaseCorrection = "MLP";
    return s;
}

bool SallyWireBench::validate(const ScanSettings& s, QString* why) const {
    if (!SallyBench::validate(s, why)) return false;
    const bool full = fullLaser(s);
    const int step = laserStep(s);
    if (s.high > laserFor(1) / step)
        return fail(why, QStringLiteral("range: up to %1 cm-1 with this high limit (a high limit above %1 cm-1 extends it)").arg(int(laserFor(1) / step)));
    const Geometry g = geometry(s.resolution, s.phaseResolution, s.acquisition.startsWith('D'), laserFor(1),
                                m_laser.startBase(), step, s.gainSwitch ? s.gainSwitchWidth : 0);
    if (g.start < 0)
        return fail(why, full ? QStringLiteral("resolution: too fine for this range; choose a coarser resolution or a high limit below %1 cm-1").arg(laserFor(1) / 2, 0, 'f', 0)
                              : QStringLiteral("resolution: too fine for Sally's scanner in this mode"));
    if (s.gainSwitch && g.switchWidth > 0 && g.switchStart + g.switchWidth > g.points)
        return fail(why, QStringLiteral("gain switch: the window is wider than the scan"));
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
    QMutexLocker l(&m_healthMx);
    m_simFault = f;
    m_simFaultText = f == "warning" ? QStringLiteral("Scanner in adjust mode") : f == "error" ? QStringLiteral("Laser A missing") : QString();
}

QJsonObject SallyWireBench::healthReport() const {
    QMutexLocker l(&m_healthMx);
    QStringList faults = m_answers;
    if (!m_simFaultText.isEmpty()) faults << m_simFaultText;
    return {{"faults", QJsonArray::fromStringList(faults)},
            {"checked", m_checked.isValid() ? m_checked.toString(Qt::ISODate) : QString()}};
}

bool SallyWireBench::checkHealth(QString* error) {
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    QString a;
    if (!command("TST", &a, error)) return false;
    QMutexLocker l(&m_healthMx);
    m_answers.clear();
    if (a != "TST0") m_answers << QStringLiteral("Self-test not passed (result %1)").arg(a.mid(3));
    m_checked = QDateTime::currentDateTime();
    return true;
}

bool SallyWireBench::status(BenchStatus* st, QString*) {
    *st = BenchStatus();
    st->state = QStringLiteral("IDL");
    return true;
}

void SallyWireBench::lost(const QString& why) {
    m_started = false;
    m_sent.clear();
    m_wire->close();
    if (m_log) m_log->error("Sally: " + why + " (connect again)");
}

int SallyWireBench::switchFactor() const {
    for (const Choice& c : m_choices.value("GSG"))
        if (c.name.trimmed().compare("ON", Qt::CaseInsensitive) == 0 && c.code.toInt() > 1) return c.code.toInt();
    return 8;   // Sally's set-up file: OFF = 1, ON = 8
}

// bytes the bench sent that nobody asked for: taken and logged, with a bounded wait for quiet
bool SallyWireBench::drain(int quietMs, QString* error) {
    QElapsedTimer quiet, all;
    quiet.start();
    all.start();
    int dropped = 0;
    while (quiet.elapsed() < quietMs) {
        if (all.elapsed() > 5000)
            return failLog(error, QStringLiteral("Sally does not stop scanning. Switch the bench off and on, then connect again."), "data still coming 5 s after the stop");
        int n = 0;
        if (!m_wire->waiting(&n, error)) return false;
        if (n > 0) {
            QByteArray junk;
            if (!m_wire->receive(n, &junk, 500, error)) return false;
            dropped += n;
            quiet.restart();
        } else {
            QThread::msleep(m_wire->isSimulated() ? 1 : 5);
        }
    }
    if (dropped && m_log) m_log->note(QStringLiteral("Sally: %1 byte(s) after the scans dropped").arg(dropped));
    return true;
}

bool SallyWireBench::command(const QString& text, QString* answer, QString* error, int waitMs) {
    if (m_halted)
        return fail(error, QStringLiteral("Sally reported a fault (status 14). Switch the bench off and on, then connect again."));
    if (answer) answer->clear();
    int stray = 0;   // a byte left over from a scan (one 0xff was recorded after a check-signal scan) would be read as the answer
    if (!m_wire->waiting(&stray, error)) return false;
    if (stray > 0) {
        QByteArray junk;
        if (!m_wire->receive(stray, &junk, 500, error)) return false;
        if (m_log) m_log->note(QStringLiteral("Sally: %1 stray byte(s) before %2 dropped").arg(stray).arg(text));
    }
    if (m_log) m_log->data("out", text.toLatin1());
    if (!m_wire->send("\xc8" + text.toLatin1() + "\r", error)) return false;
    QByteArray done;
    bool late = false;
    const QString garbled = QStringLiteral("Sally's reply about %1 could not be read (the link may be disturbed). Try again; if it "
                                           "happens again, check the cable and its plugs.").arg(whatOf(text));
    if (!m_wire->receive(1, &done, waitMs, error, &late)) {
        if (!late) return false;
        return failLog(error, QStringLiteral("Sally did not finish %1 within %2 s. Check that the bench is on and shows no fault, then try again.")
                                  .arg(whatOf(text)).arg(waitMs / 1000), text + ": no completion");
    }
    if (done != QByteArray(1, 0))
        return failLog(error, garbled, QStringLiteral("%1: 0x%2 instead of the completion byte 00").arg(text).arg(quint8(done[0]), 2, 16, QChar('0')));
    if (!m_wire->send("\xa8", error)) return false;
    // the reply: STA 0D status 0D [ANS 0D reply 0D], a character every ~6 ms at worst; first is the first byte
    QElapsedTimer all;
    all.start();
    auto line = [&](QByteArray first, QByteArray* out) {
        QByteArray l = first;
        if (l == "\r") return *out = QByteArray(), true;
        for (;;) {
            QByteArray c;
            if (!m_wire->receive(1, &c, 1000, error)) return failLog(error, garbled, text + ": reply incomplete after '" + QString::fromLatin1(l) + "'");
            if (c[0] == '\r') break;
            l += c;
            if (l.size() > 128 || all.elapsed() > 10000) return failLog(error, garbled, text + ": reply too long");
        }
        *out = l;
        return true;
    };
    QByteArray sta, status, ans, reply;
    if (!line({}, &sta) || !line({}, &status)) return false;
    // the bench may answer a setting with its own name and a code instead of STA: "APT 0D 14 0D" (12-15, 12-16: APT, CHN,
    // SNR). Status 14 is a bench fault: the vendor software then refused to work too, and only switching the bench off
    // and on cleared it. We stop at once and send nothing more (Andy, 2026-12-16).
    const QByteArray key = text.section('=', 0, 0).toLatin1();
    const bool named = sta == key;
    if (sta != "STA" && !named) return failLog(error, garbled, text + ": reply began '" + QString::fromLatin1(sta) + "'");
    QByteArray next;
    bool none = false;
    if (m_wire->receive(1, &next, m_wire->isSimulated() ? 5 : 150, nullptr, &none)) {   // an ANS follows
        if (!line(next, &ans) || ans != "ANS" || !line({}, &reply))
            return failLog(error, garbled, text + ": third line '" + QString::fromLatin1(ans) + "'");
    } else if (!none) {
        return false;   // the adapter's own message
    }
    if (m_log) m_log->data("in", sta + "|" + status + (ans.isEmpty() ? QByteArray() : "|ANS|" + reply));
    if (answer) *answer = QString::fromLatin1(reply);
    if (status == "14") {
        m_halted = true;
        m_greeted.remove(m_wire->describe());   // after the bench is switched off and on: greet it again
        QMutexLocker l(&m_healthMx);
        m_answers << QStringLiteral("Bench fault (status 14)");
        l.unlock();
        return failLog(error, QStringLiteral("Sally reports a fault (status 14) and will not move %1. Nothing more is sent. "
                                             "Note the bench's display, switch the bench off and on, then connect again.").arg(whatOf(text)),
                       QStringLiteral("%1 -> status 14: halted").arg(text));
    }
    if (status != "00") {
        QMutexLocker l(&m_healthMx);
        m_answers << QStringLiteral("Refused: %1").arg(whatOf(text));
        l.unlock();
        return failLog(error, QStringLiteral("Sally refused %1. Check the setting; if it happens again, look at the bench's status lights.").arg(whatOf(text)),
                       QStringLiteral("%1 -> status %2").arg(text, QString::fromLatin1(status)));
    }
    return true;
}

bool SallyWireBench::startUp(QString* error) {
    // as the vendor software at its start (recorded 2026-12-14): B3; 88 -> "1"; D8 -> D8; E0; B0 -> "TC VSN ..."
    auto pause = [this](int ms) { QThread::msleep(m_wire->isSimulated() ? 1 : ms); };
    auto expect = [&](const QByteArray& send, const QByteArray& want) {
        if (!m_wire->send(send, error)) return false;
        if (want.isEmpty()) return true;
        QByteArray got;
        if (!m_wire->receive(int(want.size()), &got, 2000, error) || got != want)
            return failLog(error, QStringLiteral("Sally's start-up reply was not the expected one. Switch the bench off and on, then connect again."),
                           "start-up: " + send.toHex() + " -> " + got.toHex() + " (expected " + want.toHex() + ")");
        return true;
    };
    if (!m_wire->clear(error)) return false;
    if (!expect("\xb3", {})) return false;
    pause(300);
    if (!m_wire->clear(error)) return false;   // anything of a bench left scanning
    if (!expect("\x88", "1\r")) return false;
    pause(200);
    if (!expect("\xd8", "\xd8")) return false;
    pause(100);
    if (!expect("\xe0", {})) return false;
    pause(100);
    if (!m_wire->send("\xb0", error)) return false;
    QByteArray v;
    while (!v.endsWith("\r\r")) {   // "TC VSN 1.86" 0D 0D
        QByteArray c;
        if (!m_wire->receive(1, &c, 2000, error) || v.size() > 80)
            return failLog(error, QStringLiteral("Sally's start-up reply was not the expected one. Switch the bench off and on, then connect again."),
                           "start-up: version reply '" + QString::fromLatin1(v) + "'");
        v += c;
    }
    m_benchVersion = QString::fromLatin1(v.trimmed());
    if (m_log) m_log->note("Sally: " + m_benchVersion);
    if (!command("CHK501=0", &m_check, error)) return false;
    return !m_check.isEmpty() || failLog(error, QStringLiteral("Sally's start-up reply was not the expected one. Switch the bench off and on, then connect again."), "CHK501=0: no answer");
}

bool SallyWireBench::connectBench(QJsonObject* identity, QString* error) {
    m_started = false;
    m_sent.clear();
    // the bench drives one of the cable's sense lines high while it is on (12-14: pin 8 with the card; 12-15 on the
    // adapter: the line the adapter reads as pin 9, ~4.8 V, floating ~1.4 V with the cable off): either will do
    double pin8 = 0, pin9 = 0;
    if (!m_wire->pinVolts(8, &pin8, error) || !m_wire->pinVolts(9, &pin9, error)) return false;
    if (std::max(pin8, pin9) < 3.0) return fail(error, QStringLiteral("Sally seems to be off (no voltage on the cable). Switch the bench on."));
    m_halted = false;
    // the start-up exchange once per program start and adapter, as the vendor software does once per start (not at every
    // connect: 12-15/16 we sent it ~7 times a day)
    if (m_wire->isSimulated() || !m_greeted.contains(m_wire->describe())) {   // each simulator is a fresh bench
        if (!startUp(error)) return false;
        if (!m_wire->isSimulated()) m_greeted.insert(m_wire->describe());
    }
    QString vsn;
    if (!command("VSN", &vsn, error)) return false;
    if (vsn.isEmpty()) return failLog(error, QStringLiteral("Sally's start-up reply was not the expected one. Switch the bench off and on, then connect again."), "VSN: no answer");
    m_started = true;
    if (identity) *identity = {{"instrument", "Sally"}, {"version", vsn}, {"link", m_wire->describe()}, {"check", m_check}};
    return true;
}

bool SallyWireBench::tst(QString* error) {
    int good = 0;
    QElapsedTimer t;
    t.start();
    QString last;
    while (good < 2) {   // the vendor software: TST until TST0, then once more
        QString a;
        if (!command("TST", &a, error)) return false;
        if (a == "TST0") {
            ++good;
            continue;
        }
        if (!a.startsWith("TST"))
            return failLog(error, QStringLiteral("Sally's self-test reply could not be read. Try again; if it happens again, switch the bench off and on."), "TST -> " + a);
        good = 0;
        last = a;
        if (t.elapsed() > 60000) {
            QMutexLocker l(&m_healthMx);
            m_answers << QStringLiteral("Self-test not passed (result %1)").arg(a.mid(3));
            l.unlock();
            return failLog(error, QStringLiteral("Sally's self-test does not pass: the bench reports a fault or is still warming up. Check its status lights, wait and try again."),
                           "TST -> " + a + " for 60 s");
        }
        QThread::msleep(m_wire->isSimulated() ? 1 : 400);
    }
    return true;
}

QVector<QPair<QString, QString>> SallyWireBench::setup(const ScanSettings& s, bool sample, int gainCode) const {
    const int step = laserStep(s);   // laser fringes per two values: SGP/SGW are in fringes
    const Geometry g = geometry(s.resolution, s.phaseResolution, s.acquisition.startsWith('D'), laserFor(1),
                                m_laser.startBase(), step, s.gainSwitch ? s.gainSwitchWidth : 0);
    QVector<QPair<QString, QString>> out = {
        {"APT", code("APT", QString::number(s.apertureUm))},
        {"CHN", "1"},
        {"DTC", code("DTC", QString::number(s.detector))},
        {"LPF", code("LPF", s.lowPass)},
        {"SRC", code("SRC", QString::number(s.source))},
        {"VEL", code("VEL", s.velocity)},
        {"GNS", QString::number(gainCode)},
        {"SGP", QString::number(g.switchStart * step / 2)},
        {"SGW", QString::number(g.switchWidth * step / 2)},
        {"XAS", QString::number(2 * step)},
        {"SAS", QString::number(g.start)}};
    if (hasChanger()) out.push_back({"SNR", QString::number(sample ? s.samplePosition : s.backgroundPosition)});
    out.push_back({"SCM", QString::number(modeWord(s.acquisition))});
    out.push_back({"SCL", QString::number(g.fringes)});
    return out;
}

QVector<QPair<QString, QString>> SallyWireBench::checkSetup(const ScanSettings& s) const {
    // as recorded: the measurement's optics and low pass, the sample's gain and position, no gain switch, the scan
    // start 1001 fringes before the peak, single direction (SCM 4), 2000 fringes
    QVector<QPair<QString, QString>> out = setup(s, true, code("GNS", QString::number(s.gainSample)).toInt());
    for (auto& [key, value] : out) {
        if (key == "SGP" || key == "SGW") value = "0";
        else if (key == "XAS") value = "2";
        else if (key == "SAS") value = QString::number(m_laser.startBase() - 1001);
        else if (key == "SCM") value = "4";
        else if (key == "SCL") value = "2000";
    }
    return out;
}

bool SallyWireBench::put(const QString& key, const QString& value, QString* error) {
    if (value.isEmpty()) return fail(error, QStringLiteral("Sally does not offer this choice for %1.").arg(whatOf(key)));
    m_sent.remove(key);   // not known until confirmed
    m_unconfirmed = false;
    if (!command(key + "=" + value, nullptr, error, 90000)) return false;
    if (!m_unconfirmed) m_sent[key] = value;
    return true;
}

// the vendor software's order (recorded): the settings that changed, the changer's position if it changed (cable 12-15:
// never resent at the same position), the mode if it
// changed, the gain and the gain switch's window again if they were sent, RDY, the scan length if the bench has
// another, TBW
bool SallyWireBench::prepare(const QVector<QPair<QString, QString>>& want, QString* error) {
    QSet<QString> sent;
    QString position, mode, length;
    for (const auto& [key, value] : want) {
        if (key == "SNR") position = value;
        else if (key == "SCM") mode = value;
        else if (key == "SCL") length = value;
        else if (m_sent.value(key) != value) {
            if (!put(key, value, error)) return false;
            sent.insert(key);
        }
    }
    auto wanted = [&](const QString& k) {
        for (const auto& p : want)
            if (p.first == k) return p.second;
        return QString();
    };
    if (!position.isEmpty() && m_sent.value("SNR") != position && !put("SNR", position, error)) return false;
    if (!mode.isEmpty() && m_sent.value("SCM") != mode && !put("SCM", mode, error)) return false;
    if (sent.contains("GNS") && !put("GNS", wanted("GNS"), error)) return false;
    if ((sent.contains("SGP") || sent.contains("SGW")) && (!put("SGP", wanted("SGP"), error) || !put("SGW", wanted("SGW"), error)))
        return false;
    QString rdy;
    if (!command("RDY", &rdy, error)) return false;
    if (rdy != "RDY1")
        return failLog(error, QStringLiteral("Sally is not ready to measure. Wait a moment and try again; if it happens again, check the bench's status lights."), "RDY -> " + rdy);
    if (!length.isEmpty() && m_sent.value("SCL") != length && !put("SCL", length, error)) return false;
    return command("TBW", nullptr, error);
}

// E0 78, after taking any byte that came since the last scan (a 0xff was once recorded there): the bench is quiet
// between scans, so nothing of a scan can be taken here
static bool startScans(Wire* wire, TrafficLog* log, QString* error) {
    int n = 0;
    if (!wire->waiting(&n, error)) return false;
    if (n > 0) {
        QByteArray junk;
        if (!wire->receive(n, &junk, 500, error)) return false;
        if (log) log->note(QStringLiteral("Sally: %1 stray byte(s) between scans dropped").arg(n));
    }
    return wire->send(QByteArray("\xe0\x78", 2), error);
}

bool SallyWireBench::readScan(int values, QVector<qint16>* out, int timeoutMs, QString* error) {
    QByteArray b;
    bool late = false;
    if (!m_wire->receive(2 * values, &b, timeoutMs, error, &late)) {
        if (!late) return false;
        int left = 0;
        QString ignore;
        m_wire->waiting(&left, &ignore);
        const qsizetype got = b.size() + left;
        if (got == 0)
            return failLog(error, QStringLiteral("Sally sent no data after the scan started: the scanner may not be moving. Check the bench's "
                                                 "status lights, then try again."), QStringLiteral("scan: no bytes within %1 ms").arg(timeoutMs));
        return failLog(error, QStringLiteral("Sally stopped sending part-way through a scan (%1 % of it came). Check the cable and the bench, then measure again.")
                                  .arg(qRound(100.0 * double(got) / (2 * values))),
                       QStringLiteral("scan: %1 of %2 bytes, then nothing for %3 ms").arg(got).arg(2 * values).arg(timeoutMs));
    }
    out->resize(values);
    for (int i = 0; i < values; ++i) (*out)[i] = qFromLittleEndian<qint16>(b.constData() + 2 * i);
    return true;
}

bool SallyWireBench::endScans(bool longScans, QString* error) {
    // recorded: E0 ~12 ms after the last scan; after scans longer than 2000 fringes LSO (-> LSO0) and SCL=2000
    QThread::msleep(m_wire->isSimulated() ? 1 : 12);
    if (!m_wire->send("\xe0", error)) return false;
    QThread::msleep(m_wire->isSimulated() ? 1 : 100);
    if (!drain(m_wire->isSimulated() ? 5 : 50, error)) return false;
    if (!longScans) return true;
    QString lso;
    if (!command("LSO", &lso, error)) return false;
    if (lso != "LSO0") return failLog(error, QStringLiteral("Sally did not confirm the end of the scans."), "LSO -> " + lso);
    return put("SCL", "2000", error);
}

double SallyWireBench::undoGainSwitch(QVector<double>* sweep, int start, int width, double factor) {
    const int n = int(sweep->size()), guard = 4, m = std::clamp(width / 4 - guard, 4, 16);
    if (factor <= 1 || width < 2 * (m + guard) || start < m + guard || start + width + m + guard > n) return 0;
    double mean = 0;
    for (double v : *sweep) mean += v;
    mean /= n;
    auto rms = [&](int from) {
        double s = 0;
        for (int i = from; i < from + m; ++i) s += ((*sweep)[i] - mean) * ((*sweep)[i] - mean);
        return std::sqrt(s / m) + 1e-9;
    };
    // a few points away from each edge (the filter delays the step a little)
    const double left = rms(start - guard - m) / rms(start + guard), right = rms(start + width + guard) / rms(start + width - guard - m);
    const double ratio = std::max(left, right);
    if (ratio <= std::sqrt(factor)) return 0;
    for (int i = 0; i < n; ++i)
        if (i < start || i >= start + width) (*sweep)[i] = mean + ((*sweep)[i] - mean) / factor;
    return ratio;
}

double SallyWireBench::applyGainSwitch(QVector<double>* f, QVector<double>* b, int start, int width, int values) {
    // decided on the forward sweep (the backward one's window is mirrored); the same for both
    QVector<double> probe = *f;
    const double ratio = undoGainSwitch(&probe, start, width, switchFactor());
    const bool apply = ratio > 0 || m_switchSeen > 0;
    if (ratio > 0) m_switchSeen = 1;
    if (!apply) return 0;
    auto wings = [&](QVector<double>* v, int s0) {
        double mean = 0;
        for (double x : *v) mean += x;
        mean /= std::max<qsizetype>(1, v->size());
        for (int i = 0; i < v->size(); ++i)
            if (i < s0 || i >= s0 + width) (*v)[i] = mean + ((*v)[i] - mean) / switchFactor();
    };
    wings(f, start);
    if (b && !b->isEmpty()) wings(b, values - start - width);
    return ratio > 0 ? ratio : -1;   // -1: applied as seen before
}

bool SallyWireBench::transform(const QVector<double>& forward, const QVector<double>& backward, double laser, int step,
                               int zpd, double gain, const ScanSettings& s, const FtOptions& ft, Spectrum* out, QString* error) {
    if (!backward.isEmpty() && backward.size() != forward.size()) return fail(error, "the forward and backward scans differ in length");
    QVector<float> ifg;
    ifg.reserve(forward.size() + backward.size());
    for (double v : forward) ifg << float(v);
    for (double v : backward) ifg << float(v);
    FtParams p;
    p.laserWavenumber = laser / step;   // the FT takes points half a fringe apart: one per fringe is half the laser, one per 1.5 a third
    p.sweeps = backward.isEmpty() ? 1 : 2;
    p.zeroFill = ft.zeroFill;
    p.apodization = ft.apodization;
    p.low = s.low;
    p.high = s.high;
    p.zpd = zpd;
    p.csf = 1.0 / (32768.0 * std::max(1e-9, gain));   // the raw values as a fraction of full scale, per unit of gain
    if (!singleChannel(ifg, p, out, error)) return false;
    out->meta["instrument"] = "Sally";
    out->meta["laser_wavenumber"] = laser;
    return true;
}

// automatic gain, as the vendor software does it (seen on the interface card; on the cable inferred from Check
// Signal's dialogue): one single-direction scan of 2000 fringes, gain 1 (GNS=0), low pass open, no gain switch, full
// laser, the start 1001 fringes before the peak; the gain from the largest value (SallyBench::autoGain)
bool SallyWireBench::gainSearch(const ScanSettings& s, bool sample, int* gainCode, QString* error) {
    QVector<QPair<QString, QString>> want = checkSetup(s);
    for (auto& [key, value] : want) {
        if (key == "GNS") value = "0";
        else if (key == "LPF") value = code("LPF", "0").isEmpty() ? QStringLiteral("0") : code("LPF", "0");
        else if (key == "SCM") value = QString::number(modeWord(gainMode(s.acquisition)));
        else if (key == "SNR" && hasChanger()) value = QString::number(sample ? s.samplePosition : s.backgroundPosition);
    }
    if (!prepare(want, error)) {
        m_sent.clear();
        QString ignore;
        drain(50, &ignore);
        return false;
    }
    QVector<qint16> scan;
    const bool got = startScans(m_wire.get(), m_log, error) && readScan(2 * m_sent.value("SCL").toInt(), &scan, 5000, error);
    QThread::msleep(m_wire->isSimulated() ? 1 : 12);
    QString why;
    // E0 twice, ~0.1 s apart (cable 12-15)
    if (!m_wire->send("\xe0", &why) || !drain(m_wire->isSimulated() ? 5 : 100, &why) || !m_wire->send("\xe0", &why) ||
        !drain(m_wire->isSimulated() ? 5 : 100, &why)) {
        lost(why);
        return fail(error, why);
    }
    if (!got) return false;
    int peak = 0;
    for (qint16 v : scan) peak = std::max(peak, std::abs(int(v)));
    *gainCode = autoGain(peak / 32768.0, int(m_toBench.value("SGN").size()));
    if (m_log) m_log->note(QStringLiteral("Sally: gain search peak %1 -> gain step %2").arg(peak).arg(*gainCode));
    if (*gainCode < 0) return fail(error, QStringLiteral("The signal is too strong even at the lowest gain (detector overloaded): use a smaller aperture."));
    return true;
}

bool SallyWireBench::measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                             QByteArray* specFile, Spectrum* sc, QString* error) {
    if (specFile) specFile->clear();   // no spectrometer file: LibreIR computes the spectrum itself
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    {
        QMutexLocker l(&m_healthMx);
        m_answers.clear();
    }
    QString why;
    if (!validate(s, &why)) return fail(error, why);
    const int wanted = run.sample ? s.gainSample : s.gainBackground;
    auto cancelled = [&] { return stop || (run.abort && *run.abort); };
    quint64 faults0 = 0;
    if (!m_wire->faults(&faults0, error)) return false;
    if (!tst(error)) return false;
    if (cancelled()) return fail(error, run.abort && *run.abort ? QStringLiteral("aborted") : QStringLiteral("stopped"));
    int gainCode = code("GNS", QString::number(wanted)).toInt();
    if (wanted < 0 && (!gainSearch(s, run.sample, &gainCode, error) || !tst(error))) return false;   // TST again (cable 12-15)
    const double gain = std::pow(2.0, gainCode);   // the list: code n = gain 2^n
    if (!prepare(setup(s, run.sample, gainCode), error)) {
        m_sent.clear();   // not known which settings took: all of them again next time
        QString ignore;
        drain(50, &ignore);
        return false;
    }
    const int sampling = stepOf(m_sent.value("XAS"));   // laser fringes per two values
    const int values = m_sent.value("SCL").toInt() * 2 / sampling;
    const bool longScans = m_sent.value("SCL").toInt() > 2000;
    const int perStart = m_sent.value("SCM") == "3" ? 2 : 1;   // forward-backward: two scans per start
    const int zpd = (m_laser.startBase() - m_sent.value("SAS").toInt()) * 2 / sampling;
    const int switchStart = m_sent.value("SGP").toInt() * 2 / sampling, switchWidth = m_sent.value("SGW").toInt() * 2 / sampling;
    const int gapMs = 5000;   // a scan's values come every 50-100 us; the first ~0.15 s after the start
    // every way out once the bench may be scanning: E0 (and LSO, SCL=2000), and a failure there means connect again
    auto finish = [&](QString* e) {
        QString why2;
        if (!endScans(longScans, &why2)) {
            lost(why2);
            if (e) *e = QStringLiteral("%1 Connect again before the next measurement.").arg(why2);
            return false;
        }
        return true;
    };
    QVector<double> fwd(values, 0.0), bwd(values, 0.0);
    int nf = 0, nb = 0, done = 0;
    auto mean = [](const QVector<double>& sum, int n) {
        QVector<double> m(sum);
        for (double& v : m) v /= std::max(1, n);
        return m;
    };
    while (done < s.scans && (done == 0 || !cancelled())) {   // once ready, one scan at least (then E0, as recorded)
        if (!startScans(m_wire.get(), m_log, error)) {
            finish(nullptr);
            return false;
        }
        for (int i = 0; i < perStart && done < s.scans; ++i) {   // forward, then backward; E0 after a lone forward scan (recorded)
            QVector<qint16> scan;
            if (!readScan(values, &scan, gapMs, error)) {
                QString more;
                if (!finish(&more) && error) *error += " " + more;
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
            if (cancelled()) break;
        }
        if (run.live && done < s.scans && !cancelled()) {
            QVector<double> f = mean(fwd, nf), b = nb ? mean(bwd, nb) : QVector<double>();
            if (switchWidth > 0 && m_switchSeen > 0) applyGainSwitch(&f, &b, switchStart, switchWidth, values);
            Spectrum live;
            QString ignore;
            if (transform(f, b, laserFor(1), sampling, zpd, gain, s, run.ft, &live, &ignore)) run.live(live, done);
        }
    }
    if (!finish(error)) return false;
    quint64 faults1 = 0;
    if (!m_wire->faults(&faults1, error)) return false;
    if (faults1 > faults0)
        return failLog(error, QStringLiteral("Part of the data was lost on the cable, so this measurement was not kept. Measure again; if it happens again, check the cable and its plugs."),
                       QStringLiteral("%1 byte(s) broken or lost (adapter counts)").arg(faults1 - faults0));
    if (run.abort && *run.abort) return fail(error, QStringLiteral("aborted"));
    if (done == 0) return fail(error, QStringLiteral("stopped"));
    QVector<double> f = mean(fwd, nf), b = nb ? mean(bwd, nb) : QVector<double>();
    double step = 0;
    if (switchWidth > 0) {
        step = applyGainSwitch(&f, &b, switchStart, switchWidth, values);
        if (m_log) m_log->note(step > 0 ? QStringLiteral("Sally: gain switch step %1 undone").arg(step, 0, 'f', 2)
                               : step < 0 ? QStringLiteral("Sally: gain switch undone as before (no clear step in this run)")
                                          : QStringLiteral("Sally: no gain switch step found"));
    }
    if (!transform(f, b, laserFor(1), sampling, zpd, gain, s, run.ft, sc, error)) return false;
    sc->title = run.sample ? QStringLiteral("Sample") : QStringLiteral("Background");
    sc->time = QDateTime::currentDateTime();
    sc->meta["scans"] = done;
    sc->meta["gain"] = gain;
    if (wanted < 0) sc->meta["gain_found"] = true;
    if (switchWidth > 0) sc->meta["gain_switch_step"] = step;
    return true;
}

bool SallyWireBench::checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                                 QString* error) {
    if (!m_started) return fail(error, QStringLiteral("Sally is not connected."));
    {
        QMutexLocker l(&m_healthMx);
        m_answers.clear();
    }
    QString why;
    if (!validate(s, &why)) return fail(error, why);
    if (!tst(error)) return false;
    if (!prepare(checkSetup(s), error)) {
        m_sent.clear();
        QString ignore;
        drain(50, &ignore);
        return false;
    }
    const int values = 2 * m_sent.value("SCL").toInt();
    const int zpd = 2 * (m_laser.startBase() - m_sent.value("SAS").toInt());
    const double gain = std::pow(2.0, m_sent.value("GNS").toInt());
    ScanSettings range = s;
    range.low = 400;
    range.high = std::min(7500.0, laserFor(1) - 1);
    auto pause = [&](int ms) {   // in steps, so Stop is seen
        for (int t = 0; t < ms && !stop; t += 10) QThread::msleep(m_wire->isSimulated() ? 0 : 10);
    };
    bool good = true;
    for (int n = 0; !stop && (count <= 0 || n < count); ++n) {
        // as recorded: E0 78, one scan, E0 ~12 ms later, the next E0 78 0.2 s after that
        QVector<qint16> scan;
        if (!(good = startScans(m_wire.get(), m_log, error) && readScan(values, &scan, 5000, error))) break;
        QThread::msleep(m_wire->isSimulated() ? 1 : 12);
        if (!(good = m_wire->send("\xe0", error))) break;
        QVector<double> ifg(values);
        int at = 0;
        for (int j = 0; j < values; ++j) {
            ifg[j] = scan[j];
            if (std::abs(scan[j]) > std::abs(scan[at])) at = j;
        }
        Spectrum sc;
        if (!(good = transform(ifg, {}, laserFor(1), 1, zpd, gain, range, FtOptions(), &sc, error))) break;
        sc.title = "Check signal";
        if (preview) preview(sc, std::abs(scan[at]), at);
        pause(200);
    }
    // leaving: E0 once more (recorded), the bench quiet before anything else
    QString why2;
    if (!m_wire->send("\xe0", &why2) || !drain(m_wire->isSimulated() ? 5 : 100, &why2)) {
        lost(why2);
        return fail(error, (good ? QString() : (error ? *error + " " : QString())) + why2);
    }
    return good;
}

}  // namespace ir
