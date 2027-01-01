#include "core/ft.h"

#include <algorithm>
#include <cmath>

namespace ir {

void fft(QVector<cplx>& a) {
    const int n = int(a.size());
    for (int i = 1, j = 0; i < n; ++i) {   // bit reversal
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (int len = 2; len <= n; len <<= 1) {
        const double ang = -2 * M_PI / len;
        const cplx wl(std::cos(ang), std::sin(ang));
        for (int i = 0; i < n; i += len) {
            cplx w(1);
            for (int k = 0; k < len / 2; ++k) {
                const cplx u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

QVector<double> blackmanHarris3(int n) {
    QVector<double> w(n);
    for (int i = 0; i < n; ++i) {
        const double x = n > 1 ? double(i) / (n - 1) : 0.5;
        w[i] = 0.42323 - 0.49755 * std::cos(2 * M_PI * x) + 0.07922 * std::cos(4 * M_PI * x);
    }
    return w;
}

const QStringList& FtOptions::apodizations() {
    static const QStringList a{"bh3", "bh4", "happ-genzel", "triangular", "nb-weak", "nb-medium", "nb-strong", "boxcar"};
    return a;
}

QString FtOptions::apodizationName(const QString& c) {
    if (c == "bh3") return "Blackman-Harris 3-term";
    if (c == "bh4") return "Blackman-Harris 4-term";
    if (c == "happ-genzel") return "Happ-Genzel";
    if (c == "triangular") return "triangular";
    if (c == "nb-weak") return "Norton-Beer weak";
    if (c == "nb-medium") return "Norton-Beer medium";
    if (c == "nb-strong") return "Norton-Beer strong";
    if (c == "boxcar") return "boxcar (none)";
    return c;
}

// the window at x in [0, 1] (0.5: the zero path difference)
static double windowAt(const QString& c, double x) {
    if (c == "bh3") return 0.42323 - 0.49755 * std::cos(2 * M_PI * x) + 0.07922 * std::cos(4 * M_PI * x);
    if (c == "bh4")
        return 0.35875 - 0.48829 * std::cos(2 * M_PI * x) + 0.14128 * std::cos(4 * M_PI * x) - 0.01168 * std::cos(6 * M_PI * x);
    if (c == "happ-genzel") return 0.54 - 0.46 * std::cos(2 * M_PI * x);
    if (c == "triangular") return 1 - std::abs(2 * x - 1);
    // Norton-Beer: sum of C_i (1 - (delta/L)^2)^i, the coefficients of Norton & Beer, J. Opt. Soc. Am. 66 (1976) 259 with the
    // errata, 67 (1977) 419, as tabulated by Naylor & Tahic, J. Opt. Soc. Am. A 24 (2007) 3644, Table 1 (each sums to 1)
    const double u = 1 - (2 * x - 1) * (2 * x - 1);
    if (c == "nb-weak") return 0.384093 - 0.087577 * u + 0.703484 * u * u;
    if (c == "nb-medium") return 0.152442 - 0.136176 * u + 0.983734 * u * u;
    if (c == "nb-strong") return 0.045335 + 0.554883 * u * u + 0.399782 * u * u * u * u;
    return 1;
}

QVector<double> apodization(int n, const QString& c) {
    if (c == "bh3") return blackmanHarris3(n);
    if (!FtOptions::apodizations().contains(c)) return {};
    QVector<double> w(n);
    for (int i = 0; i < n; ++i) w[i] = windowAt(c, n > 1 ? double(i) / (n - 1) : 0.5);
    return w;
}

// a single-sided sweep needs at least this many points before its zero path difference for Mertz's phase; fewer: the magnitude
static constexpr int kMertzMinShortSide = 16;

static int nextPow2(int n) {
    int p = 1;
    while (p < n) p <<= 1;
    return p;
}


bool singleChannel(const QVector<float>& ifg, const FtParams& p, Spectrum* out, QString* error) {
    const int sweeps = std::max(1, p.sweeps), len = int(ifg.size()) / sweeps;
    if (len < 256) {
        if (error) *error = QStringLiteral("interferogram too short (%1 points)").arg(ifg.size());
        return false;
    }
    // the next power of two above a sweep is the vendor software's ZFF=2 (14730 points -> 16384); ZFF=4 doubles it,
    // ZFF=1 halves it (the sweep then wraps around the transform)
    if (p.zeroFill != 1 && p.zeroFill != 2 && p.zeroFill != 4 && p.zeroFill != 8) {
        if (error) *error = QStringLiteral("zero filling: 1, 2, 4 or 8 (not %1)").arg(p.zeroFill);
        return false;
    }
    // where the zero path difference is (the largest point of the first sweep): near the middle, a double-sided sweep
    // (the window over the whole sweep, as before: the vendor software's results); near an end, a single-sided one
    // (the window centred on it, as wide as its longer side; the transform sized for that side mirrored)
    // the largest point of a sweep, near its nominal ZPD if one is given
    auto peakOf = [&](const float* h, int nominal) {
        int lo = 0, hi = len - 1;
        double dc = 0;   // with a nominal ZPD (raw values from a bench): its DC level left out of the search
        if (nominal >= 0) {
            lo = std::clamp(nominal - p.zpdSearch, 0, len - 1);
            hi = std::clamp(nominal + p.zpdSearch, 0, len - 1);
            for (int i = 0; i < len; ++i) dc += h[i];
            dc /= len;
        }
        int z = lo;
        for (int i = lo; i <= hi; ++i)
            if (std::abs(h[i] - dc) > std::abs(h[z] - dc)) z = i;
        return z;
    };
    auto nominalOf = [&](int sweep) { return p.zpd < 0 ? -1 : (sweep % 2 == 0 ? std::min(p.zpd, len - 1) : std::max(0, len - 1 - p.zpd)); };
    const int z0 = p.zpd >= 0 ? std::min(p.zpd, len - 1) : peakOf(ifg.constData(), -1);
    const bool oneSided = std::abs(z0 - (len - 1) / 2.0) > len / 4.0;
    const int half = std::max(z0, len - 1 - z0), span = oneSided ? 2 * half + 1 : len;
    const int N = p.zeroFill == 1 ? nextPow2(span) / 2 : nextPow2(span) * (p.zeroFill / 2);
    const double dnu = 2 * p.laserWavenumber / N;
    // The vendor software's range for LFQ 400 / HFQ 4000 at 4 cm-1: 399.24 to 3996.24 (the grid points floor(400/d) .. floor(4000/d)-1)
    const int kLow = std::max(1, int(std::floor(p.low / dnu))), kHigh = std::min(N / 2, int(std::floor(p.high / dnu)) - 1);
    if (kHigh <= kLow) {
        if (error) *error = "empty wavenumber range";
        return false;
    }
    QVector<double> sum(N / 2 + 1, 0.0);
    QVector<double> win = apodization(len, p.apodization);
    if (win.isEmpty()) {
        if (error) *error = "unknown apodization " + p.apodization;
        return false;
    }
    int mertzSweeps = 0;
    for (int s = 0; s < sweeps; ++s) {
        const float* h = ifg.constData() + s * len;
        const int z = peakOf(h, nominalOf(s));
        double mean = 0;
        for (int i = 0; i < len; ++i) mean += h[i];
        mean /= len;
        // a single-sided sweep: the points on both sides of the zero path difference (the short side) give the phase
        const int shortSide = std::min(z, len - 1 - z), dir = z <= len - 1 - z ? 1 : -1;   // dir: towards the long side
        const bool mertz = oneSided ? shortSide >= kMertzMinShortSide : p.mertzDoubleSided && shortSide >= kMertzMinShortSide;
        if (oneSided) {   // each sweep's own zero path difference (a backward sweep has it at the other end)
            const int hs = std::max(1, std::max(z, len - 1 - z));
            for (int i = 0; i < len; ++i) win[i] = windowAt(p.apodization, std::clamp(0.5 + (i - z) / (2.0 * hs), 0.0, 1.0));
        }
        // the whole sweep, apodized, zero-filled, ZPD rotated to 0
        QVector<cplx> a(N, cplx(0));
        // (+=: with fewer transform points than the sweep (ZFF=1) the sweep wraps around; otherwise each point once)
        for (int i = 0; i < len; ++i) {
            double w = win[i];
            if (mertz && oneSided) {   // Mertz's ramp over the short double-sided part: each path difference counted once in all
                const double u = dir * (i - z);
                w *= u >= shortSide ? 1.0 : std::max(0.0, (u + shortSide) / (2.0 * shortSide));
            }
            a[((i - z) % N + N) % N] += (h[i] - mean) * w;
        }
        fft(a);
        if (mertz) {
            // Mertz phase correction (L. Mertz, Infrared Phys. 7, 17 (1967)): the phase from the short double-sided part
            // around the zero path difference (at most the phase resolution's points, triangular window), interpolated onto
            // the fine grid by zero filling; the spectrum is the real part of the transform turned back by that phase
            const int phasePoints = p.phaseResolution > 0 ? int(std::floor(3.6 * p.laserWavenumber / p.phaseResolution)) : 0;
            const int m = std::min(shortSide, std::max(kMertzMinShortSide, (phasePoints - 1) / 2));   // 2m+1 points
            QVector<cplx> b(N, cplx(0));
            for (int r = -m; r <= m; ++r) b[(r % N + N) % N] += (h[z + r] - mean) * (1.0 - std::abs(r) / (m + 1.0));
            fft(b);
            QVector<double> ph(N / 2 + 1);
            for (int k = 0; k <= N / 2; ++k) ph[k] = std::arg(b[k]);
            if (!oneSided) {
                // double-sided (the user's choice): where the centre's signal is weak (below a tenth of its largest in the
                // range: an empty band, the ends) its phase is noise, and the noise would project onto itself, a positive
                // floor again; the phase there is interpolated from the strong regions beside it (unwrapped)
                double top = 0;
                for (int k = kLow; k <= kHigh; ++k) top = std::max(top, std::abs(b[k]));
                QVector<int> good;
                for (int k = kLow; k <= kHigh; ++k)
                    if (std::abs(b[k]) >= 0.1 * top) good << k;
                if (!good.isEmpty()) {
                    QVector<double> un(good.size());
                    un[0] = ph[good[0]];
                    for (int g = 1; g < good.size(); ++g)
                        un[g] = un[g - 1] + std::remainder(ph[good[g]] - ph[good[g - 1]], 2 * M_PI);
                    for (int k = kLow, g = 0; k <= kHigh; ++k) {
                        while (g + 1 < good.size() && good[g + 1] <= k) ++g;
                        if (k <= good[0]) ph[k] = un[0];
                        else if (g + 1 >= good.size()) ph[k] = un[g];
                        else ph[k] = un[g] + (un[g + 1] - un[g]) * (k - good[g]) / double(good[g + 1] - good[g]);
                    }
                }
            }
            for (int k = 0; k <= N / 2; ++k) sum[k] += a[k].real() * std::cos(ph[k]) + a[k].imag() * std::sin(ph[k]);
            ++mertzSweeps;
        } else {
            // The magnitude (power-spectrum phase correction): for double-sided sweeps it matches the vendor software's
            // single channel as closely as Mertz does on the recorded files, and it cannot flip sign on a 180-degree phase jump.
            for (int k = 0; k <= N / 2; ++k) sum[k] += std::abs(a[k]);
        }
    }
    // (a single-sided sweep holds half of the symmetric interferogram: its magnitude is about half)
    const double scale = 0.0625 * p.csf * 2.0 / sweeps * (oneSided ? 2.0 : 1.0);   // The vendor software's single-channel units (empirical, see the header)
    Spectrum s;
    s.ordinate = kSingleChannel;
    for (int k = kHigh; k >= kLow; --k) {
        s.x << k * dnu;
        s.y << sum[k] * scale;
    }
    s.meta["laser_wavenumber"] = p.laserWavenumber;
    s.meta["points_per_sweep"] = len;
    s.meta["fft_points"] = N;
    s.meta["apodization"] = FtOptions::apodizationName(p.apodization);
    s.meta["zero_filling"] = p.zeroFill;
    if (!oneSided) s.meta["phase_option"] = p.mertzDoubleSided ? "mertz" : "magnitude";   // the user's choice (sample and background must agree)
    s.meta["phase_correction"] = mertzSweeps == sweeps ? "Mertz" : mertzSweeps ? "Mertz and power spectrum (magnitude)"
                                                                          : "power spectrum (magnitude)";
    if (oneSided) s.meta["sweep"] = "single-sided";
    *out = s;
    return true;
}

}  // namespace ir
