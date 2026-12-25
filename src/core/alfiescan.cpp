#include "core/alfiescan.h"

#include "core/ft.h"

#include <QRegularExpression>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ir::alfie {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

static constexpr quint32 kScan = 0x1800007, kScanParams = 0x1800017;
static constexpr double kTick = double(1 << 28);       // time stamps: this many to a sample
// A smaller change of the stamp is not a new fringe: 1, 16383 to 16385 seen between fringes. When the mirror trembles, a
// fringe can come almost exactly three samples after the last: changes from 33000 up are real (208 scans, 2026-12-23).
static constexpr qint64 kNewFringe = 24576;
static constexpr int kMaxPoints = 4000000, kRefHalf = 256;

static quint32 u32(const QByteArray& b, qsizetype at) {
    quint32 v;
    std::memcpy(&v, b.constData() + at, 4);
    return qFromLittleEndian(v);
}

// offset and bytes of a block, whole within the file
static bool blockAt(const QByteArray& b, quint32 type, qint64* off, qint64* len) {
    if (b.size() < 24 || u32(b, 0) != 0xfefe0a0a) return false;
    const qint64 dir = u32(b, 12), count = u32(b, 20);
    if (dir < 24 || count > 1000 || dir + count * 12 > b.size()) return false;
    for (qint64 i = 0; i < count; ++i)
        if (u32(b, dir + 12 * i) == type) {
            *len = qint64(u32(b, dir + 12 * i + 4)) * 4;
            *off = u32(b, dir + 12 * i + 8);
            return *off + *len <= b.size();
        }
    return false;
}

bool isScan(const QByteArray& b) {
    if (b.size() < 24 || u32(b, 0) != 0xfefe0a0a) return false;
    const qint64 dir = u32(b, 12), count = std::min<qint64>(u32(b, 20), 1000);
    for (qint64 i = 0; i < count && dir + 12 * i + 12 <= b.size(); ++i)
        if (u32(b, dir + 12 * i) == kScan) return true;
    return false;
}

bool readScan(const QByteArray& b, RawScan* out, QString* error) {
    qint64 off = 0, len = 0;
    if (!blockAt(b, kScan, &off, &len)) return fail(error, "the scan file is not complete");
    SpecFile f;
    if (!parseSpecFile(b, &f, error)) return false;
    const quint32 params = kScanParams & 0xffffff;
    const int npt = f.param("NPT", params).toInt(), form = f.param("DPF", params).toInt();
    if (form != 3) return fail(error, QStringLiteral("the scan file has an unknown number format (DPF %1)").arg(form));
    if (npt < 1000 || npt > kMaxPoints || qint64(npt) * 8 > len)
        return fail(error, QStringLiteral("the scan file does not hold the %1 points it names").arg(npt));
    if (!f.param("NSN", params).isValid() || f.param("NSN", params).toInt() < 0) return fail(error, "the scan file has no scan number");
    out->number = f.param("NSN", params).toInt();
    out->rate = f.param("RDR", params).toDouble();
    out->laser = f.param("ALW", params).toDouble();
    if (!(out->laser >= 10000 && out->laser <= 15000)) out->laser = 0;
    out->date = f.param("DAT", params).toString();
    out->time = f.param("TIM", params).toString();
    const double csf = f.param("CSF", params).toDouble() > 0 ? f.param("CSF", params).toDouble() : 1;
    out->signal.resize(npt);
    out->stamp.resize(npt);
    for (int i = 0; i < npt; ++i) {
        const double raw = qint32(u32(b, off + 8 * qint64(i)));
        if (std::abs(raw) >= 0.9999 * 2147483648.0) out->saturated = true;
        out->signal[i] = raw * csf;
        out->stamp[i] = qint32(u32(b, off + 8 * qint64(i) + 4));
        if (out->stamp[i] < 0 || out->stamp[i] > (1 << 28)) return fail(error, "the scan file's laser channel holds something else than time stamps");
    }
    return true;
}

