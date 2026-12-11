#include "core/processing.h"

#include <QJsonArray>
#include <QStringList>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace ir {

// ------------------------------------------------------------------------------------------- settings

QJsonObject Processing::toJson() const {
    QJsonObject o{{"smooth", smooth}, {"order", order}, {"normalise", normalise}, {"derivative", derivative},
                  {"peaks", peaks}, {"snr", snr}};
    if (regionHi > regionLo) o["region"] = QJsonArray{regionLo, regionHi};   // set once (normalise region, offset)
    return o;
}

static bool bad(QString* e, const QString& m) {
    if (e) *e = m;
    return false;
}

// a whole number: a JSON number without a fraction, or a string that is one
static bool wholeNumber(const QJsonValue& v, int* out) {
    double d = NAN;
    if (v.isDouble()) d = v.toDouble();
    else if (v.isString()) {
        bool okNum = false;
        d = v.toString().trimmed().toDouble(&okNum);
        if (!okNum) return false;
    } else return false;
    if (!std::isfinite(d) || d != std::floor(d) || std::abs(d) > 1e6) return false;
    *out = int(d);
    return true;
}
static bool boolean(const QJsonValue& v, bool* out) {
    if (v.isBool()) *out = v.toBool();
    else if (v.isString() && (v.toString() == "true" || v.toString() == "false")) *out = v.toString() == "true";
    else return false;
    return true;
}

bool Processing::fromJson(const QJsonObject& o, Processing* out, QString* error) {
    Processing p = *out;
    if (o.contains("smooth")) {
        const QJsonValue v = o["smooth"];
        int n = 0;
        bool b = false;
        if (v.isString() && (v.toString() == "off" || v.toString() == "none")) n = 0;
        else if (boolean(v, &b)) n = b ? std::max(p.smooth, 9) : 0;
        else if (!wholeNumber(v, &n) || (n != 0 && (n < 5 || n > 51 || n % 2 == 0)))
            return bad(error, "smooth: an odd number of points from 5 to 51, or 0 (off)");
        p.smooth = n;
    }
    if (o.contains("order")) {
        int n = 0;
        if (!wholeNumber(o["order"], &n) || n < 2 || n > 4) return bad(error, "order: 2, 3 or 4");
        p.order = n;
    }
    if (o.contains("normalise") || o.contains("normalize")) {
        const QJsonValue v = o.contains("normalise") ? o["normalise"] : o["normalize"];
        QString n = v.toString();
        if (n == "min-max" || n == "min_max") n = "minmax";
        static const QStringList modes{"none", "area", "max", "minmax", "region", "offset"};
        if (!v.isString() || !modes.contains(n)) return bad(error, "normalise: none, area, max, minmax, region or offset");
        p.normalise = n;
    }
    if (o.contains("region")) {
        QVector<double> v;
        const QJsonValue r = o["region"];
        if (r.isArray())
            for (const QJsonValue& x : r.toArray()) v << (x.isDouble() ? x.toDouble() : NAN);
        else if (r.isString())
            for (const QString& s : r.toString().split(',', Qt::SkipEmptyParts)) {
                bool okNum = false;
                v << s.trimmed().toDouble(&okNum);
                if (!okNum) v.back() = NAN;
            }
        if (v.size() != 2 || !std::isfinite(v[0]) || !std::isfinite(v[1]) || v[0] == v[1] || v[0] < 0 || v[1] < 0)
            return bad(error, "region: two different wavenumbers in cm-1, e.g. 1800,1500");
        p.regionLo = std::min(v[0], v[1]);
        p.regionHi = std::max(v[0], v[1]);
    }
    if (o.contains("derivative")) {
        int n = 0;
        if (!wholeNumber(o["derivative"], &n) || n < 0 || n > 2) return bad(error, "derivative: 0, 1 or 2");
        p.derivative = n;
    }
    if (o.contains("peaks") && !boolean(o["peaks"], &p.peaks)) return bad(error, "peaks: true or false");
    if (o.contains("snr")) {
        const QJsonValue v = o["snr"];
        bool okNum = v.isDouble();
        const double s = v.isDouble() ? v.toDouble() : v.toString().trimmed().toDouble(&okNum);
        if (!okNum || !(s >= 1 && s <= 1000)) return bad(error, "snr: from 1 to 1000");
        p.snr = s;
    }
    if (p.needsRegion() && p.regionHi <= p.regionLo) return bad(error, "normalise " + p.normalise + " needs region=lo,hi (cm-1)");
    *out = p;
    return true;
}

