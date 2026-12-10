#include "core/mclstage.h"

#include <QFile>
#include <QRegularExpression>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QThread>
#include <cmath>
#include <map>

namespace ir {
namespace mcl {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

QByteArray writeRegister(int reg, qint64 value) {
    QByteArray b("U");
    b += char(reg);
    b += QByteArray::number(value);
    b += '\r';
    return b;
}

QByteArray verifyRegister(int reg, qint64 value) { return writeRegister(reg + 0x40, value); }

QByteArray readRegister(int reg) {
    QByteArray b("U");
    b += char(reg + 0x40);
    b += '\r';
    return b;
}

QByteArray modeCommand(char mode) {
    QByteArray b("U");
    b += char(Mode);
    b += mode;
    b += '\r';
    return b;
}

QByteArray statusCommand() { return QByteArray("j\r"); }

bool checkCommand(const QByteArray& c, QString* why) {
    if (c == statusCommand() || c == modeCommand('r') || c == modeCommand('j')) return true;
    if (c == readRegister(PosX) || c == readRegister(PosY)) return true;
    if (c.size() < 4 || c[0] != 'U' || !c.endsWith('\r')) return fail(why, "not a stage command");
    int reg = quint8(c[1]);
    const bool verify = reg >= 0x40;
    if (verify) reg -= 0x40;
    static const QList<int> writable{TargetX, TargetY, Ramp, Speed, SpindleX, SpindleY, Resolution};
    if (!writable.contains(reg)) return fail(why, QStringLiteral("register %1 is not written").arg(reg));
    const QByteArray v = c.mid(2, c.size() - 3);
    bool ok = false;
    const qint64 n = v.toLongLong(&ok);
    if (!ok || v.isEmpty() || !QRegularExpression("^-?[0-9]{1,9}$").match(QString::fromLatin1(v)).hasMatch())
        return fail(why, "value not a number");
    if (reg != TargetX && reg != TargetY && (n < 1 || n > 100000)) return fail(why, "setting out of range");
    if ((reg == TargetX || reg == TargetY) && (n < 0 || n > 10000000)) return fail(why, "target out of range");
    return true;
}

// ---- serial port

namespace {

class SerialPort : public Port {
public:
    explicit SerialPort(const QString& name) : m_name(name) {}
    bool open(QString* e) override {
        m_port = std::make_unique<QSerialPort>();
        m_port->setPortName(m_name);
        m_port->setBaudRate(9600);
        m_port->setDataBits(QSerialPort::Data8);
        m_port->setParity(QSerialPort::NoParity);
        m_port->setStopBits(QSerialPort::TwoStop);
        m_port->setFlowControl(QSerialPort::NoFlowControl);   // CTS is watched below; RTS and DTR stay off
        if (!m_port->open(QIODevice::ReadWrite))
            return fail(e, QStringLiteral("Cannot open %1: %2").arg(m_name, m_port->errorString()));
        m_port->setRequestToSend(false);
        m_port->setDataTerminalReady(false);
        m_port->clear();
        return true;
    }
    bool send(const QByteArray& bytes, QString* e) override {
        QElapsedTimer t;
        t.start();
        while (!(m_port->pinoutSignals() & QSerialPort::ClearToSendSignal)) {
            if (t.elapsed() > 2000) return fail(e, "The stage is not ready (no CTS): check the cable and that it is on.");
            QThread::msleep(10);
        }
        m_port->clear(QSerialPort::Input);
        if (m_port->write(bytes) != bytes.size() || !m_port->waitForBytesWritten(2000))
            return fail(e, "Cannot write to the stage's port.");
        return true;
    }
    bool receive(int n, QByteArray* out, int timeoutMs) override {
        out->clear();
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < timeoutMs) {
            if (m_port->bytesAvailable() || m_port->waitForReadyRead(50)) *out += m_port->readAll();
            if (n < 0 ? out->contains('\r') : out->size() >= n) {
                if (n < 0) out->truncate(out->indexOf('\r') + 1);
                else out->truncate(n);
                return true;
            }
        }
        return false;
    }
    QString describe() const override { return QStringLiteral("stage on %1").arg(m_name); }

private:
    QString m_name;
    std::unique_ptr<QSerialPort> m_port;
};

// The simulator: registers, and a position that moves to the targets at the set speed after "run".
class SimPort : public Port {
public:
    explicit SimPort(double scale) : m_scale(scale > 0 ? scale : 1e-6) { m_clock.start(); }
    bool open(QString*) override { return true; }
    bool simulated() const override { return true; }
    QString describe() const override { return QStringLiteral("stage simulator"); }
    bool send(const QByteArray& b, QString* e) override {
        if (!b.endsWith('\r')) return fail(e, "no CR");
        advance();
        m_reply.clear();
        const QByteArray c = b.left(b.size() - 1);
        if (c == "j") {
            m_reply = QByteArray("\x00\x00\x00\x00\x00\x00", 6);
            return true;
        }
        if (c.size() < 2 || c[0] != 'U') {
            m_reply = "E unknown command\r";
            return true;
        }
        const int r = quint8(c[1]);
        const QByteArray arg = c.mid(2);
        if (r == Mode) {
            if (arg == "r") {
                m_from[0] = m_pos[0];
                m_from[1] = m_pos[1];
                m_start = m_clock.elapsed();
                m_run = true;
            } else if (arg == "j") {
                m_run = false;
            }
            return true;
        }
        if (r < 0x40) {
            m_regs[r] = arg.toLongLong();
            return true;
        }
        const int q = r - 0x40;
        qint64 v = q == PosX ? std::llround(m_pos[0]) : q == PosY ? std::llround(m_pos[1]) : m_regs[q];
        m_reply = QByteArray::number(v) + '\r';
        return true;
    }
    bool receive(int n, QByteArray* out, int) override {
        *out = m_reply;
        m_reply.clear();
        return n < 0 ? out->endsWith('\r') : out->size() >= n;
    }

private:
    void advance() {
        if (!m_run) return;
        // speed register 50 ~ 5 mm/s at 1 µm per step (a plausible figure; the real one is not known)
        const double stepsPerS = std::max<qint64>(1, m_regs[Speed] ? m_regs[Speed] : 50) * 100.0;
        const double t = (m_clock.elapsed() - m_start) / 1000.0 / m_scale;   // scale < 1: faster
        for (int i = 0; i < 2; ++i) {
            const double target = double(m_regs[i]);
            const double d = target - m_from[i];
            const double go = stepsPerS * t;
            m_pos[i] = std::abs(d) <= go ? target : m_from[i] + (d > 0 ? go : -go);
        }
        if (m_pos[0] == double(m_regs[0]) && m_pos[1] == double(m_regs[1])) m_run = false;
    }
    double m_scale;
    QElapsedTimer m_clock;
    qint64 m_start = 0;
    bool m_run = false;
    std::map<int, qint64> m_regs;
    double m_pos[2] = {0, 0}, m_from[2] = {0, 0};
    QByteArray m_reply;
};

}  // namespace

std::unique_ptr<Port> serialPort(const QString& name) { return std::make_unique<SerialPort>(name); }
std::unique_ptr<Port> simulatorPort(double timeScale) { return std::make_unique<SimPort>(timeScale); }

// ---- the stage

Stage::Stage(std::unique_ptr<Port> port, const Config& cfg) : m_port(std::move(port)), m_cfg(cfg) {}
Stage::~Stage() = default;

QStringList Stage::ports() {
    QStringList out;
    for (const QSerialPortInfo& p : QSerialPortInfo::availablePorts()) out << p.portName();
    return out;
}

Config Stage::fromIni(const QString& path, const Config& base) {
    Config c = base;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return c;
    const QString t = QString::fromLatin1(f.readAll());
    auto num = [&](const char* key, double def) {
        const auto m = QRegularExpression(QStringLiteral("<%1>\\s*([-0-9.]+)\\s*</%1>").arg(key)).match(t);
        return m.hasMatch() ? m.captured(1).toDouble() : def;
    };
    c.ramp = int(num("RAMP", c.ramp));
    c.resolution = int(num("RES", c.resolution));
    c.speed = int(num("SPEED", c.speed));
    c.spindleX = int(num("SP_X", c.spindleX));
    c.spindleY = int(num("SP_Y", c.spindleY));
    c.timeoutS = int(num("TIMEOUT", c.timeoutS));
    c.minX = num("MIN_X", c.minX);
    c.maxX = num("MAX_X", c.maxX);
    c.minY = num("MIN_Y", c.minY);
    c.maxY = num("MAX_Y", c.maxY);
    const auto p = QRegularExpression("<PORT>\\s*(COM[0-9]+)").match(t);
    if (p.hasMatch() && c.port.isEmpty()) c.port = p.captured(1);
    return c;
}

bool Stage::command(const QByteArray& cmd, int answer, QByteArray* reply, QString* e) {
    QString why;
    if (!checkCommand(cmd, &why)) {
        if (m_traffic) m_traffic("note", {}, "stage: refused (" + why + ")");
        return fail(e, "Refused a stage command (" + why + ").");
    }
    if (m_traffic) m_traffic("out", cmd, {});
    if (!m_port->send(cmd, e)) return false;
    if (answer == 0) return true;
    QByteArray r;
    const bool got = m_port->receive(answer, &r, answer > 0 ? 2000 : 1000);
    if (m_traffic && !r.isEmpty()) m_traffic("in", r, {});
    if (!got) return fail(e, "The stage does not answer.");
    if (answer < 0 && r.startsWith('E')) {
        if (r.contains("AD")) return fail(e, "The stage reached an end switch.");
        return fail(e, "The stage reports: " + QString::fromLatin1(r.trimmed()));
    }
    if (reply) *reply = r;
    return true;
}

bool Stage::write(int reg, qint64 value, QString* e) {
    if (!command(writeRegister(reg, value), 0, nullptr, e)) return false;
    QByteArray r;
    if (!command(verifyRegister(reg, value), -1, &r, e)) return false;
    if (r.trimmed().toLongLong() != value)
        return fail(e, QStringLiteral("The stage did not keep a setting (register %1: %2, read back %3).")
                           .arg(reg).arg(value).arg(QString::fromLatin1(r.trimmed())));
    return true;
}

bool Stage::open(QString* e) {
    if (!m_port->open(e)) return false;
    QByteArray s;
    // the status answer: 6 bytes (the vendor software waits for them and goes on without; so do we)
    if (!command(statusCommand(), 0, nullptr, e)) return false;
    m_port->receive(6, &s, 2000);
    if (m_traffic && !s.isEmpty()) m_traffic("in", s, {});
    m_statusHex = QString::fromLatin1(s.toHex(' '));
    if (!write(Ramp, m_cfg.ramp, e) || !write(Speed, m_cfg.speed, e) || !write(SpindleX, m_cfg.spindleX, e) ||
        !write(SpindleY, m_cfg.spindleY, e) || !write(Resolution, m_cfg.resolution, e))
        return false;
    double x, y;
    if (!where(&x, &y, e)) return false;
    m_tx = x;
    m_ty = y;
    return true;
}

bool Stage::where(double* x, double* y, QString* e) {
    QByteArray a, b;
    if (!command(readRegister(PosX), -1, &a, e) || !command(readRegister(PosY), -1, &b, e)) return false;
    bool okA, okB;
    const qint64 sx = a.trimmed().toLongLong(&okA), sy = b.trimmed().toLongLong(&okB);
    if (!okA || !okB) return fail(e, "The stage's position answer is not a number.");
    *x = sx * m_cfg.umPerStep();
    *y = sy * m_cfg.umPerStep();
    if (m_moving && std::abs(*x - m_tx) < m_cfg.umPerStep() && std::abs(*y - m_ty) < m_cfg.umPerStep()) m_moving = false;
    return true;
}

bool Stage::inLimits(double x, double y, QString* why) const {
    if (x < m_cfg.minX || x > m_cfg.maxX || y < m_cfg.minY || y > m_cfg.maxY)
        return fail(why, QStringLiteral("Outside the stage's travel (X %1-%2 µm, Y %3-%4 µm).")
                             .arg(m_cfg.minX).arg(m_cfg.maxX).arg(m_cfg.minY).arg(m_cfg.maxY));
    return true;
}

bool Stage::moveTo(double x, double y, QString* e) {
    if (!inLimits(x, y, e)) return false;
    const qint64 sx = std::llround(x / m_cfg.umPerStep()), sy = std::llround(y / m_cfg.umPerStep());
    if (!write(TargetX, sx, e) || !write(TargetY, sy, e) || !command(modeCommand('r'), 0, nullptr, e)) return false;
    m_tx = sx * m_cfg.umPerStep();
    m_ty = sy * m_cfg.umPerStep();
    m_moving = true;
    m_joystick = false;
    return true;
}

bool Stage::setJoystick(bool on, QString* e) {
    if (on) {
        if (!command(modeCommand('j'), 0, nullptr, e)) return false;
        m_joystick = true;
        m_moving = false;
        return true;
    }
    // back to remote: run to where it is now, so it does not move
    double x, y;
    if (!where(&x, &y, e)) return false;
    x = std::min(std::max(x, m_cfg.minX), m_cfg.maxX);
    y = std::min(std::max(y, m_cfg.minY), m_cfg.maxY);
    if (!moveTo(x, y, e)) return false;
    m_joystick = false;
    return true;
}

}  // namespace mcl
}  // namespace ir