// The values y `times` finer (band limited; the real part counts). The transform is a power of two long: the gap between
// end and start is bridged by a straight line.
static QVector<cplx> finer(const QVector<double>& y, int times) {
    const int n = int(y.size());
    int m = 1;
    while (m < n + 64) m <<= 1;
    QVector<cplx> a(m);
    const double y0 = y[0], y1 = y[n - 1];
    for (int i = 0; i < m; ++i) a[i] = i < n ? y[i] : y1 + (y0 - y1) * (i - n + 1) / double(m - n + 1);
    fft(a);
    QVector<cplx> f(m * times, cplx(0));   // conjugated, so that the forward transform goes back; positive frequencies twice
    f[0] = a[0].real() / m;
    for (int k = 1; k < m / 2; ++k) f[k] = 2.0 * std::conj(a[k]) / double(m);
    fft(f);
    return f;
}

constexpr int kSpare = 80;   // points at each end, for moving them by up to 0.3 % (21000 at 0.5 cm-1 need 63)

// Points half a fringe of the laser as measured apart -> half a fringe of the nominal laser apart, about the centre
// (ratio: measured / nominal wavenumber). A few points shorter at each end.
static QVector<double> onGrid(const QVector<double>& y, double ratio) {
    constexpr int kFiner = 64;
    const QVector<cplx> f = finer(y, kFiner);
    const int side = int(y.size() / 2), keep = side - kSpare;
    QVector<double> out(2 * keep + 1);
    for (int i = -keep; i <= keep; ++i) {
        const double p = (side + i * ratio) * kFiner;
        const int at = int(p);
        out[i + keep] = f[at].real() + (p - at) * (f[at + 1].real() - f[at].real());
    }
    return out;
}

bool resample(const RawScan& scan, Sweep* out, QString* error) {
    const int n = int(scan.signal.size());
    QVector<double> t;   // the laser fringes, in samples
    t.reserve(n / 2);
    for (int i = 1; i < n; ++i)
        if (std::abs(qint64(scan.stamp[i]) - scan.stamp[i - 1]) > kNewFringe) t << i + scan.stamp[i] / kTick;
    // exactly three samples: no change at all, one fringe seems to be missing. It is halfway
    if (t.size() > 200) {
        QVector<double> gap(t.size() - 1);
        for (int k = 0; k < gap.size(); ++k) gap[k] = t[k + 1] - t[k];
        std::nth_element(gap.begin(), gap.begin() + gap.size() / 2, gap.end());
        const double usual = gap[gap.size() / 2];
        int filled = 0;
        for (int k = 0; k + 1 < t.size() && filled < 4; ++k)
            if (const double d = t[k + 1] - t[k]; std::abs(d - 6) < 0.05 && std::abs(d - 2 * usual) < 0.25 * usual) {
                t.insert(k + 1, (t[k] + t[k + 1]) / 2);
                ++filled;
            }
    }
    const int fringes = int(t.size());
    if (fringes < 200) return fail(error, QStringLiteral("the scan has too few laser fringes (%1)").arg(fringes));

    constexpr int kFiner = 16;
    const QVector<cplx> f = finer(scan.signal, kFiner);
    auto at = [&](double time) {
        const double p = std::clamp(time, 0.0, n - 1.0) * kFiner;
        const int i = int(p);
        return f[i].real() + (p - i) * (f[i + 1].real() - f[i].real());
    };
    out->y.resize(2 * fringes - 1);
    for (int k = 0; k < fringes; ++k) {
        out->y[2 * k] = at(t[k]);
        if (k + 1 < fringes) out->y[2 * k + 1] = at((t[k] + t[k + 1]) / 2);
    }
    // where the mirror moves evenly: the longest stretch of fringes at the usual distance (a lost fringe ends it, too)
    QVector<double> d(fringes - 1);
    for (int k = 0; k + 1 < fringes; ++k) d[k] = t[k + 1] - t[k];
    QVector<double> s = d;
    std::nth_element(s.begin(), s.begin() + s.size() / 2, s.end());
    const double usual = s[s.size() / 2];
    int best = 0, from = 0;
    for (int k = 0; k <= d.size(); ++k) {
        if (k < d.size() && std::abs(d[k] - usual) < 0.25 * usual) continue;
        if (k - from > best) {
            best = k - from;
            out->first = 2 * from;
            out->last = 2 * k;
        }
        from = k + 1;
    }
    if (best < 100) return fail(error, "the mirror did not move evenly during the scan");
    return true;
}

