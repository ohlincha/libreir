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

bool Processing::fromJson(const QJsonObject& o, Processing* out, QString* error) {
    Processing p = *out;
    if (o.contains("smooth")) {
        const QJsonValue v = o["smooth"];
        if (v.isBool()) p.smooth = v.toBool() ? std::max(p.smooth, 9) : 0;
        else if (v.isString() && (v.toString() == "off" || v.toString() == "none")) p.smooth = 0;
        else {
            bool okNum = true;
            const int n = v.isDouble() ? v.toInt() : v.toString().toInt(&okNum);
            if (!okNum || (n != 0 && (n < 5 || n > 51 || n % 2 == 0)))
                return bad(error, "smooth: an odd number of points from 5 to 51, or 0 (off)");
            p.smooth = n;
        }
    }
    if (o.contains("order")) {
        const int n = o["order"].isDouble() ? o["order"].toInt() : o["order"].toString().toInt();
        if (n != 2 && n != 3) return bad(error, "order: 2 or 3");
        p.order = n;
    }
    if (o.contains("normalise") || o.contains("normalize")) {
        QString n = (o.contains("normalise") ? o["normalise"] : o["normalize"]).toString();
        if (n == "min-max" || n == "min_max") n = "minmax";
        static const QStringList modes{"none", "area", "max", "minmax", "region", "offset"};
        if (!modes.contains(n)) return bad(error, "normalise: none, area, max, minmax, region or offset");
        p.normalise = n;
    }
    if (o.contains("region")) {
        QVector<double> v;
        const QJsonValue r = o["region"];
        if (r.isArray())
            for (const QJsonValue& x : r.toArray()) v << x.toDouble(NAN);
        else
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
        const int n = o["derivative"].isDouble() ? o["derivative"].toInt() : o["derivative"].toString().toInt();
        if (n < 0 || n > 2) return bad(error, "derivative: 0, 1 or 2");
        p.derivative = n;
    }
    if (o.contains("peaks")) p.peaks = o["peaks"].isBool() ? o["peaks"].toBool() : o["peaks"].toString() == "true";
    if (o.contains("snr")) {
        const double s = o["snr"].isDouble() ? o["snr"].toDouble() : o["snr"].toString().toDouble();
        if (!(s >= 1 && s <= 1000)) return bad(error, "snr: from 1 to 1000");
        p.snr = s;
    }
    if (p.needsRegion() && p.regionHi <= p.regionLo) return bad(error, "normalise " + p.normalise + " needs region=lo,hi (cm-1)");
    *out = p;
    return true;
}

static QString num(double x) { return QString::number(x, 'f', x == std::round(x) ? 0 : 1); }

QString Processing::describe() const {
    QStringList s;
    if (smooth > 0) s << QStringLiteral("smoothing Savitzky-Golay %1 points, order %2").arg(smooth).arg(order);
    if (normalise == "area") s << "normalised to total area 1";
    else if (normalise == "max") s << "normalised to maximum 1";
    else if (normalise == "minmax") s << "normalised from 0 to 1 (min-max)";
    else if (normalise == "region") s << QStringLiteral("normalised to area 1 from %1 to %2 cm-1").arg(num(regionLo), num(regionHi));
    else if (normalise == "offset") s << QStringLiteral("offset: mean from %1 to %2 cm-1 set to 0").arg(num(regionLo), num(regionHi));
    if (derivative > 0)
        s << QStringLiteral("%1 derivative (Savitzky-Golay %2 points, order %3)")
                 .arg(derivative == 1 ? "1st" : "2nd").arg(smooth > 0 ? smooth : 9).arg(std::max(order, 2));
    if (peaks) s << QStringLiteral("peaks at S/N %1").arg(num(snr));
    return s.join("; ");
}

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
// coefficients c = P y of the polynomial sum c_m t^m. Normal equations, Gauss-Jordan with pivoting (order <= 3).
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

QVector<double> savgol(const QVector<double>& y, int window, int order, int deriv) {
    const int n = int(y.size());
    QVector<double> out(n, 0.0);
    if (window % 2 == 0) ++window;
    if (window > n) window = n % 2 ? n : n - 1;
    if (order >= window || deriv > order || n < 3) return deriv ? out : y;
    const int h = window / 2;
    const double scale = std::max(1, h);   // t in [-1, 1]
    QVector<double> tc(window);
    for (int j = 0; j < window; ++j) tc[j] = (j - h) / scale;
    const auto pc = fitOperator(tc, order);
    QVector<double> coeff(window);   // the derivative at the centre: deriv! c_deriv, per point
    double fact = 1;
    for (int k = 2; k <= deriv; ++k) fact *= k;
    for (int j = 0; j < window; ++j) coeff[j] = fact * pc[deriv][j] / std::pow(scale, deriv);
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
    for (int i = 0; i + 1 < y.size(); ++i) d << y[i + 1] - y[i];
    const double md = median(d);
    for (double& v : d) v = std::abs(v - md);
    const double s = 1.4826 * median(d) / std::sqrt(2.0);
    return s > 0 && std::isfinite(s) ? s : 1e-12;
}

