#include "core/spectrum.h"
#include <cctype>
#include <limits>
#include <QRegularExpression>
#include <QMap>

#include "core/ft.h"
#include "core/specfile.h"

#include <QFile>
#include <QJsonDocument>
#include <QFileInfo>
#include <QJsonArray>
#include <QStringDecoder>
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

// Bands where hardly any light comes through: there the height is noise and stray light, not the sample. The limit is
// A 2.5 (0.3 %T, about the stray light of a bench), lower where three times the noise of this measurement is more than
// that. Not where the background itself is weak (the ends of the range), and not below A 1.5: such noise says nothing.
static void markCut(const Spectrum& b, const QVector<double>& q, Spectrum* r) {
    const int n = int(q.size());
    if (n < 16) return;
    double top = 0;
    for (double y : b.y) if (std::isfinite(y)) top = std::max(top, y);
    if (!(top > 0)) return;
    const double res = std::max(0.1, r->meta["resolution"].toVariant().toDouble() > 0 ? r->meta["resolution"].toVariant().toDouble() : 4.0);
    const double step = std::abs(r->x.last() - r->x.first()) / (n - 1);
    const int k = std::max(1, int(std::lround(res / std::max(step, 1e-9))));   // (neighbours are interpolated: not independent)
    QVector<double> d, light;
    for (int i = k; i + k < n; ++i)
        if (b.y[i] >= 0.1 * top && std::isfinite(q[i - k]) && std::isfinite(q[i]) && std::isfinite(q[i + k])) {
            d << std::abs(q[i - k] - 2 * q[i] + q[i + k]);
            light << b.y[i];
        }
    if (d.size() < 16) return;
    std::nth_element(d.begin(), d.begin() + d.size() / 2, d.end());
    std::nth_element(light.begin(), light.begin() + light.size() / 2, light.end());
    const double noise = d[d.size() / 2] / (0.6745 * std::sqrt(6.0)), mid = light[light.size() / 2];
    const double limit = std::min(2.5, noise > 0 ? std::floor(-10 * std::log10(3 * noise)) / 10 : 2.5);
    if (limit < 1.5) return;
    const double cut = std::pow(10, -limit);
    QVector<QPair<double, double>> bands;
    int from = -1;
    for (int i = 0; i <= n; ++i) {
        const bool in = i < n && std::isfinite(q[i]) && q[i] < cut && b.y[i] >= 0.1 * top && 3 * noise * mid / b.y[i] <= 1.5 * cut;
        if (in && from < 0) from = i;
        if (in || from < 0) continue;
        {   // (a single point counts: the noise is well below the limit here)
            const double lo = std::min(r->x[from], r->x[i - 1]), hi = std::max(r->x[from], r->x[i - 1]);
            if (!bands.isEmpty() && std::min(std::abs(bands.last().first - hi), std::abs(lo - bands.last().second)) < 4 * res)
                bands.last() = {std::min(lo, bands.last().first), std::max(hi, bands.last().second)};
            else bands << qMakePair(lo, hi);
        }
        from = -1;
    }
    if (bands.isEmpty()) return;
    QStringList t;
    for (const auto& x : bands) t << QStringLiteral("%1-%2").arg(x.first, 0, 'f', 0).arg(x.second, 0, 'f', 0);
    r->meta["too_thick"] = QStringLiteral("Sample too thick. Bands above A %1 are cut.").arg(limit, 0, 'f', 1);
    r->meta["cut_bands"] = t.join("; ");
}

QVector<QPair<double, double>> cutBands(const Spectrum& s) {
    QVector<QPair<double, double>> out;
    for (const QString& t : s.meta["cut_bands"].toString().split(';', Qt::SkipEmptyParts))
        out << qMakePair(t.section('-', 0, 0).toDouble(), t.section('-', 1, 1).toDouble());
    return out;
}

QString measurementNotes(const QJsonObject& meta) {
    QStringList n;
    if (meta["stopped"].isString()) n << meta["stopped"].toString();
    else if (meta["coverage"].isString()) n << meta["coverage"].toString() + ".";
    if (meta["background_coverage"].isString()) n << "Background: " + meta["background_coverage"].toString() + ".";
    if (meta["too_thick"].isString()) n << meta["too_thick"].toString();
    if (const QString own = meta["note"].toString(); !own.isEmpty()) n << own;
    return n.join(" ");
}

