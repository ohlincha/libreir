#include "core/sallylink.h"

#include <QElapsedTimer>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QtEndian>

namespace ir {
namespace sally {

namespace {
bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}
QByteArray le16(int v) {
    char b[2];
    qToLittleEndian<quint16>(quint16(v), b);
    return QByteArray(b, 2);
}
QByteArray le32(int v) {
    char b[4];
    qToLittleEndian<qint32>(v, b);
    return QByteArray(b, 4);
}
}  // namespace

SerialLink::SerialLink(const QString& portName) : m_name(portName) {}
SerialLink::~SerialLink() = default;

QStringList SerialLink::adapters() {
    QStringList out;
    for (const QSerialPortInfo& p : QSerialPortInfo::availablePorts()) {
        if (p.hasVendorIdentifier()) out << p.portName();   // USB serial ports only
    }
    return out;
}

QString SerialLink::describe() const {
    return QStringLiteral("link adapter on %1%2").arg(m_name, m_version.isEmpty() ? QString() : " (" + m_version + ")");
}

bool SerialLink::open(QString* error) {
    m_port = std::make_unique<QSerialPort>();
    m_port->setPortName(m_name);
    m_port->setBaudRate(115200);   // USB: the rate is not used
    if (!m_port->open(QIODevice::ReadWrite)) return fail(error, QStringLiteral("Cannot open %1: %2").arg(m_name, m_port->errorString()));
    m_port->setDataTerminalReady(true);
    m_port->clear();
    QByteArray r;
    if (!command('V', {}, 2000, &r, -1, error)) return fail(error, QStringLiteral("No link adapter answers on %1.").arg(m_name));
    m_version = QString::fromLatin1(r);
    // the adapter finds the link's speed and which cable pin does what (a reset and a memory read per try)
    QByteArray cfg;
    QString why;
    if (!command('P', {}, 20000, &cfg, 10, &why))
        return fail(error, QStringLiteral("Sally does not answer through the link adapter on %1. Check the cable and that Sally is switched on.").arg(m_name));
    const quint32 rate = qFromLittleEndian<quint32>(cfg.constData());
    m_version += QStringLiteral(", %1 Mbit/s, data out %2, in %3, reset %4%5, analyse %6, error %7")
                     .arg(rate / 1000000)
                     .arg(int(quint8(cfg[4])))
                     .arg(int(quint8(cfg[5])))
                     .arg(int(quint8(cfg[6])))
                     .arg(quint8(cfg[9]) & 1 ? QStringLiteral(" (low)") : QString())
                     .arg(int(quint8(cfg[7])))
                     .arg(int(quint8(cfg[8])));
    return true;
}

bool SerialLink::readExactly(int n, QByteArray* out, int timeoutMs) {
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

// one command: the reply letter is the command's in lower case, then the status byte; replyLen: bytes after the
// status (-1: a length byte and that many bytes)
bool SerialLink::command(char cmd, const QByteArray& payload, int timeoutMs, QByteArray* reply, int replyLen, QString* error) {
    if (!m_port || !m_port->isOpen()) return fail(error, QStringLiteral("The link adapter is not open."));
    QByteArray frame(1, cmd);
    frame += le16(int(payload.size()));
    frame += payload;
    if (m_port->write(frame) != frame.size() || !m_port->waitForBytesWritten(2000))
        return fail(error, QStringLiteral("Cannot write to the link adapter."));
    QByteArray head;
    if (!readExactly(2, &head, timeoutMs + 1000)) return fail(error, QStringLiteral("The link adapter does not answer."));
    if (head[0] != char(cmd | 0x20)) return fail(error, QStringLiteral("Unexpected answer from the link adapter."));
    if (cmd == 'V') {   // 'v' length text
        QByteArray t;
        if (!readExactly(quint8(head[1]), &t, 1000)) return fail(error, QStringLiteral("The link adapter does not answer."));
        if (reply) *reply = t;
        return true;
    }
    const int status = quint8(head[1]);
    if (status == 1) return fail(error, QStringLiteral("No answer from the bench (link timed out)."));
    if (status != 0) return fail(error, QStringLiteral("The link adapter reported an error (%1).").arg(status));
    if (replyLen > 0) {
        QByteArray b;
        if (!readExactly(replyLen, &b, timeoutMs + 1000)) return fail(error, QStringLiteral("The link adapter does not answer."));
        if (reply) *reply = b;
    }
    return true;
}

bool SerialLink::write(const QByteArray& bytes, int timeoutMs, QString* error) {
    for (int o = 0; o < bytes.size(); o += 60000) {   // a frame carries at most 65535 bytes
        if (!command('W', bytes.mid(o, 60000), timeoutMs, nullptr, 0, error)) return false;
    }
    return true;
}

bool SerialLink::read(int n, QByteArray* out, int timeoutMs, QString* error) {
    out->clear();
    while (out->size() < n) {   // the adapter holds at most 16 KiB per answer
        const int part = qMin(n - int(out->size()), 16384);
        QByteArray b;
        if (!command('R', le32(part) + le16(qMin(timeoutMs, 65535)), timeoutMs, &b, part, error)) return false;
        *out += b;
    }
    return true;
}

bool SerialLink::setLine(int line, int value, QString* error) {
    QByteArray p;
    p.append(char(line));
    p.append(char(value));
    return command('S', p, 1000, nullptr, 0, error);
}

bool SerialLink::readLine(int line, int* value, QString* error) {
    QByteArray r;
    if (!command('G', QByteArray(1, char(line)), 1000, &r, 1, error)) return false;
    *value = quint8(r[0]);
    return true;
}

bool SerialLink::reset(QString* error) { return command('X', {}, 2000, nullptr, 0, error); }

}  // namespace sally
}  // namespace ir