QVector<Peak> pickPeaks(const QVector<double>& x, const QVector<double>& y0, double snr, bool minima) {
    const int n = int(y0.size());
    if (n < 7 || x.size() != n) return {};
    QVector<double> y = y0;
    if (minima)
        for (double& v : y) v = -v;
    const double sigma = noiseLevel(y);
    const QVector<double> ys = savgol(y, 7, 3);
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
    QVector<Peak> out;
    for (int pk : mids) {   // prominence: the height above the higher of the two lowest points before higher ground
        const double yp = ys[pk];
        double left = yp, right = yp;
        for (int i = pk; i >= 0 && ys[i] <= yp; --i) left = std::min(left, ys[i]);
        for (int i = pk; i < n && ys[i] <= yp; ++i) right = std::min(right, ys[i]);
        const double prom = yp - std::max(left, right);
        if (!(prom >= snr * sigma)) continue;
        Peak p;
        double off = 0;   // sub-point position from a parabola through the three points
        const double den = ys[pk - 1] - 2 * ys[pk] + ys[pk + 1];
        if (den != 0) off = std::clamp(0.5 * (ys[pk - 1] - ys[pk + 1]) / den, -0.5, 0.5);
        p.x = x[pk] + off * (x[pk + 1] - x[pk - 1]) / 2;
        p.y = minima ? -ys[pk] : ys[pk];
        p.snr = prom / sigma;
        out << p;
    }
    std::sort(out.begin(), out.end(), [](const Peak& a, const Peak& b) { return a.x > b.x; });
    return out;
}

}  // namespace sig

// ------------------------------------------------------------------------------------------- the chain

static double area(const QVector<double>& x, const QVector<double>& y, double lo, double hi) {
    double s = 0;
    for (int i = 0; i + 1 < x.size(); ++i) {
        const double a = std::min(x[i], x[i + 1]), b = std::max(x[i], x[i + 1]);
        const double ca = std::max(a, lo), cb = std::min(b, hi);
        if (cb <= ca) continue;
        // the part of the trapezoid within [lo, hi] (linear interpolation)
        auto at = [&](double xv) { return y[i] + (y[i + 1] - y[i]) * (xv - x[i]) / (x[i + 1] - x[i]); };
        s += (at(ca) + at(cb)) / 2 * (cb - ca);
    }
    return s;
}

static QString baselineText(const QJsonObject& b) {
    const QString m = b["method"].toString();
    if (m != "points") return "baseline " + m;
    QStringList p;
    for (const QJsonValue& v : b["points"].toArray()) p << num(v.toDouble());
    return "baseline through " + p.join(", ") + " cm-1";
}

QByteArray peaksCsv(const QVector<Peak>& peaks, const QString& yLabel) {
    QByteArray b = "wavenumber_cm-1," + yLabel.toUtf8() + ",snr\n";
    for (const Peak& p : peaks)
        b += QByteArray::number(p.x, 'f', 1) + "," + QByteArray::number(p.y, 'g', 6) + "," + QByteArray::number(p.snr, 'f', 1) + "\n";
    return b;
}

