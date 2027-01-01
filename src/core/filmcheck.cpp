#include "core/filmcheck.h"

#include <QJsonArray>
#include <algorithm>
#include <cmath>

namespace ir::film {

const QVector<Reference>& references() {
    static const QVector<Reference> r{{3060.16, 0.25}, {2849.48, 0.49}, {1942.97, 0.66}, {1601.29, 0.10},
                                      {1582.98, 0.09}, {1154.50, 0.20}, {1028.27, 0.33}, {906.63, 0.36}};
    return r;
}

// y = c0 + c1 t + c2 t^2 by least squares; false when there are too few points
static bool parabola(const QVector<double>& t, const QVector<double>& y, double c[3]) {
    if (t.size() < 4) return false;
    double m[3][4] = {};
    for (int k = 0; k < t.size(); ++k) {
        const double p[3] = {1, t[k], t[k] * t[k]};
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) m[i][j] += p[i] * p[j];
            m[i][3] += p[i] * y[k];
        }
    }
    for (int i = 0; i < 3; ++i) {
        int piv = i;
        for (int r = i + 1; r < 3; ++r)
            if (std::abs(m[r][i]) > std::abs(m[piv][i])) piv = r;
        if (std::abs(m[piv][i]) < 1e-12) return false;
        std::swap(m[i], m[piv]);
        for (int r = 0; r < 3; ++r) {
            if (r == i) continue;
            const double f = m[r][i] / m[i][i];
            for (int j = i; j < 4; ++j) m[r][j] -= f * m[i][j];
        }
    }
    for (int i = 0; i < 3; ++i) c[i] = m[i][3] / m[i][i];
    return true;
}

// the band maximum nearest to w within 6 cm-1: the highest point, which must not be at the edge and must stand out of
// the noise on both sides, then the top of a parabola through the points within 1.5 cm-1 of it
static double bandPosition(const Spectrum& s, double w, double noiseA) {
    int top = -1;
    for (int i = 0; i < s.size(); ++i)
        if (std::abs(s.x[i] - w) <= 6 && std::isfinite(s.y[i]) && (top < 0 || s.y[i] > s.y[top])) top = i;
    if (top < 0) return NAN;
    double left = s.y[top], right = s.y[top];
    for (int i = 0; i < s.size(); ++i) {
        if (!std::isfinite(s.y[i]) || std::abs(s.x[i] - s.x[top]) > 10) continue;
        if (s.x[i] < s.x[top]) left = std::min(left, s.y[i]);
        else right = std::min(right, s.y[i]);
    }
    if (std::min(s.y[top] - left, s.y[top] - right) < std::max(0.005, 5 * noiseA)) return NAN;
    QVector<double> t, y;
    for (int i = 0; i < s.size(); ++i)
        if (std::abs(s.x[i] - s.x[top]) <= 1.5 && std::isfinite(s.y[i])) {
            t << s.x[i] - s.x[top];
            y << s.y[i];
        }
    double c[3];
    if (!parabola(t, y, c) || c[2] >= 0) return NAN;
    const double d = -c[1] / (2 * c[2]);
    // at the edge of the window the top is another band's flank
    if (std::abs(d) > 1.5 || std::abs(s.x[top] + d - w) > 5.8) return NAN;
    return s.x[top] + d;
}

static double extreme(const Spectrum& s, double lo, double hi, bool maximum) {
    double v = NAN;
    for (int i = 0; i < s.size(); ++i)
        if (s.x[i] >= lo && s.x[i] <= hi && std::isfinite(s.y[i]) && (std::isnan(v) || (maximum ? s.y[i] > v : s.y[i] < v))) v = s.y[i];
    return v;
}

static QString num(double v, int dec, bool sign = false) {
    if (!std::isfinite(v)) return QStringLiteral("—");
    const QString t = QString::number(std::abs(v), 'f', dec);
    const bool zero = t.toDouble() == 0;
    return (v < 0 && !zero ? QStringLiteral("−") : sign && !zero ? QStringLiteral("+") : QString()) + t;
}

