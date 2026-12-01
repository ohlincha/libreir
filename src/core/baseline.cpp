#include "core/baseline.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace ir {

QJsonObject Baseline::toJson() const {
    QJsonArray p;
    for (double x : points) p.append(x);
    return {{"method", method}, {"points", p}};
}

bool Baseline::fromJson(const QJsonObject& o, Baseline* out, QString* error) {
    Baseline b = *out;
    if (o.contains("method")) b.method = o["method"].toString();
    if (b.method != "none" && b.method != "rubberband" && b.method != "points") {
        if (error) *error = "baseline method: none, rubberband or points";
        return false;
    }
    if (o.contains("points")) {
        b.points.clear();
        const QJsonValue pv = o["points"];   // a list, one number, or "3800,1800" (command line)
        if (pv.isArray())
            for (const QJsonValue& v : pv.toArray()) b.points << v.toDouble();
        else if (pv.isDouble()) b.points << pv.toDouble();
        else
            for (const QString& s : pv.toString().split(',', Qt::SkipEmptyParts)) {
                bool okNum = false;
                const double x = s.trimmed().toDouble(&okNum);
                if (!okNum) {
                    if (error) *error = "baseline points: numbers in cm-1";
                    return false;
                }
                b.points << x;
            }
    }
    std::sort(b.points.begin(), b.points.end());
    *out = b;
    return true;
}

static double toA(const Spectrum& s, int i) {
    if (s.ordinate == kPercentT) return s.y[i] > 0 ? -std::log10(s.y[i] / 100.0) : NAN;
    return s.y[i];
}

bool baselineAbsorbance(const Spectrum& s, const Baseline& b, QVector<double>* out) {
    if (s.size() < 3 || (s.ordinate != kAbs && s.ordinate != kPercentT) || !b.isActive()) return false;
    const int n = s.size();
    QVector<int> idx(n);   // by increasing wavenumber
    std::iota(idx.begin(), idx.end(), 0);
    std::sort(idx.begin(), idx.end(), [&](int a, int c) { return s.x[a] < s.x[c]; });
    QVector<double> x, a;
    for (int i : idx) {
        const double v = toA(s, i);
        if (std::isfinite(v)) { x << s.x[i]; a << v; }
    }
    if (x.size() < 3) return false;
    QVector<double> kx, ky;   // the knots of a piecewise-linear baseline
    if (b.method == "rubberband") {
        for (int i = 0; i < x.size(); ++i) {   // lower hull (monotone chain)
            while (kx.size() >= 2) {
                const int m = kx.size();
                const double cross = (kx[m - 1] - kx[m - 2]) * (a[i] - ky[m - 2]) - (ky[m - 1] - ky[m - 2]) * (x[i] - kx[m - 2]);
                if (cross <= 0) { kx.removeLast(); ky.removeLast(); }
                else break;
            }
            kx << x[i];
            ky << a[i];
        }
    } else {
        QVector<double> pts = b.points;
        std::sort(pts.begin(), pts.end());
        for (double p : pts) {
            const int j = int(std::lower_bound(x.begin(), x.end(), p) - x.begin());
            const int c = std::clamp(j, 0, int(x.size()) - 1);
            double sum = 0;
            int cnt = 0;
            for (int k = std::max(0, c - 2); k <= std::min(int(x.size()) - 1, c + 2); ++k) { sum += a[k]; ++cnt; }
            kx << p;
            ky << sum / cnt;
        }
    }
    out->resize(n);
    for (int i = 0; i < n; ++i) {
        const double xi = s.x[i];
        double v;
        if (kx.size() == 1 || xi <= kx.first()) v = ky.first();
        else if (xi >= kx.last()) v = ky.last();
        else {
            const int j = int(std::upper_bound(kx.begin(), kx.end(), xi) - kx.begin());
            const double t = (xi - kx[j - 1]) / (kx[j] - kx[j - 1]);
            v = ky[j - 1] + t * (ky[j] - ky[j - 1]);
        }
        (*out)[i] = v;
    }
    return true;
}

Spectrum correctBaseline(const Spectrum& s, const Baseline& b, Spectrum* curve) {
    QVector<double> base;
    if (!baselineAbsorbance(s, b, &base)) {
        if (curve) *curve = {};
        return s;
    }
    Spectrum c = s, bl = s;
    for (int i = 0; i < s.size(); ++i) {
        if (s.ordinate == kAbs) {
            c.y[i] = s.y[i] - base[i];
            bl.y[i] = base[i];
        } else {
            c.y[i] = s.y[i] * std::pow(10.0, base[i]);
            bl.y[i] = 100.0 * std::pow(10.0, -base[i]);
        }
    }
    c.meta["baseline"] = b.toJson();
    bl.title = s.title + " baseline";
    if (curve) *curve = bl;
    return c;
}

}  // namespace ir