int pointsPerSide(double resolution) { return int(2 * 11615.0 * 0.9 / resolution); }

bool ScanSum::add(const RawScan& scan, QString* error) {
    Sweep w;
    if (!resample(scan, &w, error)) return false;
    const int dir = scan.number % 2;
    double mean = 0;
    for (int i = w.first; i <= w.last; ++i) mean += w.y[i];
    mean /= w.last - w.first + 1;
    int c = w.first;
    for (int i = w.first; i <= w.last; ++i)
        if (std::abs(w.y[i] - mean) > std::abs(w.y[c] - mean)) c = i;
    if (m_n[dir]) {   // on the first sweep of this direction, by correlation, in whole fringes
        auto match = [&](int at) {
            if (at - kRefHalf < 0 || at + kRefHalf >= w.y.size()) return -1.0;
            double xy = 0, xx = 0, sum = 0;
            for (int i = -kRefHalf; i <= kRefHalf; ++i) sum += w.y[at + i];
            sum /= 2 * kRefHalf + 1;
            for (int i = -kRefHalf; i <= kRefHalf; ++i) {
                const double v = w.y[at + i] - sum;
                xy += v * m_ref[dir][i + kRefHalf];
                xx += v * v;
            }
            return xx > 0 ? xy / std::sqrt(xx) : -1.0;
        };
        const int own = c + ((c ^ m_center[dir]) & 1);   // the same place within a fringe
        double top = -2;
        for (int base : {m_center[dir], own})
            for (int k = -64; k <= 64; k += 2)
                if (const double v = match(base + k); v > top) {
                    top = v;
                    c = base + k;
                }
    }
    const int room = std::min(c - w.first, w.last - c);
    if (!m_side) {
        // the bench may turn a little earlier than at 4 cm-1: down to 80 % of the usual length, else it is not this scan
        const int side = room >= m_want + kSpare ? m_want + kSpare : room - 64;
        if (side < 0.8 * m_want + kSpare || side < 128 + kSpare)
            return fail(error, QStringLiteral("the scan is too short: %1 points beside the centre, %2 expected").arg(room).arg(m_want));
        m_side = side;
    }
    if (room < m_side) return fail(error, QStringLiteral("the scan is too short: %1 points beside the centre, %2 needed").arg(room).arg(m_side));
    if (!m_n[dir]) {
        m_center[dir] = c;
        m_sum[dir].fill(0, 2 * m_side + 1);
        m_ref[dir].fill(0, 2 * kRefHalf + 1);
        double sum = 0;
        for (int i = -kRefHalf; i <= kRefHalf; ++i) sum += w.y.value(c + i);
        for (int i = -kRefHalf; i <= kRefHalf; ++i) m_ref[dir][i + kRefHalf] = w.y.value(c + i) - sum / (2 * kRefHalf + 1);
    }
    for (int i = -m_side; i <= m_side; ++i) m_sum[dir][i + m_side] += w.y[c + i];
    if (!scans()) {
        m_date = scan.date;
        m_time = scan.time;
    }
    if (scan.laser > 0) m_laser += scan.laser, ++m_lasers;
    ++m_n[dir];
    return true;
}

int ScanSum::side() const { return m_side ? m_side - kSpare : 0; }