static QString num(double x) { return QString::number(x, 'f', x == std::round(x) ? 0 : 1); }

QString Processing::chip() const {
    QStringList s;
    if (smooth > 0) s << QStringLiteral("smooth");
    if (normalise == "area") s << "area";
    else if (normalise == "max") s << "max";
    else if (normalise == "minmax") s << "min-max";
    else if (normalise == "region") s << "region";
    else if (normalise == "offset") s << "offset";
    if (derivative == 1) s << "1st deriv";
    if (derivative == 2) s << "2nd deriv";
    if (peaks) s << "peaks";
    return s.isEmpty() ? QStringLiteral("none") : s.join(" · ");
}

// ------------------------------------------------------------------------------------------- signal

namespace sig {

namespace {

// Least-squares polynomial fit operator on the points t (scaled to about ±1): the (order+1) x n matrix P with
// coefficients c = P y of the polynomial sum c_m t^m. Normal equations, Gauss-Jordan with pivoting (order <= 4).
QVector<QVector<double>> fitOperator(const QVector<double>& t, int order) {
    const int m = order + 1, n = int(t.size());
    QVector<QVector<double>> a(m, QVector<double>(m + n, 0.0));   // [VᵀV | Vᵀ]
    for (int i = 0; i < n; ++i) {
        QVector<double> pw(2 * m, 1.0);
        for (int k = 1; k < 2 * m; ++k) pw[k] = pw[k - 1] * t[i];
        for (int r = 0; r < m; ++r) {
            for (int c = 0; c < m; ++c) a[r][c] += pw[r + c];
            a[r][m + i] = pw[r];
        }
    }
    for (int c = 0; c < m; ++c) {
        int piv = c;
        for (int r = c + 1; r < m; ++r)
            if (std::abs(a[r][c]) > std::abs(a[piv][c])) piv = r;
        std::swap(a[c], a[piv]);
        const double d = a[c][c];
        for (double& v : a[c]) v /= d;
        for (int r = 0; r < m; ++r)
            if (r != c && a[r][c] != 0) {
                const double f = a[r][c];
                for (int k = 0; k < m + n; ++k) a[r][k] -= f * a[c][k];
            }
    }
    QVector<QVector<double>> p(m, QVector<double>(n));
    for (int r = 0; r < m; ++r)
        for (int i = 0; i < n; ++i) p[r][i] = a[r][m + i];
    return p;
}

// d^deriv/dt^deriv of t^m at t
double basis(double t, int m, int deriv) {
    if (deriv > m) return 0;
    double c = 1;
    for (int k = 0; k < deriv; ++k) c *= m - k;
    return c * std::pow(t, m - deriv);
}

double median(QVector<double> v) {
    if (v.isEmpty()) return NAN;
    const int m = int(v.size()) / 2;
    std::nth_element(v.begin(), v.begin() + m, v.end());
    const double hi = v[m];
    if (v.size() % 2) return hi;
    return (*std::max_element(v.begin(), v.begin() + m) + hi) / 2.0;
}

}  // namespace

QVector<double> savgolCoefficients(int window, int order, int deriv) {
    if (window % 2 == 0 || order >= window || deriv > order) return {};
    const int h = window / 2;
    const double scale = std::max(1, h);   // t in [-1, 1]
    QVector<double> tc(window);
    for (int j = 0; j < window; ++j) tc[j] = (j - h) / scale;
    const auto pc = fitOperator(tc, order);
    QVector<double> coeff(window);   // the derivative at the centre: deriv! c_deriv, per point
    double fact = 1;
    for (int k = 2; k <= deriv; ++k) fact *= k;
    for (int j = 0; j < window; ++j) coeff[j] = fact * pc[deriv][j] / std::pow(scale, deriv);
    return coeff;
}

QVector<double> savgol(const QVector<double>& y, int window, int order, int deriv) {
    const int n = int(y.size());
    QVector<double> out(n, 0.0);
    if (window % 2 == 0) ++window;
    if (window > n) window = n % 2 ? n : n - 1;
    if (order >= window || deriv > order || n < 3) return deriv ? out : y;
    const int h = window / 2;
    const double scale = std::max(1, h);
    const QVector<double> coeff = savgolCoefficients(window, order, deriv);
    for (int i = h; i < n - h; ++i) {
        double s = 0;
        for (int j = 0; j < window; ++j) s += coeff[j] * y[i + j - h];
        out[i] = s;
    }
    // edges: the polynomial fitted to the first / last window points, evaluated there (scipy mode "interp")
    QVector<double> te(window);
    for (int j = 0; j < window; ++j) te[j] = j / scale;
    const auto pe = fitOperator(te, order);
    QVector<double> cl(order + 1, 0.0), cr(order + 1, 0.0);
    for (int m = 0; m <= order; ++m)
        for (int j = 0; j < window; ++j) {
            cl[m] += pe[m][j] * y[j];
            cr[m] += pe[m][j] * y[n - window + j];
        }
    for (int i = 0; i < h; ++i) {
        double l = 0, r = 0;
        for (int m = 0; m <= order; ++m) {
            l += cl[m] * basis(i / scale, m, deriv);
            r += cr[m] * basis((window - h + i) / scale, m, deriv);
        }
        out[i] = l / std::pow(scale, deriv);
        out[n - h + i] = r / std::pow(scale, deriv);
    }
    return out;
}

double noiseLevel(const QVector<double>& y) {
    QVector<double> d;
    for (int i = 0; i + 1 < y.size(); ++i)
        if (std::isfinite(y[i]) && std::isfinite(y[i + 1])) d << y[i + 1] - y[i];
    const double md = median(d);
    for (double& v : d) v = std::abs(v - md);
    const double s = 1.4826 * median(d) / std::sqrt(2.0);
    return s > 0 && std::isfinite(s) ? s : 1e-12;
}

QVector<Peak> pickPeaks(const QVector<double>& x, const QVector<double>& y0, double snr, bool minima, double sigma,
                        bool presmooth) {
    const int n = int(y0.size());
    if (n < 7 || x.size() != n) return {};
    QVector<double> y = y0;
    if (minima)
        for (double& v : y) v = -v;
    if (!(sigma > 0)) sigma = noiseLevel(y);
    const QVector<double> ys = presmooth ? savgol(y, 7, 3) : y;
    // local maxima (the middle of flat tops), as scipy.signal.find_peaks
    QVector<int> mids;
    for (int i = 1; i < n - 1;) {
        if (ys[i - 1] < ys[i]) {
            int ahead = i + 1;
            while (ahead < n - 1 && ys[ahead] == ys[i]) ++ahead;
            if (ys[ahead] < ys[i]) {
                mids << (i + ahead - 1) / 2;
                i = ahead;
            }
        }
        ++i;
    }
    // prominence: the height above the higher of the lowest points on each side before higher ground. The nearest
    // strictly higher point on each side (monotonic stacks) and range minima (a sparse table): O(n log n).
    QVector<int> prevHigher(n, -1), nextHigher(n, n);
    {
        QVector<int> st;
        for (int i = 0; i < n; ++i) {
            while (!st.isEmpty() && ys[st.last()] <= ys[i]) st.removeLast();
            prevHigher[i] = st.isEmpty() ? -1 : st.last();
            st << i;
        }
        st.clear();
        for (int i = n - 1; i >= 0; --i) {
            while (!st.isEmpty() && ys[st.last()] <= ys[i]) st.removeLast();
            nextHigher[i] = st.isEmpty() ? n : st.last();
            st << i;
        }
    }
    QVector<QVector<double>> table{ys};
    for (int k = 1; (1 << k) <= n; ++k) {
        const QVector<double>& prev = table.last();
        QVector<double> cur(n - (1 << k) + 1);
        for (int i = 0; i < cur.size(); ++i) cur[i] = std::min(prev[i], prev[i + (1 << (k - 1))]);
        table << cur;
    }
    auto rangeMin = [&](int a, int b) {   // inclusive
        int k = 0;
        while ((2 << k) <= b - a + 1) ++k;
        return std::min(table[k][a], table[k][b - (1 << k) + 1]);
    };
    QVector<Peak> out;
    for (int pk : mids) {
        const double left = rangeMin(prevHigher[pk] + 1, pk), right = rangeMin(pk, nextHigher[pk] - 1);
        const double prom = ys[pk] - std::max(left, right);
        if (!(prom >= snr * sigma)) continue;
        Peak p;
        double off = 0;   // sub-point position from a parabola through the three points
        const double den = ys[pk - 1] - 2 * ys[pk] + ys[pk + 1];
        if (den != 0) off = std::clamp(0.5 * (ys[pk - 1] - ys[pk + 1]) / den, -0.5, 0.5);
        p.x = x[pk] + off * (x[pk + 1] - x[pk - 1]) / 2;
        p.y = y0[pk];   // the curve's own value (not the detection copy's)
        p.snr = prom / sigma;
        out << p;
    }
    std::sort(out.begin(), out.end(), [](const Peak& a, const Peak& b) { return a.x > b.x; });
    return out;
}

}  // namespace sig