QString phaseHint(const Spectrum& r) {
    // the magnitude of a double-sided sweep never goes below zero: near 0 %T its noise sits on a small positive floor
    if (!r.meta["phase_correction"].toString().startsWith("power spectrum") || r.meta["sweep"].toString() == "single-sided") return {};
    if (r.ordinate != kPercentT && r.ordinate != kAbs) return {};
    double lo = INFINITY;
    for (double y : r.y)
        if (std::isfinite(y)) lo = std::min(lo, r.ordinate == kPercentT ? y / 100 : std::pow(10.0, -y));
    return lo < 0.02 ? QStringLiteral("Bands near 0 %T: try Mertz phase correction (Advanced settings, Calculation).") : QString();
}

bool ratio(const Spectrum& s, const Spectrum& b, const QString& ordinate, Spectrum* out, QString* error) {
    if (s.size() != b.size() || s.isEmpty()) return fail(error, "sample and background have different axes (settings changed?)");
    for (const char* k : {"apodization", "phase_option"})   // LibreIR's own calculation, when both say
        if (s.meta.contains(k) && b.meta.contains(k) && s.meta[k] != b.meta[k])
            return fail(error, QStringLiteral("sample and background were calculated differently (%1: %2 and %3): measure a new background")
                                   .arg(QString(k).replace('_', ' '), s.meta[k].toString(), b.meta[k].toString()));
    for (int i = 0; i < s.size(); ++i)
        if (std::abs(s.x[i] - b.x[i]) > 1e-6) return fail(error, "sample and background wavenumbers differ");
    const int ls = s.meta["half_length"].toInt(), lb = b.meta["half_length"].toInt();   // (0: a bench that has only one length)
    if (ls > 0 && lb > 0 && ls != lb)
        return fail(error, QStringLiteral("sample and background have different resolutions (%1 and %2 points beside the centre): "
                                          "measure a new background").arg(ls).arg(lb));
    Spectrum r = s;
    r.ordinate = ordinate;
    QVector<double> through(s.size());
    for (int i = 0; i < s.size(); ++i) {
        const double q = b.y[i] != 0 ? s.y[i] / b.y[i] : NAN;
        through[i] = q;
        r.y[i] = ordinate == kPercentT ? 100 * q : (q > 0 ? -std::log10(q) : NAN);
    }
    if (ls > 0 && lb > 0 && s.meta.contains("laser_measured") != b.meta.contains("laser_measured")) {
        const QString own = s.meta["note"].toString(), mixed = QStringLiteral("laser measured for the %1 only: narrow bands and their positions are "
            "not reliable, measure both again").arg(s.meta.contains("laser_measured") ? "sample" : "background");
        r.meta["note"] = own.isEmpty() ? mixed : own + "; " + mixed;
    }
    if (b.meta["coverage"].isString()) r.meta["background_coverage"] = b.meta["coverage"];
    markCut(b, through, &r);
    *out = r;
    return true;
}

// what LibreIR's files say of how a measurement went, read back with them
static const QStringList kKept{"coverage", "stopped", "background_coverage", "too_thick", "cut_bands", "note", "phase_correction"};

static QString yName(const QString& o) {
    if (o == kAbs) return "absorbance";
    if (o == kPercentT) return "transmittance_percent";
    if (o == kProcessed) return "processed";
    return "single_channel";
}

