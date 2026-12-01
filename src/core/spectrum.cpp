#include "core/spectrum.h"

#include "core/ft.h"
#include "core/opus.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QTextStream>
#include <cmath>

namespace ir {

static bool fail(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

QJsonObject Spectrum::toJson(bool withPoints) const {
    QJsonObject o{{"title", title}, {"ordinate", ordinate}, {"points", size()}, {"meta", meta}};
    if (time.isValid()) o["time"] = time.toString(Qt::ISODate);
    if (!isEmpty()) {
        o["first_cm1"] = x.first();
        o["last_cm1"] = x.last();
    }
    if (withPoints) {
        QJsonArray xs, ys;
        for (int i = 0; i < size(); ++i) {
            xs.append(x[i]);
            ys.append(std::isfinite(y[i]) ? QJsonValue(y[i]) : QJsonValue());
        }
        o["x"] = xs;
        o["y"] = ys;
    }
    return o;
}

bool ratio(const Spectrum& s, const Spectrum& b, const QString& ordinate, Spectrum* out, QString* error) {
    if (s.size() != b.size() || s.isEmpty()) return fail(error, "sample and background have different axes (settings changed?)");
    for (int i = 0; i < s.size(); ++i)
        if (std::abs(s.x[i] - b.x[i]) > 1e-6) return fail(error, "sample and background wavenumbers differ");
    Spectrum r = s;
    r.ordinate = ordinate;
    for (int i = 0; i < s.size(); ++i) {
        const double q = b.y[i] != 0 ? s.y[i] / b.y[i] : NAN;
        r.y[i] = ordinate == kPercentT ? 100 * q : (q > 0 ? -std::log10(q) : NAN);
    }
    *out = r;
    return true;
}

static QString yName(const QString& o) {
    if (o == kAbs) return "absorbance";
    if (o == kPercentT) return "transmittance_percent";
    return "single_channel";
}

QByteArray toCsv(const Spectrum& s) {
    QByteArray b;
    b += "# LibreIR " LIBREIR_VERSION "\n";
    if (!s.title.isEmpty()) b += "# title: " + s.title.toUtf8() + "\n";
    if (s.time.isValid()) b += "# time: " + s.time.toString(Qt::ISODate).toUtf8() + "\n";
    for (auto it = s.meta.begin(); it != s.meta.end(); ++it)
        if (!it.value().isObject() && !it.value().isArray())
            b += "# " + it.key().toUtf8() + ": " + it.value().toVariant().toString().toUtf8() + "\n";
    b += "wavenumber_cm-1," + yName(s.ordinate).toUtf8() + "\n";
    for (int i = 0; i < s.size(); ++i)
        b += QByteArray::number(s.x[i], 'f', 4) + "," +
             (std::isfinite(s.y[i]) ? QByteArray::number(s.y[i], 'g', 8) : QByteArray()) + "\n";
    return b;
}

QByteArray toJcamp(const Spectrum& s) {
    QByteArray b;
    b += "##TITLE=" + (s.title.isEmpty() ? QByteArray("spectrum") : s.title.toUtf8()) + "\n";
    b += "##JCAMP-DX=4.24\n##DATA TYPE=INFRARED SPECTRUM\n##ORIGIN=LibreIR " LIBREIR_VERSION "\n##OWNER=\n";
    if (s.time.isValid()) b += "##LONGDATE=" + s.time.toString("yyyy/MM/dd HH:mm:ss").toUtf8() + "\n";
    b += "##XUNITS=1/CM\n##YUNITS=";
    b += s.ordinate == kAbs ? "ABSORBANCE" : s.ordinate == kPercentT ? "TRANSMITTANCE" : "ARBITRARY UNITS";
    b += "\n##XFACTOR=1\n##YFACTOR=1\n";
    if (!s.isEmpty()) {
        b += "##FIRSTX=" + QByteArray::number(s.x.first(), 'f', 4) + "\n##LASTX=" + QByteArray::number(s.x.last(), 'f', 4) + "\n";
        b += "##NPOINTS=" + QByteArray::number(s.size()) + "\n";
    }
    b += "##XYPOINTS=(XY..XY)\n";
    for (int i = 0; i < s.size(); ++i)
        b += QByteArray::number(s.x[i], 'f', 4) + ", " + QByteArray::number(std::isfinite(s.y[i]) ? s.y[i] : 0, 'g', 8) + "\n";
    b += "##END=\n";
    return b;
}

static bool writeBytes(const QByteArray& b, const QString& path, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return fail(error, "can't write " + path);
    return f.write(b) == b.size() || fail(error, "can't write " + path);
}
bool writeCsv(const Spectrum& s, const QString& path, QString* error) { return writeBytes(toCsv(s), path, error); }
bool writeJcamp(const Spectrum& s, const QString& path, QString* error) { return writeBytes(toJcamp(s), path, error); }

bool readCsv(const QString& path, Spectrum* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return fail(error, "can't open " + path);
    Spectrum s;
    s.title = QFileInfo(path).completeBaseName();
    QTextStream ts(&f);
    while (!ts.atEnd()) {
        const QString l = ts.readLine().trimmed();
        if (l.isEmpty() || l.startsWith('#')) continue;
        const QStringList c = l.split(QRegularExpression("[,;\\t ]+"));
        bool a = false, b = false;
        const double x = c.value(0).toDouble(&a), y = c.value(1).toDouble(&b);
        if (!a) {   // the header names the ordinate
            if (l.contains("absorb")) s.ordinate = kAbs;
            else if (l.contains("transm")) s.ordinate = kPercentT;
            else if (l.contains("single")) s.ordinate = kSingleChannel;
            continue;
        }
        s.x << x;
        s.y << (b ? y : NAN);
    }
    if (s.isEmpty()) return fail(error, "no data in " + path);
    *out = s;
    return true;
}

bool readOpusSpectrum(const QString& path, Spectrum* out, QString* error) {
    OpusFile f;
    if (!readOpus(path, &f, error)) return false;
    Spectrum s;
    s.title = QFileInfo(path).fileName();
    auto fromBlock = [&](quint32 type, quint32 paramsType, const QString& ord) {
        const QVector<float>* d = f.data(type);
        if (!d) return false;
        const int n = f.param("NPT", paramsType).toInt();
        const double fx = f.param("FXV", paramsType).toDouble(), lx = f.param("LXV", paramsType).toDouble();
        if (n < 2 || d->size() < n) return false;
        s.ordinate = ord;
        for (int i = 0; i < n; ++i) {
            s.x << fx + (lx - fx) * i / (n - 1);
            s.y << (*d)[i];
        }
        s.meta["source"] = "OPUS's own result";
        return true;
    };
    if (!fromBlock(opus::kAbsorbance, opus::kAbsorbance | 0x10, kAbs)) {
        const QVector<float>* ifg = f.data(opus::kSampleIfg);
        if (!ifg) ifg = f.data(opus::kBackgroundIfg);
        if (!ifg) return fail(error, "no absorbance or interferogram in " + path);
        FtParams p;
        const double lwn = f.param("LWN").toDouble();
        if (lwn > 0) p.laserWavenumber = lwn;
        p.sweeps = f.param("AQM").toString().startsWith("DD") ? 2 : 1;
        const QVariant csf = f.param("CSF", (f.data(opus::kSampleIfg) ? opus::kSampleIfg : opus::kBackgroundIfg) | 0x10);
        if (csf.isValid() && csf.toDouble() > 0) p.csf = csf.toDouble();
        const double lfq = f.param("LFQ", opus::kFt).toDouble(), hfq = f.param("HFQ", opus::kFt).toDouble();
        // OPUS's own processing block: LFQ is the top (400 / 4000). The bench's files carry its preview set-up there
        // instead (BX, PW, LFQ 50 < HFQ 262): keep the default range then.
        if (lfq > hfq && hfq > 0) { p.low = hfq; p.high = lfq; }
        if (!singleChannel(*ifg, p, &s, error)) return false;
        s.title = QFileInfo(path).fileName();
        s.meta["source"] = "computed by LibreIR from the interferogram";
    }
    for (const char* k : {"RES", "NSS", "APT", "SRC", "BMS", "DTC", "VEL", "INS"}) {
        const QVariant v = f.param(k);
        if (v.isValid()) s.meta[QString::fromLatin1(k).toLower()] = QJsonValue::fromVariant(v);
    }
    *out = s;
    return true;
}

bool readSpectrumFile(const QString& path, Spectrum* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    const QByteArray head = f.read(4);
    f.close();
    if (head == QByteArray("\x0a\x0a\xfe\xfe", 4)) return readOpusSpectrum(path, out, error);
    return readCsv(path, out, error);
}

bool saveSpectrumFile(const Spectrum& s, const QString& path, QString* error) {
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == "jdx" || ext == "dx" || ext == "jcamp" ? writeJcamp(s, path, error) : writeCsv(s, path, error);
}

bool strongestBand(const Spectrum& s, double* x, double* y, double lo, double hi) {
    int best = -1;
    for (int i = 0; i < s.size(); ++i)
        if (s.x[i] >= lo && s.x[i] <= hi && std::isfinite(s.y[i]) && (best < 0 || s.y[i] > s.y[best])) best = i;
    if (best < 0) {
        if (x) *x = NAN;
        if (y) *y = NAN;
        return false;
    }
    if (x) *x = s.x[best];
    if (y) *y = s.y[best];
    return true;
}

double valueAt(const Spectrum& s, double w) {
    for (int i = 0; i + 1 < s.size(); ++i) {
        const double a = s.x[i], b = s.x[i + 1];
        if ((w - a) * (w - b) <= 0 && a != b) {
            const double t = (w - a) / (b - a);
            return s.y[i] + t * (s.y[i + 1] - s.y[i]);
        }
    }
    return NAN;
}

}  // namespace ir
