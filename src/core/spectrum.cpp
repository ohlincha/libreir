#include "core/spectrum.h"
#include <algorithm>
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
    if (const QString n = displayName(*this); n != title) o["name"] = n;   // "title (file name)"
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

QString csvField(const QString& v) {
    if (!v.contains(',') && !v.contains(';') && !v.contains('"') && !v.contains('\n') && !v.contains('\r') && !v.contains('\t')) return v;
    return '"' + QString(v).replace('"', "\"\"") + '"';
}

QByteArray toCsv(const Spectrum& s) {
    QByteArray b;
    b += "# LibreIR " LIBREIR_VERSION "\n";
    if (!s.title.isEmpty()) {   // a title with a line break or a leading quote: as JSON, read back as it was
        const bool json = s.title.contains('\n') || s.title.contains('\r') || s.title.startsWith('"');
        b += "# title: " + (json ? QJsonDocument(QJsonArray{s.title}).toJson(QJsonDocument::Compact).mid(1).chopped(1) : s.title.toUtf8()) + "\n";
    }
    if (s.time.isValid()) b += "# time: " + s.time.toString(Qt::ISODate).toUtf8() + "\n";
    // every setting, read back as it was: objects and arrays as JSON, a text that reads as a number in quotes
    static const QStringList notWritten{"y_column", "y_units", "scale_guessed", "file_name"};
    for (auto it = s.meta.begin(); it != s.meta.end(); ++it) {
        if (notWritten.contains(it.key())) continue;
        const QJsonValue v = it.value();
        QByteArray text;
        if (v.isObject()) text = QJsonDocument(v.toObject()).toJson(QJsonDocument::Compact);
        else if (v.isArray()) text = QJsonDocument(v.toArray()).toJson(QJsonDocument::Compact);
        else {
            text = v.toVariant().toString().toUtf8();
            bool number = false;
            text.toDouble(&number);
            if (v.isString() && (number || text == "true" || text == "false" || text.startsWith('{') || text.startsWith('[') || text.startsWith('"')))
                text = QJsonDocument(QJsonArray{v}).toJson(QJsonDocument::Compact).mid(1).chopped(1);   // "\"1\""
        }
        text.replace('\n', ' ').replace('\r', ' ');
        b += "# " + it.key().toUtf8() + ": " + text + "\n";
    }
    b += "wavenumber_cm-1," + csvField(s.meta.value("y_column").toString(yName(s.ordinate))).toUtf8() + "\n";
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
// the text outside double quotes ("film, dry" hides its comma)
QString outsideQuotes(const QString& t) {
    QString o;
    bool q = false;
    for (QChar c : t) {
        if (c == '"') q = !q;
        else if (!q) o += c;
    }
    return o;
}
// cells split at `sep` outside quotes; "" inside quotes is one quote; line breaks inside quotes kept
QStringList splitQuoted(const QString& t, QChar sep) {
    QStringList out;
    QString cell;
    bool q = false;
    for (int i = 0; i < t.size(); ++i) {
        const QChar c = t[i];
        if (q) {
            if (c != '"') cell += c;
            else if (i + 1 < t.size() && t[i + 1] == '"') { cell += '"'; ++i; }
            else q = false;
        } else if (c == '"') q = true;
        else if (c == sep || (sep == ' ' && c == '\t')) { out << cell.trimmed(); cell.clear(); }
        else cell += c;
    }
    out << cell.trimmed();
    return out;
}
// One row of a table. ';' separates cells (empty cells kept); else tabs (empty cells kept); else runs of blanks;
// else ',' (empty cells kept). Decimal commas are read when another separator is used.
QStringList splitCells(const QString& line) {
    static const QRegularExpression ws("[\t ]+");
    const QString t = line.trimmed();
    if (t.contains('"')) {   // quoted text cells: split outside the quotes
        const QString bare = outsideQuotes(t);
        const QChar sep = bare.contains(';') ? QChar(';') : bare.contains('\t') ? QChar('\t') : bare.contains(',') ? QChar(',') : QChar();
        if (!sep.isNull()) {
            QStringList p = splitQuoted(t, sep);
            if (sep != ',')
                for (QString& c : p)
                    if (decimalComma(c)) c.replace(',', '.');
            return p;
        }
    }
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
// The column names: split at ';', else tabs, else ',', else blanks (names may hold blanks: "Wavelength (nm)"), each
// outside quotes: a quoted name keeps its commas, doubled quotes and line breaks ("film, dry (%T)")
QStringList headerCells(const QString& line) {
    const QString t = line.trimmed();
    const QString bare = outsideQuotes(t);
    const QChar sep = bare.contains(';') ? QChar(';') : bare.contains('\t') ? QChar('\t') : bare.contains(',') ? QChar(',') : QChar(' ');
    QStringList p = splitQuoted(t, sep);
    if (sep == ' ') p.removeAll(QString());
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

namespace {
// a column that is not a spectrum: a deviation, an error, an uncertainty
bool notASpectrum(const QString& name) {
    const QString h = name.toLower().trimmed();
    if (h.contains(QChar(0xB1)) || h.contains(QLatin1String("+/-"))) return true;
    static const QRegularExpression w(QStringLiteral(
        "(^|[^a-z])(sd|s\\.d\\.|std|stdev|stddev|sem|rsd|sigma|deviation|error|errors|err|uncertainty)([^a-z]|$)"));
    return h.contains(w);
}
// a value of LibreIR's own header: JSON (objects, arrays, a quoted text), true/false, a number, else the text
QJsonValue headerValue(const QString& v) {
    if (v.startsWith('{') || v.startsWith('[') || v.startsWith('"')) {
        const QJsonDocument d = QJsonDocument::fromJson(("[" + v + "]").toUtf8());
        if (d.isArray() && d.array().size() == 1) return d.array().first();
    }
    if (v == "true" || v == "false") return v == "true";
    bool ok = false;
    const double x = v.toDouble(&ok);
    return ok && std::isfinite(x) ? QJsonValue(x) : QJsonValue(v);
}

// What a column holds, from its heading's unit (never from the rest of a title)
enum class Q { None, Abs, PctT, T, Refl, KM, Single, Processed, Wavenumber, Wavelength, Other };
bool spectral(Q q) { return q != Q::Other && q != Q::Wavenumber && q != Q::Wavelength; }

// a unit or a symbol on its own: "A", "%T", "cm-1", "K"
Q symbolQ(QString u) {
    u = u.trimmed().toLower();
    u.remove(' ');
    if (u.isEmpty()) return Q::None;
    static const QStringList abs{"a", "abs", "abs.", "absorbance"};
    static const QStringList pct{"%t", "t%", "%transmittance", "transmittance%", "%transmission", "transmission%"};
    static const QStringList frac{"t", "transmittance", "transmission"};
    static const QStringList refl{"r", "%r", "r%", "reflectance", "%reflectance"};
    static const QStringList km{"k-m", "km", "kubelka-munk", "f(r)"};
    static const QStringList wn{"cm-1", "cm^-1", "1/cm", QString::fromUtf8("cm⁻¹"), "wavenumber", "wavenumbers"};
    static const QStringList wl{"nm", "um", QString::fromUtf8("µm"), QString::fromUtf8("μm"), "micron", "microns", "wavelength"};
    static const QStringList other{"k", QString::fromUtf8("°c"), "c", "degc", QString::fromUtf8("°f"), "s", "ms", "min", "h",
                                   "v", "mv", "ma", QString::fromUtf8("µa"), "pa", "kpa", "mpa", "bar", "mbar", "torr", "g",
                                   "mg", "kg", "hz", "%rh", "mm", "m", "ohm", QString::fromUtf8("ω")};
    if (abs.contains(u)) return Q::Abs;
    if (pct.contains(u)) return Q::PctT;
    if (frac.contains(u)) return Q::T;
    if (refl.contains(u)) return Q::Refl;
    if (km.contains(u)) return Q::KM;
    if (wn.contains(u)) return Q::Wavenumber;
    if (wl.contains(u)) return Q::Wavelength;
    if (other.contains(u)) return Q::Other;
    return Q::None;
}
// the words of a heading: "Absorbance (a.u.)", "transmittance_percent", "Film 1 Reflectance", "Temperature"
Q wordsQ(const QString& text) {
    const QString h = text.toLower();
    if (h.contains("absorb")) return Q::Abs;
    if (h.contains("transm")) return h.contains('%') || h.contains("percent") ? Q::PctT : Q::T;
    if (h.contains("kubelka")) return Q::KM;
    if (h.contains("reflect")) return Q::Refl;
    if (h.contains("single")) return Q::Single;
    static const QRegularExpression other(
        R"((^|[^a-z])(temperature|temp|time|pressure|voltage|potential|current|humidity|mass|weight|depth|position)([^a-z]|$))");
    if (h.contains(other)) return Q::Other;
    if (h.contains("wavenumber")) return Q::Wavenumber;
    if (h.contains("wavelength") || h.contains("lambda")) return Q::Wavelength;
    return Q::None;
}
// One reading for every column: "%T", "Film (%T)", "film A", "Sample [A]", "Temperature (K)", "Absorbance (a.u.)"
Q headingQ(const QString& name) {
    const QString h = name.trimmed().toLower();
    if (h.isEmpty()) return Q::None;
    if (h.startsWith("d_") || h.startsWith("d2_") || h.contains("normalised") || h.contains("normalized") || h == "processed")
        return Q::Processed;   // normalised or a derivative: not absorbance any more
    static const QRegularExpression sp(R"([\s_]+)");
    static const QStringList symbolWord{"a", "abs", "abs.", "%t", "t%", "%r", "r%", "k-m"};
    const QStringList words = h.split(sp, Qt::SkipEmptyParts);
    if (words.isEmpty()) return Q::None;   // only blanks and underscores: no words, no unit
    if (symbolWord.contains(words.last())) return symbolQ(words.last());   // its last word: "film A"
    // the units in brackets, the last first: "Film (%T)", "Temperature (K)", "Film (%T) (mix.csv)"
    static const QRegularExpression br(R"(\(([^()]*)\)|\[([^\[\]]*)\])");
    QStringList inside;
    for (auto it = br.globalMatch(h); it.hasNext();) {
        const auto m = it.next();
        inside.prepend(m.captured(1) + m.captured(2));
    }
    for (const QString& u : inside)
        if (const Q q = symbolQ(u); q != Q::None) return q;
    if (const Q q = symbolQ(h); q != Q::None) return q;   // the heading a unit itself: "A", "%T", "K"
    if (symbolWord.contains(words.first())) return symbolQ(words.first());   // "%T film"
    static const QRegularExpression lead(R"(^(%t|t%|%r|r%)[(\[])");   // "%T(sample)", as read before
    if (const auto m = lead.match(h); m.hasMatch()) return symbolQ(m.captured(1));
    return wordsQ(h);
}
// the column's quantity given to its spectrum (Q::None: the default, absorbance)
void applyQ(Spectrum* s, Q q, const QString& name) {
    switch (q) {
    case Q::Abs: s->ordinate = kAbs; break;
    case Q::PctT: s->ordinate = kPercentT; break;
    case Q::T:   // no scale said: a fraction when no value is above 1
        s->ordinate = kPercentT;
        guessTransmittanceScale(s, 1);
        break;
    case Q::Refl:
    case Q::KM: {   // reflectance or Kubelka-Munk: shown as it is
        s->ordinate = kProcessed;
        const QString word = q == Q::KM ? QStringLiteral("Kubelka-Munk") : QStringLiteral("Reflectance");
        const bool says = name.contains(q == Q::KM ? "ubelka" : "eflect", Qt::CaseInsensitive);
        s->meta["y_label"] = name.isEmpty() ? word : says ? name : word + " (" + name + ")";
        break;
    }
    case Q::Single: s->ordinate = kSingleChannel; break;
    case Q::Processed: s->ordinate = kProcessed; break;
    case Q::Other:
    case Q::Wavenumber:
    case Q::Wavelength:   // a file's only column of another quantity: shown as it is, never as absorbance
        s->ordinate = kProcessed;
        s->meta["y_label"] = name;
        break;
    case Q::None: break;
    }
}
// values that can be the quantity given (a column without a unit read in the first column's)
bool plausible(const Spectrum& s) {
    double lo = INFINITY, hi = -INFINITY;
    for (double y : s.y)
        if (std::isfinite(y)) { lo = std::min(lo, y); hi = std::max(hi, y); }
    if (s.ordinate == kAbs) return lo >= -1 && hi <= 10;
    if (s.ordinate == kPercentT) return lo >= -10 && hi <= 200;
    return true;
}
}  // namespace

bool readCsv(const QString& path, Spectrum* out, QString* error) {
    QVector<Spectrum> all;
    if (!readCsvSpectra(path, &all, nullptr, error)) return false;
    *out = all.first();
    return true;
}

bool readCsvSpectra(const QString& path, QVector<Spectrum>* outList, QStringList* notesOut, QString* error, QStringList* listedOut) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return fail(error, "can't open " + path);
    Spectrum s;   // the file's own title, time and header: shared by its spectra
    s.title = QFileInfo(path).completeBaseName();
    static const QRegularExpression eol("\r\n|\r|\n");
    QString header;   // the text line just above the numbers: the column names
    QVector<QStringList> rows;
    bool own = false, comparison = false, first = true;
    static const QRegularExpression wnName(QString::fromUtf8(R"(cm-1|cm\^-1|cm⁻¹|1/cm|wavenumber)"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression nm(R"((^|[^a-z])nm([^a-z]|$)|nanomet)");
    static const QRegularExpression um(QString::fromUtf8(R"((^|[^a-z])(um|µm|μm)([^a-z]|$)|micromet|micron)"));
    auto axisText = [&](const QString& name) {
        const QString n = name.trimmed().toLower();
        return wnName.match(n).hasMatch() || nm.match(n).hasMatch() || um.match(n).hasMatch() || n.contains("wavelength") || n.contains("lambda");
    };
    QList<int> headerAxes;   // the heading's axis columns (named so): a row is data when one of them holds a number
    int headerSize = 0;
    auto setHeader = [&](const QString& l) {
        header = l;
        const QStringList h = headerCells(l);
        headerSize = h.size();
        headerAxes.clear();
        for (int k = 0; k < h.size(); ++k)
            if (axisText(h[k])) headerAxes << k;
    };
    auto finiteAt = [](const QStringList& c, int k) {
        bool ok = false;
        const double v = c.value(k).toDouble(&ok);
        return ok && std::isfinite(v);
    };
    // a row that looks like numbers: at least two, more numbers than text, as many cells as the heading
    auto mostlyNumbers = [&](const QStringList& c) {
        int n = 0, t = 0;
        for (int k = 0; k < c.size(); ++k)
            if (!c[k].trimmed().isEmpty()) ++(finiteAt(c, k) ? n : t);
        return n >= 2 && n > t && int(c.size()) == headerSize;
    };
    bool loose = false;   // the rows so far began without a number in the first column or an axis column
    const QStringList lines = decodeText(f.readAll()).split(eol);
    static const QRegularExpression opensQuote(R"(^\s*"|[,;\t]\s*")");
    for (int li = 0; li < lines.size(); ++li) {
        QString line = lines[li];
        // a quoted heading may hold line breaks: on until its quotes close, only when the line opens a quoted cell and
        // a few lines close it (an inch mark, 2" wafer, never takes the file with it)
        if (rows.isEmpty() && !line.trimmed().startsWith('#') && line.count('"') % 2 == 1 && line.contains(opensQuote)) {
            QString joined = line;
            int j = li;
            while (joined.count('"') % 2 == 1 && j + 1 < lines.size() && j - li < 8) {
                const QString next = lines[j + 1];
                if (!next.contains('"') && splitCells(next).size() >= 2 && finiteAt(splitCells(next), 0)) break;   // the numbers
                joined += "\n" + next;
                ++j;
            }
            if (joined.count('"') % 2 == 0) {
                line = joined;
                li = j;
            }
        }
        const QString l = line.trimmed();
        if (l.isEmpty()) continue;
        if (first) {
            comparison = l.startsWith("# LibreIR ") && l.contains(" comparison");
            own = l.startsWith("# LibreIR ") && !comparison;   // LibreIR's own spectrum: everything it wrote
        }
        first = false;
        if (l.startsWith('#')) {   // LibreIR's header: what was done to the data (processed files read back as such)
            static const QStringList keep{"processing", "y_label", "peaks", "measured_on"};
            static const QStringList never{"source", "y_column", "y_units", "scale_guessed", "file_name"};
            const QString k = l.mid(1).section(':', 0, 0).trimmed(), v = l.section(':', 1).trimmed();
            if (!l.contains(':') || k.isEmpty() || k.contains(' ')) continue;
            if (keep.contains(k) || kKept.contains(k)) s.meta[k] = v.startsWith('"') ? headerValue(v) : QJsonValue(v);
            else if (own && k == "title") s.title = v.startsWith('"') ? headerValue(v).toString() : v;
            else if (own && k == "time") s.time = QDateTime::fromString(v, Qt::ISODate);
            else if (own && !never.contains(k)) s.meta[k] = headerValue(v);   // the settings, as measured
            continue;
        }
        const QStringList c = splitCells(line);   // (untrimmed: a trailing tab is an empty cell)
        bool a = false;
        const double x = c.value(0).toDouble(&a);
        if (a && !std::isfinite(x)) continue;
        // data: a number in the first column (as always), else in an axis column of the heading (an SD or a label
        // first), else a row of numbers under a heading of as many cells (an empty first cell)
        bool byRule = false;
        const bool data = a || std::any_of(headerAxes.begin(), headerAxes.end(), [&](int k) { return finiteAt(c, k); }) ||
                          (byRule = !header.isEmpty() && mostlyNumbers(c));
        if (!data) {
            const bool anyNumber = std::any_of(c.begin(), c.end(), [](const QString& v) { bool ok; v.toDouble(&ok); return ok; });
            if (rows.isEmpty()) setHeader(l);
            else if (anyNumber) rows << c;   // a comparison's shorter first spectrum: the others go on
            else if (loose) {   // a text line after rows read only by the last rule: those were no data, this is the heading
                rows.clear();
                setHeader(l);
                loose = false;
            }
            continue;
        }
        if (rows.isEmpty()) loose = byRule;
        else if (!byRule) loose = false;
        rows << c;
    }
    if (rows.isEmpty()) return fail(error, "no data in " + path);
    const QStringList names = headerCells(header);
    auto name = [&](int k) { return names.value(k).trimmed(); };
    int columns = 2;
    for (const QStringList& r : rows) columns = std::max(columns, int(r.size()));
    auto monotonic = [&](int k) {
        QVector<double> v;
        for (const QStringList& r : rows) {
            bool ok = false;
            const double y = r.value(k).toDouble(&ok);
            if (ok && std::isfinite(y)) v << y;
        }
        bool up = v.size() >= 2, down = up;
        for (int i = 1; i < v.size(); ++i) { up = up && v[i] > v[i - 1]; down = down && v[i] < v[i - 1]; }
        return up || down;
    };
    auto axisNamed = [&](int k) { return axisText(name(k)); };
    // deviations and errors first: never an axis, never a spectrum (a file's only second column is read all the same)
    // LibreIR's comparison: "name cm-1,name unit" pairs, split into title and unit first; only the unit is read
    // (a title may say "4 cm-1", "std" or "(%T)")
    QVector<bool> pairX(columns, false), pairY(columns, false);
    QStringList titleOf, unitOf;
    for (int k = 0; k < columns; ++k) {
        titleOf << QString();
        unitOf << name(k);
    }
    if (comparison)
        for (int k = 0; k + 1 < columns; ++k) {
            const QString xn = name(k);
            if (!xn.endsWith(" cm-1") || !name(k + 1).startsWith(xn.chopped(5) + ' ')) continue;
            pairX[k] = pairY[k + 1] = true;
            titleOf[k] = titleOf[k + 1] = xn.chopped(5);
            unitOf[k] = QStringLiteral("cm-1");
            unitOf[k + 1] = name(k + 1).mid(xn.size() - 4);
            ++k;
        }
    QVector<bool> sd(columns, false);
    if (columns > 2)
        for (int k = 0; k < columns; ++k) sd[k] = !pairX[k] && notASpectrum(unitOf[k]);
    // the axis: the first column that is one (a unit in its heading, or values in order); each further "... cm-1" in a
    // comparison gives the axis of the columns after it
    int axis = -1;
    for (int k = 0; k < columns && axis < 0; ++k)
        if (!sd[k] && !pairY[k] && (pairX[k] || axisNamed(k) || monotonic(k))) axis = k;
    for (int k = 0; k < columns && axis < 0; ++k)
        if (!sd[k] && !pairY[k]) axis = k;
    if (axis < 0) axis = 0;
    QVector<int> xOf(columns, axis);
    QVector<bool> isX(columns, false);
    isX[axis] = true;
    for (int k = axis + 1; k < columns; ++k) {
        isX[k] = pairX[k] || (!pairY[k] && !sd[k] && k + 1 < columns && wnName.match(name(k)).hasMatch() && (comparison || monotonic(k)));
        xOf[k] = isX[k] ? k : xOf[k - 1];
    }
    QList<int> data;
    int spectraColumns = 0;
    for (int k = 0; k < columns; ++k)
        if (!isX[k]) {
            data << k;
            spectraColumns += !sd[k];
        }
    QStringList leftOut, empty, other, noUnit, notes;
    QVector<Spectrum> list;
    Q firstQ = Q::None;
    bool firstFromHeading = false;
    for (int k : data) {
        const QString colName = name(k);
        if (sd[k]) { leftOut << colName; continue; }
        Spectrum c = s;
        const int xc = xOf[k];
        for (const QStringList& r : rows) {
            bool a = false, b = false;
            const double x = r.value(xc).toDouble(&a), y = r.value(k).toDouble(&b);
            if (!a || !std::isfinite(x)) continue;
            c.x << x;
            c.y << (b ? y : NAN);
        }
        bool any = false;
        for (double y : c.y) any = any || std::isfinite(y);
        if (!any && spectraColumns > 1) { if (!colName.isEmpty()) empty << colName; continue; }
        if (c.isEmpty()) continue;
        // the header names the axis and the ordinate
        const QString xName = name(xc).toLower();
        double toWavenumber = 0;   // x in nm (1e7) or µm (1e4)
        if (nm.match(xName).hasMatch()) toWavenumber = 1e7;
        else if (um.match(xName).hasMatch()) toWavenumber = 1e4;
        else if (xName.contains("wavelength") || xName.contains("lambda"))
            return fail(error, "the column \"" + name(xc) + "\" gives no unit (nm or µm) in " + path);
        if (toWavenumber > 0) {
            for (double& v : c.x) v = v > 0 ? toWavenumber / v : NAN;
            for (int i = c.size() - 1; i >= 0; --i)
                if (!std::isfinite(c.x[i])) { c.x.remove(i); c.y.remove(i); }
            if (c.isEmpty()) return fail(error, "no wavelength above 0 in " + path);
            c.meta["converted_from"] = toWavenumber > 1e6 ? "nm" : "µm";
        }
        // the quantity from the heading's unit; in a comparison ("film cm-1,film A") the unit after the spectrum's name
        QString unit = unitOf[k], title = titleOf[k];
        if (!pairY[k] && isX.count(true) > 1) {
            const QString xn = name(xc);
            if (xn.endsWith(" cm-1") && colName.startsWith(xn.chopped(5) + ' ')) {
                title = xn.chopped(5);
                unit = colName.mid(title.size() + 1);
            }
        }
        Q q = Q::None;
        if (pairY[k]) {   // as LibreIR wrote it: its ordinate, else the label of a processed spectrum, kept as written
            if (unit == kAbs) q = Q::Abs;
            else if (unit == kPercentT) q = Q::PctT;
            else if (unit == kSingleChannel) q = Q::Single;
            else {
                q = Q::Processed;
                if (unit != kProcessed) c.meta["y_label"] = unit;
            }
        } else q = headingQ(unit);
        const bool fromHeading = q != Q::None;
        if (!spectral(q) && spectraColumns > 1) { other << colName; continue; }   // a temperature, a second axis: listed
        if (list.isEmpty()) {
            if (q == Q::None)   // the first column names nothing: the words of the whole line (the text above the numbers)
                if (const Q w = wordsQ(header); spectral(w)) q = w;
            applyQ(&c, q, unit);
            firstQ = q;
            firstFromHeading = fromHeading;
        } else if (q == Q::None) {   // no unit: the first column's, when its heading said it and the values fit it
            if (!firstFromHeading) { noUnit << colName; continue; }
            applyQ(&c, firstQ, colName);
            if (!plausible(c)) { noUnit << colName; continue; }
        } else applyQ(&c, q, unit);
        if (spectraColumns > 1) c.title = colName.isEmpty() ? QStringLiteral("%1 column %2").arg(s.title).arg(k + 1) : colName;
        if (!title.isEmpty()) c.title = title;
        list << c;
    }
    if (list.isEmpty()) {
        const QStringList what = leftOut + empty + other + noUnit;
        return fail(error, what.isEmpty() ? "no data in " + path : "no spectrum in " + path + " (only " + what.join(", ") + ")");
    }
    if (!leftOut.isEmpty()) notes << QStringLiteral("Left out, not spectra: %1.").arg(leftOut.join(", "));
    if (!empty.isEmpty()) notes << QStringLiteral("Left out, no numbers: %1.").arg(empty.join(", "));
    if (!other.isEmpty()) notes << QStringLiteral("Listed, not shown (not a spectrum's quantity): %1.").arg(other.join(", "));
    if (!noUnit.isEmpty()) notes << QStringLiteral("Listed, not shown (the heading names no absorbance or %T unit): %1.").arg(noUnit.join(", "));
    if (notesOut) *notesOut = notes;
    if (listedOut) *listedOut = other + noUnit;
    *outList = list;
    return true;
}

// ---- a file as the window opens it
QString displayName(const Spectrum& s) {
    const QString file = s.meta["file_name"].toString();
    if (file.isEmpty() || s.title.isEmpty() || s.title == file || s.title == QFileInfo(file).completeBaseName()) return s.title;
    return s.title + " (" + file + ")";
}

QString OpenedSpectra::text() const {
    QStringList t;
    if (!message.isEmpty()) t << message;
    t << notes;
    return t.join(' ');
}

// neither a spectrometer file nor JCAMP-DX (as readSpectrumFile tells them apart)
static bool isCsvFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    const QByteArray head = f.read(512);
    return !head.startsWith(QByteArray("\x0a\x0a\xfe\xfe", 4)) && !decodeText(head).trimmed().startsWith("##");
}

// the quantity, not its label: two reflectance spectra of different films are one quantity
static QString quantityOf(const Spectrum& s) {
    if (s.ordinate == kAbs) return QStringLiteral("absorbance");
    if (s.ordinate == kPercentT) return QStringLiteral("%T");
    if (s.ordinate == kSingleChannel) return QStringLiteral("single channel");
    const QString label = s.meta.value("y_label").toString();
    const Q q = headingQ(label);
    if (q == Q::Refl) return QStringLiteral("reflectance");
    if (q == Q::KM) return QStringLiteral("Kubelka-Munk");
    return label.isEmpty() ? QStringLiteral("processed") : label;
}

bool openSpectra(const QString& path, OpenedSpectra* out, QString* error, const FtOptions* ft, const QString& into) {
    OpenedSpectra o;
    QVector<Spectrum> all;
    QStringList listedByReader;
    if (isCsvFile(path)) {
        if (!readCsvSpectra(path, &all, &o.notes, error, &listedByReader)) return false;
    } else {
        Spectrum s;
        if (!readSpectrumFile(path, &s, error, ft)) return false;
        all << s;
    }
    const QString file = QFileInfo(path).fileName();
    for (Spectrum& s : all) s.meta["file_name"] = file;
    const Spectrum& first = all.first();
    auto aOrT = [](const QString& ord) { return ord == kAbs || ord == kPercentT; };
    // one quantity: the window's (A or %T) when given, else the first spectrum's
    const QString target = aOrT(first.ordinate) && aOrT(into) ? into : first.ordinate;
    const QString quantity = aOrT(target) ? (target == kAbs ? QStringLiteral("absorbance") : QStringLiteral("%T")) : quantityOf(first);
    QStringList converted, nonPositive, noPoint, otherUnit;
    for (const Spectrum& s : all) {
        if (s.ordinate == target && quantityOf(s) == quantity) {
            o.shown << s;
            continue;
        }
        const QString listedName = s.title + " (" + quantityOf(s) + ")";
        if (!aOrT(target) || !aOrT(s.ordinate)) {
            o.listed << listedName;
            otherUnit << listedName;
            continue;
        }
        // %T -> A: A = 2 - log10 %T (%T <= 0 has no absorbance: left out, counted); A -> %T: 100 * 10^-A
        Spectrum c = s;
        c.x.clear();
        c.y.clear();
        int dropped = 0, finite = 0;
        for (int k = 0; k < s.size(); ++k) {
            double y = s.y[k];
            if (std::isfinite(y)) {
                if (target == kAbs) {
                    if (y <= 0) { ++dropped; continue; }
                    y = 2.0 - std::log10(y);
                } else {
                    y = 100.0 * std::pow(10.0, -y);
                    if (!std::isfinite(y)) { ++dropped; continue; }
                }
                ++finite;
            }
            c.x << s.x[k];
            c.y << y;
        }
        c.ordinate = target;
        c.meta["converted_ordinate_from"] = s.ordinate;   // (converted_from keeps a wavelength axis: nm, µm)
        c.meta.remove("y_label");
        if (dropped) nonPositive << QStringLiteral("%1 point%2 of %3").arg(dropped).arg(dropped == 1 ? "" : "s", s.title);
        if (finite == 0) {   // nothing left to plot
            o.listed << listedName;
            noPoint << listedName;
            continue;
        }
        o.shown << c;
        converted << s.title;
    }
    o.listed << listedByReader;
    if (!converted.isEmpty())
        o.notes << (target == kAbs ? QStringLiteral("Converted to absorbance (A = 2 − log10 %T): %1.").arg(converted.join(", "))
                                   : QStringLiteral("Converted to %T (%T = 100·10^−A): %1.").arg(converted.join(", ")));
    if (!nonPositive.isEmpty())
        o.notes << (target == kAbs ? QStringLiteral("Left out (%T ≤ 0 has no absorbance): %1.").arg(nonPositive.join(", "))
                                   : QStringLiteral("Left out (no %T value): %1.").arg(nonPositive.join(", ")));
    if (!noPoint.isEmpty()) o.notes << QStringLiteral("Listed, not shown (no point converts to %1): %2.").arg(quantity, noPoint.join(", "));
    if (!otherUnit.isEmpty())
        o.notes << QStringLiteral("Listed, not shown (one plot, one quantity: %1): %2.").arg(quantity, otherUnit.join(", "));
    if (o.shown.isEmpty()) return fail(error, "nothing to show from " + path + ": " + o.notes.join(' '));
    if (all.size() > 1)
        o.message = o.shown.size() == all.size() ? QStringLiteral("Opened %1 spectra from %2.").arg(o.shown.size()).arg(file)
                                       : QStringLiteral("Opened %1 spectra from %2, %3 shown.").arg(all.size()).arg(file).arg(o.shown.size());
    *out = o;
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
    if (lab.contains("LONGDATE")) {   // the measurement time ("2027/01/02 09:30:00", or with fractions of a second, or the day only)
        const QString d = lab.value("LONGDATE").trimmed();
        for (const char* form : {"yyyy/MM/dd HH:mm:ss", "yyyy/MM/dd HH:mm", "yyyy/MM/dd"}) {
            s.time = QDateTime::fromString(d.left(int(qstrlen(form))), QString::fromLatin1(form));
            if (s.time.isValid()) break;
        }
    }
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