QByteArray toCsv(const Spectrum& s) {
    QByteArray b;
    b += "# LibreIR " LIBREIR_VERSION "\n";
    if (!s.title.isEmpty()) b += "# title: " + s.title.toUtf8() + "\n";
    if (s.time.isValid()) b += "# time: " + s.time.toString(Qt::ISODate).toUtf8() + "\n";
    for (auto it = s.meta.begin(); it != s.meta.end(); ++it)
        if (!it.value().isObject() && !it.value().isArray() && it.key() != "y_column" && it.key() != "y_units")
            b += "# " + it.key().toUtf8() + ": " + it.value().toVariant().toString().toUtf8() + "\n";
    b += "wavenumber_cm-1," + s.meta.value("y_column").toString(yName(s.ordinate)).toUtf8() + "\n";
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
    b += s.meta.contains("y_units") || s.ordinate == kProcessed ? QByteArray("ARBITRARY UNITS")
         : s.ordinate == kAbs ? QByteArray("ABSORBANCE") : s.ordinate == kPercentT ? QByteArray("TRANSMITTANCE") : QByteArray("ARBITRARY UNITS");
    b += "\n";
    // the processing of what was shown (baseline, smoothing ...), and the peaks picked on it
    if (s.meta.contains("processing")) b += "##$PROCESSING=" + s.meta["processing"].toString().toUtf8() + "\n";
    if (s.meta.contains("peaks")) b += "##$PEAKS=" + s.meta["peaks"].toString().toUtf8() + "\n";
    if (s.meta.contains("measured_on")) b += "##$MEASURED ON=" + s.meta["measured_on"].toString().toUtf8() + "\n";
    for (const QString& k : kKept)
        if (s.meta[k].isString()) b += "##$" + QString(k).replace('_', ' ').toUpper().toUtf8() + "=" + s.meta[k].toString().toUtf8() + "\n";
    if (s.meta.contains("y_label")) b += "##$Y LABEL=" + s.meta["y_label"].toString().toUtf8() + "\n";
    b += "##XFACTOR=1\n##YFACTOR=1\n";
    if (!s.isEmpty()) {
        b += "##FIRSTX=" + QByteArray::number(s.x.first(), 'f', 4) + "\n##LASTX=" + QByteArray::number(s.x.last(), 'f', 4) + "\n";
        b += "##NPOINTS=" + QByteArray::number(s.size()) + "\n";
    }
    b += "##XYPOINTS=(XY..XY)\n";
    // TRANSMITTANCE is a fraction in JCAMP-DX (1 = 100 %); LibreIR up to 0.11.7 wrote percent
    const double yScale = s.ordinate == kPercentT && !s.meta.contains("y_units") ? 0.01 : 1;
    for (int i = 0; i < s.size(); ++i)
        b += QByteArray::number(s.x[i], 'f', 4) + ", " + (std::isfinite(s.y[i]) ? QByteArray::number(s.y[i] * yScale, 'g', 8) : QByteArray("?")) + "\n";   // ?: not measured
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

// ---- text files: encodings and table rows
namespace {
// UTF-16 without a byte order mark: every other byte zero (the file's start)
bool looksUtf16(const QByteArray& raw, bool* bigEndian) {
    const qsizetype n = std::min<qsizetype>(raw.size(), 256) & ~qsizetype(1);
    if (n < 4) return false;
    int zeroEven = 0, zeroOdd = 0;
    for (qsizetype i = 0; i < n; i += 2) {
        zeroEven += raw[i] == '\0';
        zeroOdd += raw[i + 1] == '\0';
    }
    const int pairs = int(n / 2);
    // allow a few characters above U+00FF (a title in another script, "cm⁻¹"); none zero on the other side
    if (zeroOdd * 10 >= pairs * 9 && zeroEven == 0) { *bigEndian = false; return true; }
    if (zeroEven * 10 >= pairs * 9 && zeroOdd == 0) { *bigEndian = true; return true; }
    return false;
}
// A text file: UTF-8 (byte order mark dropped), UTF-16 LE/BE with or without one, else Latin-1 when not valid UTF-8
QString decodeText(const QByteArray& raw) {
    if (raw.startsWith("\xEF\xBB\xBF")) return QString::fromUtf8(raw.mid(3));
    if (raw.startsWith("\xFF\xFE")) return QStringDecoder(QStringDecoder::Utf16LE).decode(raw.mid(2));
    if (raw.startsWith("\xFE\xFF")) return QStringDecoder(QStringDecoder::Utf16BE).decode(raw.mid(2));
    bool be = false;
    if (looksUtf16(raw, &be)) return QStringDecoder(be ? QStringDecoder::Utf16BE : QStringDecoder::Utf16LE).decode(raw);
    QStringDecoder utf8(QStringDecoder::Utf8);
    const QString t = utf8.decode(raw);
    return utf8.hasError() ? QString::fromLatin1(raw) : t;
}
// A number with a decimal comma ("3000,5", "-0,25", "1,5E-03")
bool decimalComma(const QString& c) {
    static const QRegularExpression re(R"(^[+-]?\d+,\d+(?:[eE][+-]?\d+)?$)");
    return re.match(c).hasMatch();
}
// One row of a table. ';' separates cells (empty cells kept); else tabs (empty cells kept); else runs of blanks;
// else ',' (empty cells kept). Decimal commas are read when another separator is used.
QStringList splitCells(const QString& line) {
    static const QRegularExpression ws("[\t ]+");
    const QString t = line.trimmed();
    auto allNumbersOrDecimalComma = [](const QStringList& q) {
        return q.size() >= 2 && std::all_of(q.begin(), q.end(), [](const QString& c) {
                   if (c.isEmpty()) return true;
                   bool ok = false;
                   QString(c).replace(',', '.').toDouble(&ok);
                   return ok && (!c.contains(',') || decimalComma(c));
               });
    };
    if (t.contains(';')) {
        QStringList p = t.split(';');
        for (QString& c : p) {
            c = c.trimmed();
            if (decimalComma(c)) c.replace(',', '.');
        }
        bool a = false;
        p.value(0).toDouble(&a);
        if (a || !t.contains(',')) return p;   // else a ';' inside a text cell of a comma table ("film;dry")
    }
    if (line.contains('\t')) {
        QString u = line;   // trailing tabs kept: "3000,5<tab>" has an empty intensity
        while (!u.isEmpty() && u.front() == ' ') u.remove(0, 1);   // (a leading tab is an empty first cell)
        while (!u.isEmpty() && u.back() == ' ') u.chop(1);
        QStringList q = u.split('\t');
        for (QString& c : q) c = c.trimmed();
        if (allNumbersOrDecimalComma(q)) {
            for (QString& c : q) c.replace(',', '.');
            return q;
        }
    }
    QStringList p = t.split(ws, Qt::SkipEmptyParts);
    if (allNumbersOrDecimalComma(p)) {
        for (QString& c : p) c.replace(',', '.');
        return p;
    }
    QStringList out;
    for (const QString& c : t.split(',')) {
        const QStringList w = c.trimmed().split(ws, Qt::SkipEmptyParts);
        if (w.size() <= 1) out << c.trimmed();
        else out << w;
    }
    return out;
}
// The column names: split at ';', else tabs, else ',', else blanks (names may hold blanks: "Wavelength (nm)")
QStringList headerCells(const QString& line) {
    const QString t = line.trimmed();
    QStringList p = t.contains(';') ? t.split(';') : t.contains('\t') ? t.split('\t') : t.contains(',') ? t.split(',')
                                                                                      : t.split(QRegularExpression("[ ]+"));
    for (QString& c : p) {
        c = c.trimmed();
        if (c.size() >= 2 && c.startsWith('"') && c.endsWith('"')) c = c.mid(1, c.size() - 2).trimmed();
    }
    return p;
}
void addNote(Spectrum* s, const QString& note) {
    const QString was = s->meta["note"].toString();
    s->meta["note"] = was.isEmpty() ? note : was + "; " + note;
}
// transmittance without a stated scale: a fraction when no value is above 2 (as JCAMP-DX means), and said so
void guessTransmittanceScale(Spectrum* s, double fractionBelow) {
    double mx = -std::numeric_limits<double>::infinity();
    for (double y : s->y) if (std::isfinite(y)) mx = std::max(mx, y);
    const bool fraction = !(mx > fractionBelow);   // (CSV: 1, percent above, as before; JCAMP-DX: 2, as before)
    const QString how = fraction ? QStringLiteral("transmittance read as a fraction (%1)") : QStringLiteral("transmittance read as percent (%1)");
    const QString note = how.arg(std::isfinite(mx) ? QStringLiteral("the largest value is %1").arg(mx, 0, 'g', 4) : QStringLiteral("no values"));
    addNote(s, note);
    s->meta["scale_guessed"] = note;   // (Compare marks it)
    if (fraction) for (double& y : s->y) y *= 100;   // shown as %
}
}  // namespace

bool readCsv(const QString& path, Spectrum* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    Spectrum s;
    s.title = QFileInfo(path).completeBaseName();
    static const QRegularExpression eol("\r\n|\r|\n");
    QString header;   // the text line just above the numbers: the column names
    for (const QString& line : decodeText(f.readAll()).split(eol)) {
        const QString l = line.trimmed();
        if (l.startsWith('#')) {   // LibreIR's header: what was done to the data (processed files read back as such)
            static const QStringList keep{"processing", "y_label", "peaks", "measured_on"};
            const QString k = l.mid(1).section(':', 0, 0).trimmed();
            if (keep.contains(k) || kKept.contains(k)) s.meta[k] = l.section(':', 1).trimmed();
            continue;
        }
        if (l.isEmpty()) continue;
        const QStringList c = splitCells(line);   // (untrimmed: a trailing tab is an empty cell)
        bool a = false, b = false;
        const double x = c.value(0).toDouble(&a), y = c.value(1).toDouble(&b);
        if (!a) {
            if (s.isEmpty()) header = l;
            continue;
        }
        if (!std::isfinite(x)) continue;
        s.x << x;
        s.y << (b ? y : NAN);
    }
    if (s.isEmpty()) return fail(error, "no data in " + path);
    // the header names the axis and the ordinate
    const QStringList names = headerCells(header);
    const QString xName = names.value(0).toLower(), yName = names.value(1).toLower();
    static const QRegularExpression nm(R"((^|[^a-z])nm([^a-z]|$)|nanomet)");
    static const QRegularExpression um(QString::fromUtf8(R"((^|[^a-z])(um|µm|μm)([^a-z]|$)|micromet|micron)"));
    double toWavenumber = 0;   // x in nm (1e7) or µm (1e4)
    if (nm.match(xName).hasMatch()) toWavenumber = 1e7;
    else if (um.match(xName).hasMatch()) toWavenumber = 1e4;
    else if (xName.contains("wavelength") || xName.contains("lambda"))
        return fail(error, "the column \"" + names.value(0) + "\" gives no unit (nm or µm) in " + path);
    if (toWavenumber > 0) {
        for (double& v : s.x) v = v > 0 ? toWavenumber / v : NAN;
        for (int i = s.size() - 1; i >= 0; --i)
            if (!std::isfinite(s.x[i])) { s.x.remove(i); s.y.remove(i); }
        if (s.isEmpty()) return fail(error, "no wavelength above 0 in " + path);
        s.meta["converted_from"] = toWavenumber > 1e6 ? "nm" : "µm";
    }
    // the ordinate's own column name decides; the whole line only when that names nothing
    const bool yNames = yName.contains("absorb") || yName.contains("transm") || yName.contains("reflect") || yName.contains("kubelka") ||
                        yName.contains('%') || yName.contains("single") || yName.startsWith("d_") || yName.startsWith("d2_") ||
                        yName.contains("normalised") || yName == "processed";
    const QString whole = yNames ? yName : header.toLower();
    if (yName.contains("normalised") || yName.startsWith("d_") || yName.startsWith("d2_") || yName == "processed")
        s.ordinate = kProcessed;   // normalised or a derivative: not absorbance any more
    else if (whole.contains("absorb")) s.ordinate = kAbs;
    else if (whole.contains("transm") || yName == "%t" || yName == "t%" || yName.startsWith("%t ") || yName.startsWith("%t(")) {
        s.ordinate = kPercentT;
        if (!yName.contains('%') && !yName.contains("percent")) guessTransmittanceScale(&s, 1);
    } else if (whole.contains("reflect") || whole.contains("kubelka") || yName == "%r" || yName == "r%") {
        s.ordinate = kProcessed;   // reflectance or Kubelka-Munk: shown as it is
        s.meta["y_label"] = names.value(1).isEmpty() ? QStringLiteral("Reflectance") : names.value(1);
        if (!s.meta["y_label"].toString().contains("eflect") && !s.meta["y_label"].toString().contains("ubelka"))
            s.meta["y_label"] = "Reflectance (" + names.value(1) + ")";
    } else if (whole.contains("single")) s.ordinate = kSingleChannel;
    *out = s;
    return true;
}

bool readSpecFileSpectrum(const QString& path, Spectrum* out, QString* error, const FtOptions* ft) {
    QFile in(path);
    if (!in.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    return specFileSpectrum(in.readAll(), path, out, error, ft);
}

bool specFileSpectrum(const QByteArray& bytes, const QString& path, Spectrum* out, QString* error, const FtOptions* ft) {
    SpecFile f;
    if (!parseSpecFile(bytes, &f, error)) return false;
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
        s.meta["source"] = "The vendor software's own result";
        return true;
    };
    if (!fromBlock(specfile::kAbsorbance, specfile::kAbsorbance | 0x10, kAbs)) {
        const QVector<float>* ifg = f.data(specfile::kSampleIfg);
        if (!ifg) ifg = f.data(specfile::kBackgroundIfg);
        const bool percent = !ifg && fromBlock(specfile::kTransmittance, specfile::kTransmittance | 0x10, kPercentT);
        for (double& y : s.y) y *= 100;   // (empty unless percent)
        if (!percent && !ifg) {   // The vendor software's single channel (sample, else background) as it is
            if (fromBlock(specfile::kSampleSc, specfile::kSampleSc | 0x10, kSingleChannel) ||
                fromBlock(specfile::kBackgroundSc, specfile::kBackgroundSc | 0x10, kSingleChannel)) {
                s.title = QFileInfo(path).fileName();
                *out = s;
                return true;
            }
            return fail(error, "no absorbance, single channel or interferogram in " + path +
                                   " (other data blocks are not read yet)");
        }
        if (!percent) {
            FtParams p;
            if (ft) {
                p.zeroFill = ft->zeroFill;
                p.apodization = ft->apodization;
                p.mertzDoubleSided = ft->phase == QLatin1String("mertz");
            }
            const double lwn = f.param("LWN").toDouble();
            if (lwn > 0) p.laserWavenumber = lwn;
            if (f.param("PHR").toDouble() > 0) p.phaseResolution = f.param("PHR").toDouble();
            p.sweeps = sweepCount(f, ifg->size());   // forward-backward modes: two sweeps (as the driver reads them)
            const QVariant csf = f.param("CSF", (f.data(specfile::kSampleIfg) ? specfile::kSampleIfg : specfile::kBackgroundIfg) | 0x10);
            if (csf.isValid() && csf.toDouble() > 0) p.csf = csf.toDouble();
            const double lfq = f.param("LFQ", specfile::kFt).toDouble(), hfq = f.param("HFQ", specfile::kFt).toDouble();
            // The vendor software's own processing block: LFQ is the top (400 / 4000). The bench's files carry its preview set-up there
            // instead (BX, PW, LFQ 50 < HFQ 262): keep the default range then.
            if (lfq > hfq && hfq > 0) { p.low = hfq; p.high = lfq; }
            if (!singleChannel(*ifg, p, &s, error)) return false;
            s.title = QFileInfo(path).fileName();
            s.meta["source"] = "computed by LibreIR from the interferogram";
        }
    }
    for (const char* k : {"RES", "NSS", "APT", "SRC", "BMS", "DTC", "VEL", "INS", "SRN"}) {
        const QVariant v = f.param(k);
        if (v.isValid()) s.meta[QString::fromLatin1(k).toLower()] = QJsonValue::fromVariant(v);
    }
    *out = s;
    return true;
}

// ---- JCAMP-DX
namespace {
QString jLabel(QString l) {
    l = l.toUpper();
    l.remove(' ').remove('-').remove('/').remove('_');
    return l;
}
// One line of X++(Y..Y) in ASDF: the abscissa, then ordinates (absolute, SQZ, DIF, with DUP repeats).
// *endsInDif: the line's last value was a difference (then the next line starts with a check value).
bool asdfLine(const QByteArray& line, QVector<double>* ys, bool* endsInDif) {
    struct Tok { char kind; double v; };   // 'a' absolute, 'd' difference, 'u' repeat count
    QVector<Tok> toks;
    int i = 0;
    const int n = line.size();
    auto digits = [&](QByteArray& s) {
        while (i < n && (std::isdigit(uchar(line[i])) || line[i] == '.')) s += line[i++];
    };
    while (i < n) {
        const char c = line[i];
        if (c == ' ' || c == ',' || c == '\t' || c == ';') { ++i; continue; }
        QByteArray s;
        if (std::isdigit(uchar(c)) || c == '.' || c == '+' || c == '-') {
            s += c;
            ++i;
            digits(s);
            if (i + 1 < n && (line[i] == 'E' || line[i] == 'e') && (line[i + 1] == '+' || line[i + 1] == '-')) {
                s += line[i++];
                s += line[i++];
                digits(s);
            }
            toks.append({'a', s.toDouble()});
        } else if (c == '@' || (c >= 'A' && c <= 'I') || (c >= 'a' && c <= 'i')) {
            const int d = c == '@' ? 0 : c <= 'I' ? c - 'A' + 1 : -(c - 'a' + 1);
            ++i;
            digits(s);
            const double rest = s.isEmpty() ? 0 : s.toDouble();
            const double mag = s.isEmpty() ? std::abs(d) : std::abs(d) * std::pow(10.0, s.size()) + rest;
            toks.append({'a', d < 0 ? -mag : mag});
        } else if (c == '%' || (c >= 'J' && c <= 'R') || (c >= 'j' && c <= 'r')) {
            const int d = c == '%' ? 0 : c <= 'R' ? c - 'J' + 1 : -(c - 'j' + 1);
            ++i;
            digits(s);
            const double rest = s.isEmpty() ? 0 : s.toDouble();
            const double mag = s.isEmpty() ? std::abs(d) : std::abs(d) * std::pow(10.0, s.size()) + rest;
            toks.append({'d', d < 0 ? -mag : mag});
        } else if ((c >= 'S' && c <= 'Z') || c == 's') {
            const int d = c == 's' ? 9 : c - 'S' + 1;
            ++i;
            digits(s);
            toks.append({'u', s.isEmpty() ? double(d) : d * std::pow(10.0, s.size()) + s.toDouble()});
        } else if (c == '?') {   // a missing value
            ++i;
            toks.append({'a', NAN});
        } else {
            return false;
        }
    }
    if (toks.isEmpty() || toks[0].kind != 'a') return false;   // the abscissa
    char last = 'a';
    double lastDif = 0;
    for (int k = 1; k < toks.size(); ++k) {
        const Tok& tk = toks[k];
        if (tk.kind == 'a') { ys->append(tk.v); last = 'a'; }
        else if (tk.kind == 'd') {
            if (ys->isEmpty()) return false;
            ys->append(ys->last() + tk.v);
            lastDif = tk.v;
            last = 'd';
        } else {
            if (ys->isEmpty()) return false;
            for (int r = 1; r < int(tk.v); ++r) ys->append(last == 'd' ? ys->last() + lastDif : ys->last());
        }
    }
    *endsInDif = last == 'd';
    return true;
}
}  // namespace

bool parseJcamp(const QByteArray& text, Spectrum* out, QString* error) {
    const QList<QByteArray> lines = QByteArray(text).replace("\r\n", "\n").replace('\r', '\n').split('\n');
    // label values: UTF-8 (LibreIR writes it), else Latin-1 (older writers)
    auto decode = [](const QByteArray& b) {
        QStringDecoder utf8(QStringDecoder::Utf8);
        const QString t = utf8.decode(b);
        return utf8.hasError() ? QString::fromLatin1(b) : t;
    };
    int dataBlocks = 0;   // blocks with data after the first (read: the first)
    QMap<QString, QString> lab;
    QVector<double> xs, ys;
    QString mode;   // XYDATA, XYPOINTS
    bool prevDif = false;
    int blocksDone = 0;
    for (QByteArray raw : lines) {
        raw = raw.trimmed();
        const int cmt = raw.indexOf("$$");
        if (cmt >= 0) raw = raw.left(cmt).trimmed();
        if (raw.isEmpty()) continue;
        if (raw.startsWith("##")) {
            const int eq = raw.indexOf('=');
            const QString key = jLabel(QString::fromLatin1(raw.mid(2, eq < 0 ? -1 : eq - 2)));
            const QString val = eq < 0 ? QString() : decode(raw.mid(eq + 1)).trimmed();
            mode.clear();
            if (blocksDone) {   // after the spectrum that is read: only count the others
                if (key == "XYDATA" || key == "XYPOINTS" || key == "PEAKTABLE") ++dataBlocks;
                continue;
            }
            if (key == "END") {
                if (!ys.isEmpty() || !xs.isEmpty()) ++blocksDone;   // the first block with data
                continue;
            }
            const QString form = QString(val).remove(' ').toUpper();
            if (key == "XYDATA" && form.startsWith("(X++(Y..Y))")) mode = "XYDATA";
            else if ((key == "XYPOINTS" || key == "PEAKTABLE") && form.startsWith("(XY..XY)")) mode = "XYPOINTS";
            else if (key == "XYDATA" || key == "XYPOINTS") return fail(error, "JCAMP-DX: data form " + val + " not supported");
            static const QStringList dataKeys{"NPOINTS", "FIRSTX", "LASTX", "XFACTOR", "YFACTOR", "XUNITS", "YUNITS", "DELTAX"};
            if (!lab.contains(key) || dataKeys.contains(key)) lab[key] = val;   // the block with the data gives these
            continue;
        }
        if (blocksDone) continue;
        if (mode == "XYDATA") {
            QVector<double> v;
            bool dif = false;
            if (!asdfLine(raw, &v, &dif)) return fail(error, "JCAMP-DX: can't read the line \"" + QString::fromLatin1(raw.left(40)) + "\"");
            if (prevDif && !v.isEmpty()) v.removeFirst();   // the Y check value repeats the last ordinate
            ys += v;
            prevDif = dif;
        } else if (mode == "XYPOINTS") {
            const QList<QByteArray> parts = QByteArray(raw).replace(';', ' ').replace(',', ' ').simplified().split(' ');
            for (int k = 0; k + 1 < parts.size(); k += 2) {
                xs << parts[k].toDouble();
                ys << (parts[k + 1] == "?" ? NAN : parts[k + 1].toDouble());
            }
        }
    }
    if (ys.isEmpty()) return fail(error, "JCAMP-DX: no spectrum data (XYDATA or XYPOINTS)");
    // a file cut short (or a count that is wrong) would put every point at the wrong wavenumber
    if (lab.contains("NPOINTS")) {
        bool okN = false;
        const int np = lab.value("NPOINTS").toInt(&okN);
        if (okN && np != ys.size())
            return fail(error, QStringLiteral("JCAMP-DX: NPOINTS says %1 points, the data have %2").arg(np).arg(ys.size()));
    }
    const QString xu = lab.value("XUNITS").toUpper();
    const QString xc = QString(xu).remove(' ');
    const bool micro = xc.contains("MICROMET") || xc.contains("MICRON") || xc == "UM" || xc == QString(QChar(0x039C)) + 'M',
               nano = xc.contains("NANOMET") || xc == "NM",
               wavenumbers = xc.contains("1/CM") || xc.contains("CM-1") || xc.contains("CM^-1") || xc.contains(QString::fromUtf8("CM⁻¹")) ||
                             xc.contains("WAVENUMBER");
    if (!xu.isEmpty() && !micro && !nano && !wavenumbers)
        return fail(error, "JCAMP-DX: the abscissa is in " + lab.value("XUNITS") + ", not wavenumbers (1/CM) or a wavelength");
    const double xf = lab.value("XFACTOR", "1").toDouble(), yf = lab.value("YFACTOR", "1").toDouble();
    Spectrum s;
    if (xs.isEmpty()) {
        const double fx = lab.value("FIRSTX").toDouble(), lx = lab.value("LASTX").toDouble();
        const int m = int(ys.size());
        for (int k = 0; k < m; ++k) s.x << (m > 1 ? fx + (lx - fx) * k / (m - 1) : fx);
    } else {
        for (double x : xs) s.x << x * (xf ? xf : 1);
    }
    for (double y : ys) s.y << y * (yf ? yf : 1);
    if (micro) for (double& x : s.x) x = 1e4 / x;
    else if (nano) for (double& x : s.x) x = 1e7 / x;
    const QString yu = lab.value("YUNITS").toUpper();
    if (yu.contains("ABSORB")) s.ordinate = kAbs;
    else if (yu.contains("TRANSM") || yu.startsWith("%T")) {
        s.ordinate = kPercentT;
        // LibreIR's own files say which: up to 0.11.7 percent, from 0.11.8 a fraction as JCAMP-DX means; other writers:
        // guessed from the values (a maximum up to 2: a fraction)
        static const QRegularExpression own(QStringLiteral(R"(^LibreIR (\d+)\.(\d+)\.(\d+)$)"));
        const QRegularExpressionMatch m = own.match(lab.value("ORIGIN").trimmed());
        bool fraction;
        if (yu.contains('%') || yu.contains("PERCENT")) fraction = false;
        else if (m.hasMatch()) {
            const int a = m.captured(1).toInt(), b = m.captured(2).toInt(), c = m.captured(3).toInt();
            fraction = a > 0 || b > 11 || (b == 11 && c >= 8);   // from 0.11.8
        } else {
            guessTransmittanceScale(&s, 2);   // (multiplies a fraction by 100)
            fraction = false;
        }
        if (fraction) for (double& y : s.y) y *= 100;   // shown as %
    } else if (yu.contains("REFLECT") || yu.contains("KUBELKA")) {   // shown as it is, labelled
        s.ordinate = kProcessed;
        s.meta["y_label"] = yu.contains("KUBELKA") ? QStringLiteral("Kubelka-Munk") : "Reflectance (" + lab.value("YUNITS") + ")";
    } else s.ordinate = lab.contains("$PROCESSING") ? kProcessed : kSingleChannel;
    // LibreIR's processing record: a normalised or derivative spectrum (arbitrary units) stays what it is
    if (lab.contains("$MEASUREDON")) s.meta["measured_on"] = lab.value("$MEASUREDON");
    for (const QString& k : kKept)
        if (const QString l = "$" + QString(k).remove('_').toUpper(); lab.contains(l)) s.meta[k] = lab.value(l);
    if (lab.contains("$PROCESSING")) s.meta["processing"] = lab.value("$PROCESSING");
    if (lab.contains("$PEAKS")) s.meta["peaks"] = lab.value("$PEAKS");
    if (lab.contains("$YLABEL")) s.meta["y_label"] = lab.value("$YLABEL");
    if (dataBlocks > 0) addNote(&s, QStringLiteral("the first of %1 spectra in the file").arg(dataBlocks + 1));
    s.title = lab.value("TITLE");
    s.meta["source"] = "JCAMP-DX";
    if (lab.contains("ORIGIN")) s.meta["origin"] = lab.value("ORIGIN");
    *out = s;
    return true;
}

bool readJcamp(const QString& path, Spectrum* out, QString* error) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    if (!parseJcamp(decodeText(f.readAll()).toUtf8(), out, error)) return false;   // (any encoding; a byte order mark dropped)
    if (out->title.isEmpty()) out->title = QFileInfo(path).completeBaseName();
    return true;
}

void readOrigin(const QString& path, Spectrum* s) {
    if (s->meta.contains("measured_on")) return;
    const QFileInfo info(path);
    QFile side(info.path() + "/" + info.completeBaseName() + ".json");
    if (info.suffix() == "0" && side.open(QIODevice::ReadOnly)) {
        const QString on = QJsonDocument::fromJson(side.readAll()).object()["meta"].toObject()["measured_on"].toString();
        if (!on.isEmpty()) s->meta["measured_on"] = on;
    }
    if (!s->meta.contains("measured_on") && s->meta["srn"].toString().trimmed() == "SIM") s->meta["measured_on"] = "the simulator";
}

bool readSpectrumFile(const QString& path, Spectrum* out, QString* error, const FtOptions* ft) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    const QByteArray head = f.read(4), start = f.read(508);
    f.close();
    if (head == QByteArray("\x0a\x0a\xfe\xfe", 4)) {
        if (!readSpecFileSpectrum(path, out, error, ft)) return false;
        readOrigin(path, out);
        return true;
    }
    if (decodeText(head + start).trimmed().startsWith("##")) return readJcamp(path, out, error);   // (also UTF-16, a byte order mark)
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