Spectrum process(const Spectrum& s, const Processing& p, QVector<Peak>* peaksOut) {
    if (peaksOut) peaksOut->clear();
    if (s.ordinate != kAbs && s.ordinate != kPercentT) return s;
    Spectrum o = s;
    QStringList steps;
    if (s.meta["baseline"].isObject()) steps << baselineText(s.meta["baseline"].toObject());
    if (!p.isActive() || s.size() < 7) {
        if (!steps.isEmpty()) o.meta["processing"] = steps.join("; ");
        return o;
    }
    const bool absorb = s.ordinate == kAbs;
    const int n = s.size();
    // missing values (log of a non-positive ratio): bridged for the arithmetic, left out of the result
    QVector<double> y = s.y;
    QVector<bool> missing(n, false);
    {
        int last = -1;
        for (int i = 0; i < n; ++i) {
            if (std::isfinite(y[i])) {
                if (last >= 0 && last < i - 1)
                    for (int k = last + 1; k < i; ++k) y[k] = y[last] + (y[i] - y[last]) * (k - last) / double(i - last);
                else if (last < 0)
                    for (int k = 0; k < i; ++k) y[k] = y[i];
                last = i;
            } else missing[i] = true;
        }
        if (last < 0) return s;
        for (int k = last + 1; k < n; ++k) y[k] = y[last];
    }
    QVector<double> v = p.smooth > 0 ? sig::savgol(y, p.smooth, p.order) : y;
    if (p.smooth > 0) steps << QStringLiteral("smoothing Savitzky-Golay %1 points, order %2").arg(p.smooth).arg(p.order);
    // normalisation y' = a y + b (absorbance only)
    double a = 1, b = 0;
    QString normLabel;
    bool arbitrary = false;
    if (absorb && p.normalise != "none") {
        double lo = INFINITY, hi = -INFINITY;
        for (double t : v) { lo = std::min(lo, t); hi = std::max(hi, t); }
        bool done = true;
        if (p.normalise == "area") {
            const double ar = area(s.x, v, -INFINITY, INFINITY);
            done = ar > 0;
            if (done) a = 1 / ar;
            normLabel = "area-normalised";
        } else if (p.normalise == "max") {
            done = hi > 0;
            if (done) a = 1 / hi;
            normLabel = "max-normalised";
        } else if (p.normalise == "minmax") {
            done = hi > lo;
            if (done) { a = 1 / (hi - lo); b = -lo / (hi - lo); }
            normLabel = "min-max normalised";
        } else if (p.normalise == "region") {
            const double ar = area(s.x, v, p.regionLo, p.regionHi);
            done = ar > 0;
            if (done) a = 1 / ar;
            normLabel = "region-normalised";
        } else if (p.normalise == "offset") {
            double sum = 0;
            int cnt = 0;
            for (int i = 0; i < n; ++i)
                if (s.x[i] >= p.regionLo && s.x[i] <= p.regionHi) { sum += v[i]; ++cnt; }
            done = cnt > 0;
            if (done) b = -sum / cnt;
            normLabel = "offset";
        }
        if (done) {
            for (double& t : v) t = a * t + b;
            steps << Processing{0, 2, p.normalise, p.regionLo, p.regionHi, 0, false, 10}.describe();
            arbitrary = p.normalise != "offset";
        } else {
            a = 1;
            b = 0;
            steps << "normalisation " + p.normalise + " not possible (no positive area or range)";
            normLabel.clear();
        }
    }
    QString label = s.ordinate;
    QString column = s.ordinate == kAbs ? "absorbance" : "transmittance_percent";
    if (absorb && p.derivative > 0) {
        const int w = p.smooth > 0 ? p.smooth : 9, ord = std::max(p.order, 2);
        const double dx = (s.x.last() - s.x.first()) / (n - 1);   // per cm-1, increasing wavenumber
        // one Savitzky-Golay step from the unsmoothed data (smoothing included), scaled as normalised
        v = sig::savgol(y, w, ord, p.derivative);
        for (double& t : v) t = a * t / std::pow(dx, p.derivative);
        steps << QStringLiteral("%1 derivative (Savitzky-Golay %2 points, order %3)")
                     .arg(p.derivative == 1 ? "1st" : "2nd").arg(w).arg(ord);
        label = p.derivative == 1 ? QStringLiteral("dA/dν̃") : QStringLiteral("d²A/dν̃²");
        column = p.derivative == 1 ? "d_absorbance_per_cm-1" : "d2_absorbance_per_cm-2";
        arbitrary = true;
    } else if (p.smooth > 0 && normLabel.isEmpty()) {
        label += " · smoothed";
    }
    if (!normLabel.isEmpty()) {
        label += " · " + normLabel;
        column += "_" + p.normalise + "_normalised";
        if (p.normalise == "offset") column = column.replace("_offset_normalised", "_offset");
    }
    if (!absorb && (p.normalise != "none" || p.derivative > 0)) steps << "normalisation and derivatives: absorbance only";
    for (int i = 0; i < n; ++i)
        if (missing[i]) v[i] = NAN;
    o.y = v;
    if (p.peaks) {
        QVector<Peak> pk;
        if (!(absorb && p.derivative == 1)) {
            QVector<double> t = v;   // missing values bridged for the picking
            for (int i = 0; i < n; ++i)
                if (missing[i]) t[i] = i > 0 ? t[i - 1] : 0;
            pk = sig::pickPeaks(s.x, t, p.snr, !absorb || p.derivative == 2);
            QStringList xs;
            for (const Peak& k : pk) xs << QString::number(k.x, 'f', 1);
            o.meta["peaks"] = xs.isEmpty() ? QStringLiteral("none") : xs.join(", ") + " cm-1";
        } else {
            o.meta["peaks"] = "not picked on a 1st derivative";
        }
        steps << QStringLiteral("peaks at S/N %1").arg(num(p.snr));
        if (peaksOut) *peaksOut = pk;
    }
    o.meta["processing"] = steps.join("; ");
    if (label != s.ordinate) o.meta["y_label"] = label;
    if (label != s.ordinate) o.meta["y_column"] = column;
    if (arbitrary) o.meta["y_units"] = "ARBITRARY UNITS";
    return o;
}

}  // namespace ir