// ------------------------------------------------------------------------------------------- the chain

static QString baselineText(const QJsonObject& b) {
    const QString m = b["method"].toString();
    if (m != "points") return "baseline " + m;
    QStringList p;
    for (const QJsonValue& v : b["points"].toArray()) p << num(v.toDouble());
    return "baseline through " + p.join(", ") + " cm-1";
}

QByteArray peaksCsv(const QVector<Peak>& peaks, const QString& yLabel, const QString& title) {
    QByteArray b = (title.isEmpty() ? QByteArray() : QByteArray("spectrum,")) + "wavenumber_cm-1," + yLabel.toUtf8() + ",snr\n";
    QString t = title;
    t.replace(',', ' ');
    for (const Peak& p : peaks)
        b += (title.isEmpty() ? QByteArray() : t.toUtf8() + ",") + QByteArray::number(p.x, 'f', 1) + "," +
             QByteArray::number(p.y, 'g', 6) + "," + QByteArray::number(p.snr, 'f', 1) + "\n";
    return b;
}

namespace {

struct Segment {
    int from, to;   // [from, to)
    int size() const { return to - from; }
};

// runs of measured points (finite x and y)
QVector<Segment> segments(const QVector<bool>& missing) {
    QVector<Segment> out;
    const int n = int(missing.size());
    for (int i = 0; i < n;) {
        if (missing[i]) { ++i; continue; }
        int j = i;
        while (j < n && !missing[j]) ++j;
        out << Segment{i, j};
        i = j;
    }
    return out;
}

// ∫ y dν̃ over [lo, hi] by trapezoids between neighbouring measured points; *covered: the measured width inside
double area(const QVector<double>& x, const QVector<double>& y, const QVector<bool>& missing, double lo, double hi,
            double* covered = nullptr) {
    double s = 0, w = 0;
    for (int i = 0; i + 1 < x.size(); ++i) {
        if (missing[i] || missing[i + 1]) continue;
        const double a = std::min(x[i], x[i + 1]), b = std::max(x[i], x[i + 1]);
        const double ca = std::max(a, lo), cb = std::min(b, hi);
        if (cb <= ca) continue;
        auto at = [&](double xv) { return y[i] + (y[i + 1] - y[i]) * (xv - x[i]) / (x[i + 1] - x[i]); };
        s += (at(ca) + at(cb)) / 2 * (cb - ca);
        w += cb - ca;
    }
    if (covered) *covered = w;
    return s;
}

}  // namespace