Report check(const Spectrum& fine, const Spectrum& plain) {
    Report r;
    // noise, %T; as absorbance at the measured transmittance there (sigma_A = sigma_T / (T ln 10))
    double level = 100;
    {
        QVector<double> t, y;
        for (int i = 0; i < plain.size(); ++i)
            if (plain.x[i] >= 2050 && plain.x[i] <= 2200 && std::isfinite(plain.y[i])) {
                t << (plain.x[i] - 2125) / 75;
                y << 100 * std::pow(10.0, -plain.y[i]);
            }
        double c[3];
        if (t.size() >= 10 && parabola(t, y, c)) {
            double sum = 0;
            for (int i = 0; i < t.size(); ++i) sum += std::pow(y[i] - c[0] - c[1] * t[i] - c[2] * t[i] * t[i], 2);
            r.noise = std::sqrt(sum / (t.size() - 3));
            if (c[0] > 0.01) level = c[0];
        }
    }
    const double noiseA = std::isfinite(r.noise) ? r.noise / level / M_LN10 : 0;
    if (std::isfinite(r.noise)) r.noiseA = noiseA;
    // the film is there: its strongest bands in reach stand out
    const double strong = std::min(extreme(fine, 3020, 3032, true) - extreme(fine, 3180, 3300, false),
                                   extreme(fine, 1597, 1606, true) - extreme(fine, 1625, 1650, false));
    r.film = strong > 0.05;
    int found = 0;
    double svv = 0, svd = 0;
    for (const Reference& ref : references()) {
        Band b;
        b.reference = ref.position;
        b.uncertainty = ref.uncertainty;
        if (r.film) b.found = bandPosition(fine, ref.position, noiseA);
        if (std::isfinite(b.found)) {
            b.shift = b.found - b.reference;
            ++found;
            svv += b.reference * b.reference;
            svd += b.reference * b.shift;
            if (std::isnan(r.largest) || std::abs(b.shift) > std::abs(r.largest)) r.largest = b.shift;
        }
        r.bands << b;
    }
    if (!r.film) {
        r.level = QStringLiteral("red");
        r.verdict = QStringLiteral("No polystyrene bands: the built-in film was not in the beam.");
        r.advice << QStringLiteral("Take any sample out and run the check again. If the bands stay away, the filter wheel does not "
                                   "turn: tell the instrument responsible.");
        return r;
    }
    if (found >= 3) {
        r.scale = svd / svv;
        double sum = 0;
        for (const Band& b : r.bands)
            if (std::isfinite(b.shift)) sum += std::pow(b.shift - r.scale * b.reference, 2);
        r.scatter = std::sqrt(sum / found);
    }
    r.a2850 = extreme(fine, 2845, 2854, true) - extreme(fine, 2862, 2878, false);
    r.a1583 = extreme(fine, 1580, 1586, true) - extreme(fine, 1586, 1593, false);

    const int total = int(r.bands.size());
    const bool enough = found >= total - 2, inPlace = enough && std::abs(r.largest) <= kMaxShift;
    const bool resolved = r.a2850 > kMinA2850 && r.a1583 > kMinA1583, quiet = r.noise <= kMaxNoise;
    // in proportion: the shift at 3000 cm-1 is clearly more than what the straight line leaves
    // and the line through zero fits better than one shift for all bands
    double mean = 0, about = 0;
    for (const Band& b : r.bands)
        if (std::isfinite(b.shift)) mean += b.shift / std::max(1, found);
    for (const Band& b : r.bands)
        if (std::isfinite(b.shift)) about += std::pow(b.shift - mean, 2);
    about = std::sqrt(about / std::max(1, found));
    const double at3000 = r.scale * 3000;
    const bool proportional = std::isfinite(r.scale) && std::abs(at3000) >= 0.3 && std::abs(at3000) > 2 * r.scatter && r.scatter < about;
    if (!enough) {
        r.level = QStringLiteral("red");
        r.verdict = QStringLiteral("Only %1 of %2 bands found: the wavenumber scale cannot be judged.").arg(found).arg(total);
        r.advice << QStringLiteral("Take any sample out, close the sample compartment and run the check again. If bands stay away, the "
                                   "signal is too weak or the wavenumber scale is off by more than 5 cm⁻¹: tell the instrument responsible.");
    } else if (!inPlace) {
        r.level = QStringLiteral("red");
        r.verdict = QStringLiteral("The bands are shifted by up to %1 cm⁻¹ (limit %2).").arg(num(r.largest, 2, true)).arg(kMaxShift, 0, 'f', 1);
        r.advice << (proportional
                         ? QStringLiteral("The shift grows with the wavenumber (%1 cm⁻¹ at 3000 cm⁻¹): the laser's wavenumber needs calibrating. "
                                          "Until then, do not compare band positions with a library or another instrument; heights and "
                                          "comparisons between spectra from this bench stay valid.").arg(num(at3000, 2, true))
                         : QStringLiteral("The shift does not grow with the wavenumber, so it is not the laser alone. Run the check again; if it "
                                          "stays, tell the instrument responsible, and do not rely on band positions."));
    } else {
        r.level = resolved && quiet && found == total ? QStringLiteral("green") : QStringLiteral("yellow");
        r.verdict = QStringLiteral("Band positions are right within %1 cm⁻¹ (limit %2).").arg(num(std::abs(r.largest), 2)).arg(kMaxShift, 0, 'f', 1);
        r.advice << (proportional
                         ? QStringLiteral("Band positions can be used. There is a small shift that grows with the wavenumber (%1 cm⁻¹ at 3000 cm⁻¹): "
                                          "the laser's calibration is slightly off. Have it calibrated when the bench is next serviced.").arg(num(at3000, 2, true))
                         : QStringLiteral("Band positions can be used, also against a library."));
    }
    if (enough && found < total)
        r.advice << QStringLiteral("%1 of the %2 bands could not be placed (the noise is too high there, or the film too thin).").arg(total - found).arg(total);
    if (!resolved)
        r.advice << QStringLiteral("Close bands are not separated as expected at 4 cm⁻¹: either the film is thinner than 35 µm or the resolution is "
                                   "worse than it should be. Compare with an earlier check of this bench: if the values were higher then, "
                                   "tell the instrument responsible.");
    if (!quiet)
        r.advice << (std::isfinite(r.noise)
                         ? QStringLiteral("The noise is high (%1 %T; expected below %2): weak bands are less certain. Measure more scans; if it stays, the "
                                          "source or detector is giving less signal than it should.").arg(num(r.noise, 3)).arg(kMaxNoise)
                         : QStringLiteral("The noise could not be measured."));
    return r;
}

