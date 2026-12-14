#include "core/sally.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QtEndian>
#include <cmath>
#include <cstring>

namespace ir {
namespace sally {

namespace {
QByteArray readAll(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return f.readAll();
}
// the entries of `dir` whose names match `pattern` (wildcards, any case)
QStringList matching(const QDir& dir, const QString& pattern) {
    QStringList out;
    const QRegularExpression re(QRegularExpression::wildcardToRegularExpression(pattern),
                                QRegularExpression::CaseInsensitiveOption);
    for (const QString& n : dir.entryList(QDir::Files)) {
        if (re.match(n).hasMatch()) out << n;
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}
}  // namespace

bool readBoardFiles(const QString& folder, const QString& bench, BoardFiles* out, QString* why, int processors, bool setupOnly) {
    BoardFiles f;
    f.folder = folder;
    const QDir dir(folder);
    if (!dir.exists()) {
        if (why) *why = QStringLiteral("The folder %1 does not exist.").arg(folder);
        return false;
    }
    QStringList missing;
    const QStringList boot = matching(dir, QStringLiteral("os2acq.t%1").arg(processors));
    if (!boot.isEmpty()) {
        f.bootName = boot.first();
        f.boot = readAll(dir.filePath(f.bootName));
    }
    if (f.boot.size() < 2 && !setupOnly) missing << QStringLiteral("os2acq.t%1").arg(processors);
    for (const QString& n : matching(dir, QStringLiteral("pci*.*"))) {
        const QByteArray b = readAll(dir.filePath(n));
        if (!firmwareVersions(b).isEmpty()) f.firmware.insert(n, b);
    }
    if (f.firmware.isEmpty() && !setupOnly) missing << QStringLiteral("PCI*.* (board firmware)");
    // the bench as set up on this PC (<bench>.nta: lists, laser wavenumber, calibration), else the plain lists (.nti)
    for (const QString& ext : {QStringLiteral(".nta"), QStringLiteral(".nti")}) {
        const QStringList opts = matching(dir, bench + ext);
        if (opts.isEmpty()) continue;
        f.optionsName = opts.first();
        f.options = readAll(dir.filePath(f.optionsName));
        if (!parseOptions(f.options).isEmpty()) break;
    }
    if (parseOptions(f.options).isEmpty()) missing << bench + QStringLiteral(".nta or ") + bench + QStringLiteral(".nti");
    if (!missing.isEmpty()) {
        if (why) *why = QStringLiteral("Not found in %1: %2.").arg(QDir::toNativeSeparators(folder), missing.join(", "));
        return false;
    }
    if (out) *out = f;
    return true;
}

QStringList firmwareVersions(const QByteArray& file) {
    // "3\r\nUIB2.08\r\nUIB2.09\r\nUIB2.10\r\nPCI66V.016\r\n:10...."
    const QList<QByteArray> lines = file.left(4096).split('\n');
    if (lines.isEmpty()) return {};
    bool ok = false;
    const int n = lines[0].trimmed().toInt(&ok);
    if (!ok || n <= 0 || n > 64 || lines.size() < n + 2) return {};
    QStringList v;
    for (int i = 1; i <= n; ++i) v << QString::fromLatin1(lines[i].trimmed());
    if (!lines[n + 2].trimmed().startsWith(':')) return {};   // then the file name, then Intel HEX
    return v;
}

QString firmwareFor(const BoardFiles& f, const QString& version) {
    for (auto it = f.firmware.cbegin(); it != f.firmware.cend(); ++it) {
        for (const QString& v : firmwareVersions(it.value())) {
            if (v.compare(version, Qt::CaseInsensitive) == 0) return it.key();
        }
    }
    return {};
}

QString benchVersion(const QString& text) {
    static const QRegularExpression re(QStringLiteral("EPR VSN\\s*=?\\s*([A-Za-z]*[0-9]+\\.[0-9]+)"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

QMap<QString, OptionList> parseOptions(const QByteArray& ini) {
    QMap<QString, OptionList> out;
    QString key;
    for (QByteArray line : ini.split('\n')) {
        line = line.trimmed();
        if (line.startsWith('[') && line.endsWith(']')) {
            key = QString::fromLatin1(line.mid(1, line.size() - 2));
            out[key];
            continue;
        }
        if (key.isEmpty()) continue;
        if (line.startsWith("ENABLED=")) {
            out[key].enabled = line.mid(8).trimmed() == "1";
        } else if (line.startsWith("VALUES=")) {
            for (const QByteArray& item : line.mid(7).split('@')) {
                QByteArray t = item;
                Option o;
                if (t.startsWith('*')) {
                    o.offered = true;
                    t = t.mid(1);
                }
                // "!code=name" (the bench's own entries); "code=name" (names added on this PC)
                if (t.startsWith('!')) t = t.mid(1);
                const int eq = t.indexOf('=');
                if (eq <= 0) continue;
                o.code = QString::fromLatin1(t.left(eq)).trimmed();
                o.name = QString::fromLatin1(t.mid(eq + 1)).trimmed();
                out[key].items << o;
            }
        }
    }
    return out;
}

LaserSetup laserSetup(const QByteArray& ini) {
    LaserSetup l;
    QString section;
    for (QByteArray line : ini.split('\n')) {
        line = line.trimmed();
        if (line.startsWith('[')) {
            section = QString::fromLatin1(line.mid(1, line.indexOf(']') - 1));
            continue;
        }
        const int eq = line.indexOf('=');
        if (eq <= 0) continue;
        const QByteArray k = line.left(eq), v = line.mid(eq + 1).trimmed();
        if (section == "INSTRUMENT" && k == "LWN") l.wavenumber = v.toDouble();
        if (section == "INSTRUMENT" && k == "ABP" && v.toInt() > 0) l.peakPosition = v.toInt();
        if (section == "CALIB") {
            bool ok = false;
            const int chn = k.toInt(&ok);
            if (ok && v.toDouble() > 1000) l.calibrated.insert(chn, v.toDouble());
        }
    }
    return l;
}

Choices offeredChoices(const QMap<QString, OptionList>& lists) {
    Choices c;
    for (auto it = lists.cbegin(); it != lists.cend(); ++it) {
        if (!it->enabled) continue;
        QVector<Choice> v;
        for (const Option& o : it->items) {
            if (o.offered) v.push_back({o.code, o.name});
        }
        if (!v.isEmpty()) c.insert(it.key(), v);
    }
    return c;
}

// ---- parameters
QByteArray encodeParams(const QVector<Param>& params) {
    QByteArray b;
    auto entry = [&](const QByteArray& name, quint16 len, qint32 v) {
        char n[4] = {0, 0, 0, 0};
        std::memcpy(n, name.constData(), size_t(qMin<qsizetype>(3, name.size())));
        b.append(n, 4);
        char h[4];
        qToLittleEndian<quint16>(0, h);
        qToLittleEndian<quint16>(len, h + 2);
        b.append(h, 4);
        if (len) {
            char w[4];
            qToLittleEndian<qint32>(v, w);
            b.append(w, 4);
        }
    };
    for (const Param& p : params) entry(p.name, 2, p.value);
    entry("END", 0, 0);
    return b;
}

QVector<Param> decodeParams(const QByteArray& b, bool* ok) {
    QVector<Param> out;
    int o = 0;
    if (ok) *ok = false;
    while (o + 8 <= b.size()) {
        const QByteArray name = QByteArray(b.constData() + o, 4).replace('\0', "");
        const quint16 len = qFromLittleEndian<quint16>(b.constData() + o + 6);
        if (name == "END") {
            if (ok) *ok = true;
            return out;
        }
        if (len != 2 || o + 12 > b.size()) return out;
        out.push_back({name, qFromLittleEndian<qint32>(b.constData() + o + 8)});
        o += 12;
    }
    return out;
}

// ---- the 152-byte parameter block
namespace {
void putI(QByteArray& b, int o, qint32 v) { qToLittleEndian<qint32>(v, b.data() + o); }
void putD(QByteArray& b, int o, double v) { std::memcpy(b.data() + o, &v, 8); }   // little-endian hosts
qint32 getI(const QByteArray& b, int o) { return qFromLittleEndian<qint32>(b.constData() + o); }
double getD(const QByteArray& b, int o) {
    double v;
    std::memcpy(&v, b.constData() + o, 8);
    return v;
}
}  // namespace

QByteArray DataHeader::encode() const {
    QByteArray b(0x98, '\0');
    putI(b, 0x00, kind); putI(b, 0x04, kind2); putI(b, 0x08, run); putI(b, 0x0c, points);
    putI(b, 0x10, w10); putI(b, 0x14, w14); putI(b, 0x18, w18); putI(b, 0x1c, w1c);
    putD(b, 0x20, laser); putD(b, 0x28, d28); putD(b, 0x30, d30); putD(b, 0x38, d38);
    putI(b, 0x40, w40); putI(b, 0x44, w44);
    putD(b, 0x48, firstX); putD(b, 0x50, lastX); putD(b, 0x58, minY); putD(b, 0x60, maxY); putD(b, 0x68, scale);
    putD(b, 0x70, d70); putD(b, 0x78, d78);
    putI(b, 0x80, w80); putI(b, 0x84, w84);
    putD(b, 0x88, d88); putD(b, 0x90, d90);
    return b;
}

bool DataHeader::decode(const QByteArray& b, DataHeader* h) {
    if (b.size() != 0x98 || !h) return false;
    h->kind = getI(b, 0x00); h->kind2 = getI(b, 0x04); h->run = getI(b, 0x08); h->points = getI(b, 0x0c);
    h->w10 = getI(b, 0x10); h->w14 = getI(b, 0x14); h->w18 = getI(b, 0x18); h->w1c = getI(b, 0x1c);
    h->laser = getD(b, 0x20); h->d28 = getD(b, 0x28); h->d30 = getD(b, 0x30); h->d38 = getD(b, 0x38);
    h->w40 = getI(b, 0x40); h->w44 = getI(b, 0x44);
    h->firstX = getD(b, 0x48); h->lastX = getD(b, 0x50); h->minY = getD(b, 0x58); h->maxY = getD(b, 0x60);
    h->scale = getD(b, 0x68); h->d70 = getD(b, 0x70); h->d78 = getD(b, 0x78);
    h->w80 = getI(b, 0x80); h->w84 = getI(b, 0x84);
    h->d88 = getD(b, 0x88); h->d90 = getD(b, 0x90);
    return true;
}


// ---- driver
namespace {
QByteArray le32(qint32 v) {
    char b[4];
    qToLittleEndian<qint32>(v, b);
    return QByteArray(b, 4);
}
}  // namespace

bool Driver::tag(quint32 t, QString* error) { return m_link->write(le32(qint32(t)), 20000, error); }
bool Driver::word(qint32 w, QString* error) { return m_link->write(le32(w), 20000, error); }
bool Driver::block(const QByteArray& b, QString* error) { return m_link->write(b, 20000, error); }
bool Driver::readWord(qint32* w, QString* error, int timeoutMs) {
    QByteArray b;
    if (!m_link->read(4, &b, timeoutMs, error)) return false;
    *w = qFromLittleEndian<qint32>(b.constData());
    return true;
}
bool Driver::readBlock(int n, QByteArray* b, QString* error, int timeoutMs) {
    return m_link->read(n, b, timeoutMs, error);
}

// transputer boot-link control bytes: 0 poke (address, word), 1 peek (address -> word)
bool Driver::peek(quint32 addr, quint32* v, QString* error) {
    QByteArray m(1, char(1));
    m += le32(qint32(addr));
    qint32 w = 0;
    if (!m_link->write(m, 2000, error) || !readWord(&w, error, 2000)) return false;
    *v = quint32(w);
    return true;
}
bool Driver::poke(quint32 addr, quint32 v, QString* error) {
    QByteArray m(1, char(0));
    m += le32(qint32(addr));
    m += le32(qint32(v));
    return m_link->write(m, 2000, error);
}
// as the vendor's link driver sizes the memory: a test word at `addr` that reads back, without changing the first megabyte
bool Driver::probe(quint32 addr, bool* present, QString* error) {
    const quint32 base = 0x800ffffc;
    quint32 keepA = 0, keepBase = 0, v = 0, b = 0;
    if (!peek(addr, &keepA, error) || !peek(base, &keepBase, error) || !poke(base, 0, error) ||
        !poke(addr, 0x1234567, error) || !peek(addr, &v, error))
        return false;
    if (v != 0x1234567) {
        *present = false;
        return poke(base, keepBase, error);
    }
    if (!peek(base, &b, error) || !poke(addr, keepA, error) || !poke(base, keepBase, error)) return false;
    *present = addr == base || b == 0;
    return true;
}

bool Driver::boot(const BoardFiles& files, QString* version, QString* error, const Note& note) {
    auto say = [&](const QString& t) { if (note) note(t); };
    if (files.boot.size() < 101) return (error && (*error = QStringLiteral("The board program is missing.")).size()), false;
    say(QStringLiteral("Resetting the interface board…"));
    if (!m_link->reset(error)) return false;
    // memory: whole megabytes from 0x80000000
    m_memoryMB = 0;
    for (int mb = 0; mb < 64; ++mb) {
        bool present = false;
        if (!probe(0x800ffffc + quint32(mb) * 0x100000u, &present, error)) return false;
        if (!present) break;
        m_memoryMB = mb + 1;
    }
    if (m_memoryMB == 0) return (error && (*error = QStringLiteral("The interface board does not answer.")).size()), false;
    say(QStringLiteral("Loading the board program…"));
    if (!m_link->write(files.boot.left(100), 2000, error) || !m_link->setLine(0x14, 0, error)) return false;
    for (int o = 100; o < files.boot.size(); o += 10000) {
        if (!m_link->write(files.boot.mid(o, 10000), 2000, error)) return false;
    }
    int flag = 0;
    if (!m_link->readLine(0x10, &flag, error)) return false;
    if (!(flag & 1)) return (error && (*error = QStringLiteral("The interface board reported an error while starting.")).size()), false;
    qint32 w = 0;
    if (!word(qint32(0xaaaaaaaa), error) || !tag(TagRun, error) || !word(m_memoryMB * 0x100000, error) ||
        !tag(TagVersion, error) || !readWord(&w, error))
        return false;
    if (quint32(w) != kBoardVersion)
        return (error && (*error = QStringLiteral("The interface board did not start its program (unexpected answer %1).")
                                       .arg(quint32(w), 8, 16, QLatin1Char('0'))).size()), false;
    QString vsn;
    if (!versionText(&vsn, error)) return false;
    const QString v = benchVersion(vsn);
    if (version) *version = v;
    const QString fw = firmwareFor(files, v);
    if (fw.isEmpty()) {
        if (error) *error = QStringLiteral("No firmware file for the bench's version %1 in %2.").arg(v.isEmpty() ? "?" : v, files.folder);
        return false;
    }
    say(QStringLiteral("Loading the bench firmware…"));
    const QByteArray f = files.firmware.value(fw);
    QByteArray status;
    if (!tag(TagFirmware, error) || !word(qint32(f.size()), error) || !block(f, error) || !m_link->setLine(0x14, 0x40, error) ||
        !tag(TagPrepare, error) || !tag(TagStatusD4, error) || !readBlock(20, &status, error) ||
        !m_link->setLine(0x14, 0, error))
        return false;
    return true;
}

bool Driver::versionText(QString* text, QString* error) {
    qint32 n = 0;
    QByteArray b;
    if (!tag(TagVsn, error) || !readWord(&n, error)) return false;
    if (n < 0 || n > 65536) return (error && (*error = QStringLiteral("Unexpected answer from the board.")).size()), false;
    if (n && !readBlock(n, &b, error)) return false;
    while (b.endsWith('\0')) b.chop(1);
    if (b.startsWith('\r')) b = b.mid(1);
    *text = QString::fromLatin1(b);
    return true;
}

bool Driver::messages(QStringList* out, QString* error) {
    qint32 n = 0;
    if (!tag(TagMessages, error) || !readWord(&n, error)) return false;
    if (n < 0 || n > 1000) return (error && (*error = QStringLiteral("Unexpected answer from the board.")).size()), false;
    for (int i = 0; i < n; ++i) {   // length (even, at most 86), text
        qint32 len = 0;
        QByteArray t;
        if (!readWord(&len, error)) return false;
        if (len < 0 || len > 4096) return (error && (*error = QStringLiteral("Unexpected answer from the board.")).size()), false;
        if (len && !readBlock(len, &t, error)) return false;
        while (t.endsWith('\0') || t.endsWith(' ')) t.chop(1);
        if (out) *out << QString::fromLatin1(t).trimmed();
    }
    return true;
}

bool Driver::benchCommand(const QString& text, QString* reply, QString* error) {
    QByteArray t = text.toLatin1() + "\r";
    t.append('\0');
    qint32 n = 0;
    QByteArray b;
    if (!tag(TagBenchCommand, error) || !word(qint32(t.size()), error) || !block(t, error) || !readWord(&n, error)) return false;
    if (n < 0 || n > 65536) return (error && (*error = QStringLiteral("Unexpected answer from the board.")).size()), false;
    if (n && !readBlock(n, &b, error)) return false;
    while (b.endsWith('\0')) b.chop(1);
    if (reply) *reply = QString::fromLatin1(b).trimmed();
    return true;
}

quint32 resultTag(quint32 bit) {
    switch (bit) {
    case BitBackground: return TagData;
    case BitInterferogram: return TagInterferogram;
    case BitSample: return TagSampleChannel;
    case BitPhase: return TagPhase;
    case BitRatio: return TagRatio;
    default: return 0;
    }
}

quint32 nextResultBit(quint32 ready) {
    // the order the board delivered them on Sally: interferogram, phase, sample, ratio; the background after 0x7b
    for (quint32 b : {BitInterferogram, BitPhase, BitSample, BitRatio, BitBackground})
        if (ready & b) return b;
    return 0;
}

bool Driver::readData(DataHeader* h, QVector<float>* y, QString* error, quint32 resultTag) {
    qint32 linkNo = 0, extra = 0, n = 0;
    QByteArray hb, data;
    if (!tag(resultTag, error) || !readWord(&linkNo, error)) return false;
    if (linkNo != 0) return (error && (*error = QStringLiteral("The result is on another processor (not supported yet).")).size()), false;
    if (!readBlock(0x98, &hb, error) || !readWord(&extra, error) || !readWord(&n, error)) return false;
    if (n < 0 || n > (1 << 22)) return (error && (*error = QStringLiteral("Unexpected answer from the board.")).size()), false;
    if (n && !readBlock(n * 4, &data, error)) return false;
    if (!DataHeader::decode(hb, h)) return false;
    y->resize(n);
    for (int i = 0; i < n; ++i) {
        const quint32 u = qFromLittleEndian<quint32>(data.constData() + 4 * i);
        float f;
        std::memcpy(&f, &u, 4);
        (*y)[i] = f;
    }
    return true;
}

QString adviceFor(const QString& m) {
    static const struct { const char* text; const char* advice; } table[] = {
        {"No pressure", "Check the compressed air or nitrogen supply to the bench."},
        {"Laser A missing", "The reference laser is not detected: check that the laser is on and warmed up."},
        {"Laser B missing", "The reference laser is not detected: check that the laser is on and warmed up."},
        {"Scanner is switched off", "Switch the scanner on at the bench."},
        {"Power on reset", "The bench was restarted; wait until it is ready, then measure again."},
        {"STEP/SCAN-mode", "The scanner is in step-scan mode; switch it back to rapid scan."},
        {"Undefined controller error", "Restart the bench; if it repeats, call the instrument responsible."},
        {"Beamsplitter not in position", "Check that the beamsplitter is seated and locked."},
        {"Beamsplitter unlocked", "Check that the beamsplitter is seated and locked."},
        {"Optics power failure", "The bench optics lost power: check the bench power supply."},
        {"adjust mode", "The scanner is (or was) in adjust mode; leave adjust mode at the bench."},
        {"too large for ADC", "The signal is too strong: lower the gain or use a smaller aperture."},
        {"missed starting point", "The scan start was missed: measure again; if it repeats, lower the scanner velocity."},
        {"Data overrun", "Data were lost: lower the scanner velocity or use a coarser resolution."},
        {"Resolution too high", "The mirror travel is too short for this resolution: choose a coarser resolution."},
        {"timeout occurred", "The bench did not answer in time: check that it is on and connected."},
        {"No answer received", "The bench did not answer: check that it is on and connected."},
        {"No internal phase modulation", "This acquisition mode is not available on this bench."},
        {"Unknown command ignored", "The bench ignored a setting it does not know."},
    };
    for (const auto& t : table)
        if (m.contains(QLatin1String(t.text), Qt::CaseInsensitive)) return QString::fromLatin1(t.advice);
    return {};
}

// ---- simulated board
BoardSimulator::BoardSimulator() = default;

bool BoardSimulator::reset(QString*) {
    m_state = Reset;
    m_in.clear();
    m_out.clear();
    m_pos = 0;
    m_pending = 0;
    m_started = false;
    return true;
}
bool BoardSimulator::setLine(int, int, QString*) { return true; }
bool BoardSimulator::readLine(int line, int* value, QString*) {
    *value = line == 0x10 ? 1 : 0;   // no error
    return true;
}
bool BoardSimulator::write(const QByteArray& bytes, int, QString*) {
    m_in += bytes;
    process();
    return true;
}
bool BoardSimulator::read(int n, QByteArray* out, int, QString* error) {
    if (m_out.size() < n) {
        if (error) *error = QStringLiteral("No answer from the board (timed out).");
        return false;
    }
    *out = m_out.left(n);
    m_out.remove(0, n);
    return true;
}
qint32 BoardSimulator::takeWord() {
    const qint32 w = qFromLittleEndian<qint32>(m_in.constData() + m_pos);
    m_pos += 4;
    return w;
}
QByteArray BoardSimulator::take(int n) {
    const QByteArray b = m_in.mid(m_pos, n);
    m_pos += n;
    return b;
}
void BoardSimulator::out(qint32 w) { m_out += le32(w); }
void BoardSimulator::outBytes(const QByteArray& b) { m_out += b; }

void BoardSimulator::process() {
    for (;;) {
        if (m_state == Reset) {
            if (!need(1)) break;
            const quint8 c = quint8(m_in[m_pos]);
            if (c == 0) {   // poke
                if (!need(9)) break;
                ++m_pos;
                const quint32 a = quint32(takeWord()), v = quint32(takeWord());
                if (a < 0x80000000u + quint32(m_memMB) * 0x100000u) m_mem[a] = v;
                continue;
            }
            if (c == 1) {   // peek
                if (!need(5)) break;
                ++m_pos;
                const quint32 a = quint32(takeWord());
                const bool there = a < 0x80000000u + quint32(m_memMB) * 0x100000u;
                out(qint32(there ? m_mem.value(a, 0) : 0xffffffffu));
                continue;
            }
            m_state = Booting;
        }
        if (m_state == Booting) {
            // the program runs once it is in; the vendor software's first words after it are 0xaaaaaaaa, 6
            const int at = m_in.indexOf(QByteArray::fromHex("aaaaaaaa06000000"), m_pos);
            if (at < 0) {
                m_pos = qMax(m_pos, int(m_in.size()) - 7);
                break;
            }
            m_pos = at + 4;
            m_state = Running;
            continue;
        }
        // running: tag + its data
        if (!m_pending) {
            if (!need(4)) break;
            m_pending = quint32(takeWord());
            if (m_pending != 0xaaaaaaaau) m_tags << QString::number(m_pending, 16);
        }
        const quint32 t = m_pending;
        bool done = true;
        switch (t) {
        case TagFirmware: {
            if (!need(4)) { done = false; break; }
            const int n = qFromLittleEndian<qint32>(m_in.constData() + m_pos);
            if (!need(4 + n)) { done = false; break; }
            takeWord();
            const QList<QByteArray> lines = take(n).split('\n');
            const int nv = lines.isEmpty() ? 0 : lines[0].trimmed().toInt();
            m_firmwareName = nv > 0 && lines.size() > nv + 1 ? QString::fromLatin1(lines[nv + 1].trimmed()) : QString();
            break;
        }
        case TagParams: {
            if (!need(4)) { done = false; break; }
            const int n = qFromLittleEndian<qint32>(m_in.constData() + m_pos);
            if (!need(4 + n)) { done = false; break; }
            takeWord();
            m_params = decodeParams(take(n));
            break;
        }
        case TagAcquisition:
            if (!need(108)) { done = false; break; }
            m_acq = take(108);
            break;
        case TagProcessing:
            if (!need(404)) { done = false; break; }
            m_proc = take(404);
            break;
        case TagDisplay:
            if (!need(48)) { done = false; break; }
            take(48);
            break;
        case TagRun: case TagMode: case TagFirmwareEnd:
            if (!need(4)) { done = false; break; }
            takeWord();
            break;
        case TagBenchCommand: {
            if (!need(4)) { done = false; break; }
            const int n = qFromLittleEndian<qint32>(m_in.constData() + m_pos);
            if (!need(4 + n)) { done = false; break; }
            takeWord();
            QByteArray c = take(n);
            while (c.endsWith('\0')) c.chop(1);
            m_benchCommands << QString::fromLatin1(c).trimmed();
            out(0);
            break;
        }
        case TagUpload: {
            // count, then the board answers one word, then the block and the table
            if (!m_started) {
                if (!need(4)) { done = false; break; }
                m_uploadCount = takeWord();
                out(0);
                m_started = true;
            }
            if (!need(0x98 + 4 * m_uploadCount)) { done = false; break; }
            take(0x98 + 4 * m_uploadCount);
            m_started = false;
            break;
        }
        case TagStartA: case TagStartB: case TagReady: case TagPrepare: case TagReset: case 0xaaaaaaaau:
        case TagStartBackground: case TagBackgroundRun: case TagBackgroundGain: case TagKeepBackground:
            if (t == TagStartA || t == TagStartBackground) {
                ++m_runs;
                m_polls = 0;
                m_aborted = false;
                m_scanned = false;
                m_waiting = 0;
                m_background = t == TagStartBackground;
            }
            if (t == TagKeepBackground && m_runs > 0 && m_scanned && m_background) m_waiting |= BitBackground;
            break;
        case TagStop:   // the current scan finishes, the result waits
            m_polls = m_pollsPerRun;
            break;
        case TagAbort:   // the run is abandoned: no result, not busy
            m_aborted = true;
            m_runs = 0;
            m_waiting = 0;
            break;
        case TagScanInfo: {
            out(0);
            QByteArray d(8, '\0');
            std::memcpy(d.data(), &m_peak, 8);
            outBytes(d);
            break;
        }
        case TagStatusD4: outBytes(QByteArray(20, '\0')); break;
        case TagVersion: out(qint32(kBoardVersion)); break;
        case TagDataReady: {
            // as on Sally: one bit at a time for the results the processing block asked for; a background's
            // single channel only after 0x7b
            if (m_runs > 0 && !m_scanned && !m_aborted) {
                if (m_polls < m_pollsPerRun) {
                    ++m_polls;
                } else {
                    m_scanned = true;
                    const quint32 asked = m_proc.size() == 404 ? qFromLittleEndian<quint32>(m_proc.constData() + 0x04) : 0;
                    m_waiting = asked & (BitInterferogram | BitPhase | BitRatio | (m_background ? 0u : quint32(BitSample)));
                    if (!(asked & (BitInterferogram | BitPhase | BitSample | BitRatio))) m_waiting = BitBackground;   // check signal
                }
            }
            out(qint32(nextResultBit(m_waiting)));
            break;
        }
        case TagBusy: out(scanning() ? 1 : 0); break;
        case TagScanCount: {
            const int scans = m_acq.size() == 108 ? qFromLittleEndian<qint32>(m_acq.constData() + 0x20) : 1;
            out(m_pollsPerRun > 0 ? qMin(scans, scans * m_polls / m_pollsPerRun) : scans);
            out(0);
            break;
        }
        case TagCounters:   // as the board program answers: 1 + helpers, then one word per processor
            // the first word is the board's state: 0x20 while scanning (seen on Sally; 0x04 idle, 0x100/0x40/0x80/0x400
            // while it transforms)
            out(4); out(scanning() ? 0x20 : 0); out(0); out(0); out(0); break;
        case TagMessages:
            if (!m_fault.isEmpty()) m_messages.prepend(m_fault);   // a simulated fault: in every answer while set
            out(qint32(m_messages.size()));
            for (const QString& m : m_messages) {
                QByteArray t = m.toLatin1();
                if (t.size() % 2) t += ' ';
                out(qint32(t.size()));
                outBytes(t);
            }
            m_messages.clear();
            break;
        case TagVsn: {
            const QByteArray v = "\rEPR VSN UIB2.09\r\n";
            out(qint32(v.size()));
            outBytes(v);
            break;
        }
        case TagData: case TagInterferogram: case TagSampleChannel: case TagPhase: case TagRatio: {
            quint32 bit = 0;
            for (quint32 b : {BitBackground, BitInterferogram, BitSample, BitPhase, BitRatio})
                if (resultTag(b) == t) bit = b;
            if (m_runs == 0 || !(m_waiting & bit)) {   // no result: as the board answers, 164 zero bytes (link 0, header, word, n = 0)
                outBytes(QByteArray(164, '\0'));
                break;
            }
            m_waiting &= ~bit;
            if (bit == BitInterferogram || bit == BitPhase) {   // not used by LibreIR: a short stand-in of the right shape
                DataHeader h;
                h.kind = h.kind2 = 8;
                h.points = bit == BitPhase ? 1024 : 2048;
                h.firstX = 0;
                h.lastX = h.points - 1;
                QByteArray y(4 * h.points, '\0');
                out(0);
                outBytes(h.encode());
                out(0);
                out(h.points);
                outBytes(y);
                if (!m_waiting && !m_background) m_runs = 0;
                break;
            }
            // a synthetic single channel over the processing block's range
            double high = 4000, low = 400, half = 7899.85;
            int fft = 8192;
            if (m_proc.size() == 404) {
                std::memcpy(&high, m_proc.constData() + 0x08, 8);
                std::memcpy(&low, m_proc.constData() + 0x10, 8);
                std::memcpy(&half, m_proc.constData() + 0x20, 8);
                fft = qFromLittleEndian<qint32>(m_proc.constData() + 0x44);
            }
            if (high <= low) {   // a gain search or check signal: the whole range (shown from 400 to 7500)
                low = 400;
                high = 7500;
            }
            const double dx = half / (fft / 2.0);
            const int i0 = int(std::floor(low / dx)), i1 = int(std::ceil(high / dx));
            DataHeader h;
            h.points = i1 - i0 + 1;
            h.laser = 2 * half;
            h.firstX = i1 * dx;
            h.lastX = i0 * dx;
            QByteArray y(4 * h.points, '\0');
            float mn = 1e30f, mx = -1e30f;
            for (int i = 0; i < h.points; ++i) {
                const double x = h.firstX - i * dx;
                double v0 = std::exp(-std::pow((x - 1900) / 1500, 2)) * (1 - 0.3 * std::exp(-std::pow((x - 2350) / 12, 2))) *
                            (1 - 0.2 * std::exp(-std::pow((x - 1600) / 30, 2)));
                if (m_sample) {   // polystyrene: absorbance bands (cm-1, A, half width)
                    static const double bands[][3] = {{698, 1.2, 6}, {756, 0.8, 5}, {1028, 0.3, 4}, {1452, 0.5, 5},
                                                      {1493, 0.7, 5}, {1601, 0.3, 4}, {2850, 0.5, 10}, {2923, 0.8, 12},
                                                      {3026, 0.6, 8}, {3060, 0.4, 8}};
                    double a = 0;
                    for (const auto& b : bands) a += b[1] * std::exp(-std::pow((x - b[0]) / b[2], 2));
                    v0 *= std::pow(10.0, -a);
                }
                const float v = float(v0);
                mn = qMin(mn, v);
                mx = qMax(mx, v);
                std::memcpy(y.data() + 4 * i, &v, 4);
            }
            h.minY = mn;
            h.maxY = mx;
            h.run = qMax(0, m_runs - 1);
            out(0);
            outBytes(h.encode());
            out(0);
            out(h.points);
            outBytes(y);
            if (!m_waiting) m_runs = 0;
            break;
        }
        default:
            break;   // unknown tags carry no data as far as LibreIR sends them
        }
        if (!done) break;
        m_pending = 0;
    }
    if (m_pos > 65536) {
        m_in.remove(0, m_pos);
        m_pos = 0;
    }
}

}  // namespace sally
}  // namespace ir