Spectrum process(const Spectrum& s, const Processing& p, QVector<Peak>* peaksOut, bool* picked) {
    if (peaksOut) peaksOut->clear();
    if (picked) *picked = false;
    if (s.ordinate != kAbs && s.ordinate != kPercentT) return s;
    Spectrum o = s;
    QStringList steps;
    if (s.meta["baseline"].isObject()) steps << baselineText(s.meta["baseline"].toObject());
    const int n = s.size();
    if (!p.isActive() || n < 2) {
        if (!steps.isEmpty()) o.meta["processing"] = steps.join("; ");
        return o;
    }
    const bool absorb = s.ordinate == kAbs;
    QVector<bool> missing(n);
    for (int i = 0; i < n; ++i) missing[i] = !std::isfinite(s.y[i]) || !std::isfinite(s.x[i]);
    const QVector<Segment> segs = segments(missing);
    int longest = 0;
    for (const Segment& g : segs) longest = std::max(longest, g.size());
    // evenly spaced, strictly monotonic wavenumbers (a derivative needs them)
    double dx = NAN;
    bool even = n > 1;
    {
        const double d0 = (s.x.last() - s.x.first()) / (n - 1);
        for (int i = 0; i + 1 < n && even; ++i) {
            const double d = s.x[i + 1] - s.x[i];
            even = std::isfinite(d) && d != 0 && std::abs(d - d0) <= 1e-3 * std::abs(d0);
        }
        if (even && std::isfinite(d0) && d0 != 0) dx = d0;
        else even = false;
    }
    auto bySegment = [&](const QVector<double>& in, int w, int ord, int deriv, bool* shortParts) {
        QVector<double> out = in;
        for (const Segment& g : segs) {
            if (g.size() < w) {   // too short for the window: as measured (smoothing), or no value (derivative)
                if (shortParts) *shortParts = true;
                if (deriv)
                    for (int i = g.from; i < g.to; ++i) out[i] = NAN;
                continue;
            }
            const QVector<double> part = sig::savgol(in.mid(g.from, g.size()), w, ord, deriv);
            for (int i = 0; i < g.size(); ++i) out[g.from + i] = part[i];
        }
        return out;
    };
    auto norm2 = [](const QVector<double>& c) {
        double q = 0;
        for (double v : c) q += v * v;
        return std::sqrt(q);
    };
    const double sigma0 = sig::noiseLevel(s.y);   // the noise of the data as measured (finite neighbours only)
    double gain = 1;                              // how the steps below scale that noise
    // 1. smoothing
    QVector<double> v = s.y;
    const bool deriv = absorb && p.derivative > 0;
    bool smoothed = false;
    QString smoothStep;
    if (p.smooth > 0) {
        if (!even) smoothStep = "smoothing skipped: wavenumbers not evenly spaced";   // the filter fits point numbers
        else if (longest < p.smooth) smoothStep = QStringLiteral("smoothing skipped (fewer than %1 points)").arg(p.smooth);
        else {
            bool shortParts = false;
            v = bySegment(s.y, p.smooth, p.order, 0, &shortParts);
            smoothed = true;
            gain = norm2(sig::savgolCoefficients(p.smooth, p.order, 0));
            smoothStep = QStringLiteral("smoothing Savitzky-Golay %1 points, order %2").arg(p.smooth).arg(p.order) +
                         (shortParts ? " (parts between missing values shorter than that as measured)" : "");
        }
        if (!deriv) steps << smoothStep;   // with a derivative, the smoothing is its own window (below)
    }
    const int derivW = p.smooth > 0 ? p.smooth : 9;
    const bool willDerive = deriv && even && longest >= derivW;   // (the derivative below is taken)
    // 2. normalisation y' = a y + b (absorbance only), from measured points only
    double a = 1, b = 0;
    QString normLabel, normColumn;
    bool arbitrary = false;
    if (absorb && p.normalise != "none") {
        double lo = INFINITY, hi = -INFINITY;
        for (int i = 0; i < n; ++i)
            if (!missing[i] && std::isfinite(v[i])) { lo = std::min(lo, v[i]); hi = std::max(hi, v[i]); }
        QString why;
        auto regionPoints = [&](int* measured, int* all) {
            *measured = *all = 0;
            for (int i = 0; i < n; ++i)
                if (std::isfinite(s.x[i]) && s.x[i] >= p.regionLo && s.x[i] <= p.regionHi) {
                    ++*all;
                    if (!missing[i]) ++*measured;
                }
        };
        const QString region = QStringLiteral("%1 to %2 cm-1").arg(num(p.regionLo), num(p.regionHi));
        if (p.normalise == "area") {
            const double ar = area(s.x, v, missing, -INFINITY, INFINITY);
            if (ar > 0) a = 1 / ar; else why = "no positive area";
            normLabel = "area-normalised";
        } else if (p.normalise == "max") {
            if (hi > 0) a = 1 / hi; else why = "no positive maximum";
            normLabel = "max-normalised";
        } else if (p.normalise == "minmax") {
            const double range = hi - lo;
            if (range > 1e-9 * std::max({std::abs(hi), std::abs(lo), 1e-300}) && std::isfinite(range)) {
                a = 1 / range;
                b = -lo / range;
            } else why = "no range (flat)";
            normLabel = "min-max normalised";
        } else if (p.normalise == "region" || p.normalise == "offset") {
            int measured = 0, all = 0;
            regionPoints(&measured, &all);
            double covered = 0;   // the measured width inside the region: at least 80 % of it
            area(s.x, v, missing, p.regionLo, p.regionHi, &covered);
            if (measured < 3 || measured < 0.8 * all || covered < 0.8 * (p.regionHi - p.regionLo))
                why = "too few measured points from " + region;
            else if (p.normalise == "region") {
                const double ar = area(s.x, v, missing, p.regionLo, p.regionHi);
                if (ar > 0) a = 1 / ar; else why = "no positive area from " + region;
            } else if (willDerive) {
                why = "no effect on a derivative";
            } else {
                double sum = 0;
                int cnt = 0;
                for (int i = 0; i < n; ++i)
                    if (!missing[i] && s.x[i] >= p.regionLo && s.x[i] <= p.regionHi) { sum += v[i]; ++cnt; }
                b = -sum / cnt;
            }
            normLabel = p.normalise == "region" ? "region-normalised" : "offset";
        }
        if (why.isEmpty() && (!std::isfinite(a) || !std::isfinite(b))) why = "out of range";
        if (why.isEmpty()) {
            for (int i = 0; i < n; ++i) v[i] = a * v[i] + b;
            if (p.normalise == "area") steps << "normalised to total area 1";
            else if (p.normalise == "max") steps << "normalised to maximum 1";
            else if (p.normalise == "minmax") steps << "normalised from 0 to 1 (min-max)";
            else if (p.normalise == "region") steps << "normalised to area 1 from " + region;
            else steps << "offset: mean from " + region + " set to 0";
            arbitrary = p.normalise != "offset";
            normColumn = p.normalise == "offset" ? "_offset" : "_" + p.normalise + "_normalised";
        } else {
            steps << "normalisation " + p.normalise + " not applied: " + why;
            a = 1;
            b = 0;
            normLabel.clear();
        }
    }
    QString label = s.ordinate;
    QString column = absorb ? "absorbance" : "transmittance_percent";
    bool derived = false;
    // 3. derivative: one Savitzky-Golay step from the data (smoothing included), scaled as normalised
    if (deriv) {
        const int w = derivW, ord = std::max(p.order, p.derivative);
        if (!even) steps << QStringLiteral("%1 derivative not applied: wavenumbers not evenly spaced").arg(p.derivative == 1 ? "1st" : "2nd");
        else if (longest < w) steps << QStringLiteral("%1 derivative not applied: fewer than %2 points").arg(p.derivative == 1 ? "1st" : "2nd").arg(w);
        else {
            bool shortParts = false;
            v = bySegment(s.y, w, ord, p.derivative, &shortParts);
            const double scale = a / std::pow(dx, p.derivative);
            for (double& t : v) t *= scale;
            gain = norm2(sig::savgolCoefficients(w, ord, p.derivative)) / std::pow(std::abs(dx), p.derivative);
            steps << QStringLiteral("%1 derivative, Savitzky-Golay %2 points, order %3%4")
                         .arg(p.derivative == 1 ? "1st" : "2nd").arg(w).arg(ord)
                         .arg((p.smooth > 0 ? QStringLiteral(" (the smoothing, in one step)") : QString()) +
                              (shortParts ? QStringLiteral("; none in parts shorter than that") : QString()));
            label = p.derivative == 1 ? QStringLiteral("dA/d(cm⁻¹)") : QStringLiteral("d²A/d(cm⁻¹)²");
            column = p.derivative == 1 ? "d_absorbance_per_cm-1" : "d2_absorbance_per_cm-2";
            arbitrary = true;
            derived = true;
        }
        if (!derived && p.smooth > 0) steps << smoothStep;   // the derivative was not taken: the smoothing stands alone
    }
    if (!derived && smoothed && normLabel.isEmpty()) label += " · smoothed";
    if (!normLabel.isEmpty()) {
        label += " · " + normLabel;
        column += normColumn;
    }
    if (!absorb && (p.normalise != "none" || p.derivative > 0)) steps << "normalisation and derivatives: absorbance only";
    for (int i = 0; i < n; ++i)
        if (missing[i]) v[i] = NAN;
    o.y = v;
    // 4. peaks, part by part, with the noise carried through the steps above
    if (p.peaks) {
        if (derived && p.derivative == 1) {
            o.meta["peaks"] = "not picked on a 1st derivative";
            steps << "peaks: not picked on a 1st derivative";
        } else {
            const double sigma = std::abs(a) * sigma0 * gain;
            const bool minima = !absorb || (derived && p.derivative == 2);
            QVector<Peak> pk;
            for (const Segment& g : segs) {
                if (g.size() < 7) continue;
                if (derived && g.size() < derivW) continue;   // no derivative there (no values)
                // a part too short for the smoothing stayed as measured: its own noise, and the picker's smoothing
                const bool raw = !derived && (!smoothed || g.size() < p.smooth);
                pk += sig::pickPeaks(s.x.mid(g.from, g.size()), v.mid(g.from, g.size()), p.snr, minima,
                                     raw ? std::abs(a) * sigma0 : sigma, raw && even);
            }
            std::sort(pk.begin(), pk.end(), [](const Peak& l, const Peak& r) { return l.x > r.x; });
            QStringList xs;
            for (const Peak& k : pk) xs << QString::number(k.x, 'f', 1);
            o.meta["peaks"] = xs.isEmpty() ? QStringLiteral("none") : xs.join(", ") + " cm-1";
            steps << QStringLiteral("peaks at S/N %1").arg(num(p.snr));
            if (peaksOut) *peaksOut = pk;
            if (picked) *picked = true;
        }
    }
    o.meta["processing"] = steps.join("; ");
    if (label != s.ordinate) {
        o.meta["y_label"] = label;
        o.meta["y_column"] = column;
    }
    if (arbitrary) o.meta["y_units"] = "ARBITRARY UNITS";
    return o;
}

}  // namespace ir