QJsonObject Report::toJson() const {
    auto j = [](double v) { return std::isfinite(v) ? QJsonValue(v) : QJsonValue(); };
    QJsonArray a;
    for (const Band& b : bands)
        a.append(QJsonObject{{"reference", b.reference}, {"uncertainty", b.uncertainty}, {"found", j(b.found)}, {"shift", j(b.shift)}});
    return {{"level", level}, {"verdict", verdict}, {"advice", QJsonArray::fromStringList(advice)}, {"bands", a}, {"film", film},
            {"largest_shift", j(largest)}, {"max_shift", kMaxShift}, {"scale_error", j(scale)}, {"shift_at_3000", j(scale * 3000)},
            {"scatter", j(scatter)}, {"a_2850_2870", j(a2850)}, {"min_a_2850_2870", kMinA2850}, {"a_1583_1589", j(a1583)},
            {"min_a_1583_1589", kMinA1583}, {"noise_percent_t", j(noise)}, {"max_noise_percent_t", kMaxNoise}};
}

QByteArray toCsv(const QJsonObject& r) {
    auto n = [](const QJsonValue& v, int dec) { return v.isDouble() ? QByteArray::number(v.toDouble(), 'f', dec) : QByteArray(); };
    QByteArray b = "# LibreIR " LIBREIR_VERSION " check with the built-in polystyrene\n";
    if (r.contains("time")) b += "# time: " + r["time"].toString().toUtf8() + "\n";
    b += "# result: " + r["verdict"].toString().toUtf8() + "\n";
    for (const QJsonValue& v : r["advice"].toArray()) b += "# advice: " + v.toString().toUtf8() + "\n";
    b += "# A(2849.5)-A(2870): " + n(r["a_2850_2870"], 3) + " (limit " + n(r["min_a_2850_2870"], 2) + ")\n";
    b += "# A(1583)-A(1589): " + n(r["a_1583_1589"], 3) + " (limit " + n(r["min_a_1583_1589"], 2) + ")\n";
    b += "# noise 2050-2200 cm-1, RMS, %T: " + n(r["noise_percent_t"], 4) + " (limit " + n(r["max_noise_percent_t"], 2) + ")\n";
    if (r.contains("laser_measured")) b += "# Laser wavenumber measured with the scans, cm-1: " + n(r["laser_measured"], 3) + "\n";
    if (r.contains("laser_wavenumber"))
        b += QByteArray(r.contains("laser_measured") ? "# nominal laser wavenumber, cm-1: " : "# laser wavenumber, cm-1: ") + n(r["laser_wavenumber"], 3) + "\n";
    b += "reference_cm-1,reference_uncertainty_cm-1,measured_cm-1,shift_cm-1\n";
    for (const QJsonValue& v : r["bands"].toArray()) {
        const QJsonObject o = v.toObject();
        b += n(o["reference"], 2) + "," + n(o["uncertainty"], 2) + "," + n(o["found"], 2) + "," + n(o["shift"], 2) + "\n";
    }
    return b;
}

}  // namespace ir::film