SpecFile ScanSum::file(const SpecFile& instrument) const {
    const double nominal = instrument.param("LWN").toDouble();
    const double ratio = laser() > 0 && fits(nominal) ? laser() / nominal : 1;
    SpecBlock d, p;
    d.type = specfile::kSampleIfg;
    double top = -1e300, low = 1e300;
    for (int dir = 0; dir < 2; ++dir) {
        if (!m_n[dir]) continue;
        for (double v : onGrid(m_sum[dir], ratio)) {
            v /= m_n[dir] * 2147483648.0;   // of the converter's full range
            d.data << float(v);
            top = std::max(top, v);
            low = std::min(low, v);
        }
    }
    p.type = specfile::kSampleIfgParams;
    p.isParams = true;
    p.params = {{"DPF", 1}, {"NPT", int(d.data.size())}, {"NSN", -1}, {"TPX", -1}, {"FXV", 0.0}, {"LXV", double(d.data.size() - 1)},
                {"CSF", 1.0}, {"MXY", top}, {"MNY", low}, {"DXU", QStringLiteral("PNT")}, {"DAT", m_date}, {"TIM", m_time}};
    SpecFile f;
    f.blocks = {d, p};
    auto block = [&](quint32 type) {
        SpecBlock b;
        if (const SpecBlock* have = instrument.find(type)) b = *have;
        b.type = type;
        b.isParams = true;
        return b;
    };
    SpecBlock ins = block(specfile::kInstrument), acq = block(specfile::kAcquisition);
    ins.params["LWN"] = nominal;
    ins.params["HFL"] = ins.params["LWN"];   // two points to a fringe
    ins.params["LFL"] = 0.0;
    ins.params["ALW"] = laser();   // as measured; 0: it was not, the points are on the nominal scale
    ins.params["ASS"] = scans();
    ins.params["GFW"] = m_n[0];
    ins.params["GBW"] = m_n[1];
    acq.params["NSS"] = scans();
    acq.params["AQM"] = QStringLiteral("DD");
    f.blocks << ins << acq;
    for (const SpecBlock& b : instrument.blocks)
        if (b.isParams && b.type != specfile::kInstrument && b.type != specfile::kAcquisition) f.blocks << b;
    return f;
}

QByteArray shortened(const QByteArray& file, int side) {
    SpecFile f;
    if (side < 64 || !parseSpecFile(file, &f, nullptr)) return {};
    const int sweeps = f.param("GFW", specfile::kInstrument).toInt() > 0 && f.param("GBW", specfile::kInstrument).toInt() > 0 ? 2 : 1;
    int points = 0;
    double top = -1e300, low = 1e300;
    for (SpecBlock& b : f.blocks) {
        if (b.isParams || b.type != specfile::kSampleIfg) continue;
        const int each = int(b.data.size()) / sweeps, half = each / 2;
        if (side > half) return {};
        QVector<float> d;
        for (int k = 0; k < sweeps; ++k) d += b.data.mid(k * each + half - side, 2 * side + 1);
        for (float v : d) top = std::max(top, double(v)), low = std::min(low, double(v));
        b.data = d;
        points = int(d.size());
    }
    if (!points) return {};
    for (SpecBlock& b : f.blocks)
        if (b.isParams && b.type == specfile::kSampleIfgParams)
            b.params["NPT"] = points, b.params["LXV"] = points - 1.0, b.params["MXY"] = top, b.params["MNY"] = low;
    return writeSpecFile(f);
}

double storedLaser(const QString& list) {
    static const QRegularExpression re("\\*!2=([0-9.]+)\\s*cm-1@");
    const double v = re.match(list).captured(1).toDouble();
    return v >= 10000 && v <= 15000 ? v : 0;
}

QByteArray writeScan(int number, int fileNo, int samples, const QVector<qint32>& values, const QString& date, const QString& time, double laser) {
    SpecFile f;
    SpecBlock d, p, i;
    d.type = kScan;
    d.data.fill(0, values.size());
    p.type = kScanParams;
    p.isParams = i.isParams = true;
    p.params = {{"DPF", 3}, {"NPT", samples}, {"FXV", 0.0}, {"LXV", samples - 1.0}, {"CSF", 1.0}, {"DXU", QStringLiteral("PNT")},
                {"DAT", date}, {"TIM", time}, {"NSN", number}, {"RDS", 4096}, {"RDR", 21600.0}, {"XAD", 43.2}, {"RSN", fileNo}, {"ALW", laser}};
    f.blocks = {d, p};
    QByteArray b = writeSpecFile(f);
    const qint64 off = 24 + 12 * f.blocks.size();
    for (qsizetype k = 0; k < values.size(); ++k) {
        const qint32 v = qToLittleEndian(values[k]);
        std::memcpy(b.data() + off + 4 * k, &v, 4);
    }
    return b;
}

}  // namespace ir::alfie
