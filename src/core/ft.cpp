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
    static const QStringList a{"bh3", "bh4", "happ-genzel", "triangular", "boxcar"};
    return a;
}

QString FtOptions::apodizationName(const QString& c) {
    if (c == "bh3") return "Blackman-Harris 3-term";
    if (c == "bh4") return "Blackman-Harris 4-term";
    if (c == "happ-genzel") return "Happ-Genzel";
    if (c == "triangular") return "triangular";
    if (c == "boxcar") return "boxcar (none)";
    return c;
}

QVector<double> apodization(int n, const QString& c) {
    if (c == "bh3") return blackmanHarris3(n);
    if (!FtOptions::apodizations().contains(c)) return {};
    QVector<double> w(n);
    for (int i = 0; i < n; ++i) {
        const double x = n > 1 ? double(i) / (n - 1) : 0.5;
        if (c == "bh4")
            w[i] = 0.35875 - 0.48829 * std::cos(2 * M_PI * x) + 0.14128 * std::cos(4 * M_PI * x) - 0.01168 * std::cos(6 * M_PI * x);
        else if (c == "happ-genzel") w[i] = 0.54 - 0.46 * std::cos(2 * M_PI * x);
        else if (c == "triangular") w[i] = 1 - std::abs(2 * x - 1);
        else w[i] = 1;
    }
    return w;
}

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
    const int N = p.zeroFill == 1 ? nextPow2(len) / 2 : nextPow2(len) * (p.zeroFill / 2);
    const double dnu = 2 * p.laserWavenumber / N;
    // The vendor software's range for LFQ 400 / HFQ 4000 at 4 cm-1: 399.24 to 3996.24 (the grid points floor(400/d) .. floor(4000/d)-1)
    const int kLow = std::max(1, int(std::floor(p.low / dnu))), kHigh = std::min(N / 2, int(std::floor(p.high / dnu)) - 1);
    if (kHigh <= kLow) {
        if (error) *error = "empty wavenumber range";
        return false;
    }
    QVector<double> sum(N / 2 + 1, 0.0);
    const QVector<double> win = apodization(len, p.apodization);
    if (win.isEmpty()) {
        if (error) *error = "unknown apodization " + p.apodization;
        return false;
    }
    for (int s = 0; s < sweeps; ++s) {
        const float* h = ifg.constData() + s * len;
        int z = 0;
        double mean = 0;
        for (int i = 0; i < len; ++i) {
            mean += h[i];
            if (std::abs(h[i]) > std::abs(h[z])) z = i;
        }
        mean /= len;
        // the whole sweep, apodized, zero-filled, ZPD rotated to 0
        QVector<cplx> a(N, cplx(0));
        // (+=: with fewer transform points than the sweep (ZFF=1) the sweep wraps around; otherwise each point once)
        for (int i = 0; i < len; ++i) a[((i - z) % N + N) % N] += (h[i] - mean) * win[i];
        fft(a);
        // The magnitude (power-spectrum phase correction): it matches the vendor software's single channel as closely as Mertz
        // does on the recorded files, and it cannot flip sign on a 180-degree phase jump (as Mertz did on one file).
        for (int k = 0; k <= N / 2; ++k) sum[k] += std::abs(a[k]);
    }
    const double scale = 0.0625 * p.csf * 2.0 / sweeps;   // The vendor software's single-channel units (empirical, see the header)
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
    s.meta["phase_correction"] = "power spectrum (magnitude)";
    *out = s;
    return true;
}

}  // namespace ir
