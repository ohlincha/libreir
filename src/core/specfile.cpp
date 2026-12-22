#include "core/specfile.h"

#include <QFile>
#include <QtEndian>
#include <cstring>

namespace ir {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

template <typename T> static T rd(const QByteArray& b, qsizetype off) {
    T v;
    std::memcpy(&v, b.constData() + off, sizeof(T));
    return qFromLittleEndian(v);
}

static bool looksLikeParams(const QByteArray& b, qsizetype off, qsizetype len) {
    if (len < 8 || off + 4 > b.size()) return false;
    for (int i = 0; i < 3; ++i) {
        const char c = b[off + i];
        if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return false;
    }
    return b[off + 3] == '\0' && b[off] >= 'A' && b[off] <= 'Z';
}

bool parseSpecFile(const QByteArray& b, SpecFile* out, QString* error) {
    if (b.size() < 24 || rd<quint32>(b, 0) != 0xfefe0a0a) return fail(error, "not a spectrometer file (no 0a0afefe header)");
    const quint32 dir = rd<quint32>(b, 12), count = rd<quint32>(b, 20);
    if (dir + qint64(count) * 12 > b.size()) return fail(error, "spectrometer file: directory past the end");
    out->blocks.clear();
    for (quint32 i = 0; i < count; ++i) {
        // The top byte holds flags (files saved on the Sally PC have 0x40 there; the bench's own files have 0)
        const quint32 type = rd<quint32>(b, dir + 12 * i) & 0x00ffffff, words = rd<quint32>(b, dir + 12 * i + 4),
                      off = rd<quint32>(b, dir + 12 * i + 8);
        const qint64 len = qint64(words) * 4;
        if (type == 0 || type == 0x3400 || off + len > b.size()) continue;   // unused / the directory / truncated
        SpecBlock blk;
        blk.type = type;
        if (looksLikeParams(b, off, len)) {
            blk.isParams = true;
            qint64 p = off;
            while (p + 8 <= off + len) {
                const QString key = QString::fromLatin1(b.mid(p, 3));
                if (key == "END") break;
                const quint16 t = rd<quint16>(b, p + 4), size = rd<quint16>(b, p + 6);
                const qint64 vlen = qint64(size) * 2;
                if (p + 8 + vlen > b.size()) break;
                QVariant v;
                if (t == 0 && vlen >= 4) v = rd<qint32>(b, p + 8);
                else if (t == 1 && vlen >= 8) v = rd<double>(b, p + 8);
                else {
                    QByteArray s = b.mid(p + 8, vlen);
                    const int z = s.indexOf('\0');
                    v = QString::fromLatin1(z >= 0 ? s.left(z) : s);
                }
                blk.params[key] = v;
                p += 8 + vlen;
            }
        } else {
            blk.data.resize(int(len / 4));
            for (int k = 0; k < blk.data.size(); ++k) blk.data[k] = rd<float>(b, off + 4 * k);
        }
        out->blocks.append(blk);
    }
    if (out->blocks.isEmpty()) return fail(error, "spectrometer file without blocks");
    return true;
}

bool readSpecFile(const QString& path, SpecFile* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    return parseSpecFile(f.readAll(), out, error);
}

const SpecBlock* SpecFile::find(quint32 type) const {
    for (const SpecBlock& b : blocks)
        if (b.type == type) return &b;
    return nullptr;
}

QVariant SpecFile::param(const QString& name, quint32 type) const {
    for (const SpecBlock& b : blocks)
        if (b.isParams && (type == 0 || b.type == type) && b.params.contains(name)) return b.params[name];
    return {};
}

const QVector<float>* SpecFile::data(quint32 type) const {
    const SpecBlock* b = find(type);
    return b && !b->isParams ? &b->data : nullptr;
}

int sweepCount(const SpecFile& f, qsizetype points) {
    const QString aqm = f.param("AQM").toString();
    const bool both = aqm.startsWith("DD") || aqm.startsWith("SD");
    const double lwn = f.param("LWN").toDouble(), res = f.param("RES").toDouble();
    if (!both) return 1;
    if (!(lwn >= 5000 && lwn < 15000) || !(res > 0)) return 2;
    return points > 1.5 * 1.8645 * 2 * lwn / res ? 2 : 1;
}

template <typename T> static void put(QByteArray* b, T v) {
    v = qToLittleEndian(v);
    b->append(reinterpret_cast<const char*>(&v), sizeof(T));
}

QByteArray writeSpecFile(const SpecFile& f) {
    QList<QByteArray> bodies;
    for (const SpecBlock& blk : f.blocks) {
        QByteArray body;
        if (blk.isParams) {
            for (auto it = blk.params.begin(); it != blk.params.end(); ++it) {
                body += it.key().left(3).toLatin1().leftJustified(3, ' ');
                body += '\0';
                const QVariant& v = it.value();
                if (v.typeId() == QMetaType::Int) {
                    put<quint16>(&body, 0);
                    put<quint16>(&body, 2);
                    put<qint32>(&body, v.toInt());
                } else if (v.typeId() == QMetaType::Double) {
                    put<quint16>(&body, 1);
                    put<quint16>(&body, 4);
                    put<double>(&body, v.toDouble());
                } else {
                    QByteArray s = v.toString().toLatin1();
                    s += '\0';
                    while (s.size() % 2) s += '\0';
                    put<quint16>(&body, 2);
                    put<quint16>(&body, quint16(s.size() / 2));
                    body += s;
                }
            }
            body += QByteArray("END\0\0\0\0\0", 8);
        } else {
            for (float x : blk.data) put<float>(&body, x);
        }
        while (body.size() % 4) body += '\0';
        bodies << body;
    }
    const quint32 n = quint32(f.blocks.size()), dir = 24;
    QByteArray out;
    put<quint32>(&out, 0xfefe0a0a);
    put<double>(&out, 920622.0);
    put<quint32>(&out, dir);
    put<quint32>(&out, n);
    put<quint32>(&out, n);
    quint32 off = dir + 12 * n;
    for (int i = 0; i < f.blocks.size(); ++i) {
        put<quint32>(&out, f.blocks[i].type);
        put<quint32>(&out, quint32(bodies[i].size() / 4));
        put<quint32>(&out, off);
        off += quint32(bodies[i].size());
    }
    for (const QByteArray& b : bodies) out += b;
    return out;
}

}  // namespace ir
