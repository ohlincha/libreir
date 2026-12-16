#include "core/simspectrum.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>

namespace sim {

namespace {
constexpr double kC2 = 1.4388;   // second radiation constant, cm K
constexpr double kFineStep = 0.02, kFineMax = 8000;   // cm-1
constexpr double kPi = 3.14159265358979323846;

// gas absorption coefficients (natural, for full air) on a fine grid: lines far narrower than any bin
struct Gas {
    QVector<float> k;
    void line(double c, double peak, double hw) {
        if (c <= 0 || c >= kFineMax || peak <= 0) return;
        const int i0 = std::max(0, int((c - 40 * hw) / kFineStep)), i1 = std::min(int(k.size()) - 1, int((c + 40 * hw) / kFineStep));
        for (int i = i0; i <= i1; ++i) {
            const double x = (i * kFineStep - c) / hw;
            k[i] += float(peak / (1 + x * x));
        }
    }
};

// a linear molecule's band: P and R branches (and Q for a perpendicular band), even J only (CO2), thermal populations
void linearBand(Gas* g, double nu0, double b0, double b1, bool qBranch, double scale, double hw) {
    const double t = 296;
    double top = 0;
    for (int pass = 0; pass < 2; ++pass)
        for (int j = 0; j <= 100; j += 2) {
            const double pop = std::exp(-kC2 * b0 * j * (j + 1) / t);
            const double r = nu0 + b1 * (j + 1) * (j + 2) - b0 * j * (j + 1), sr = (j + 1) * pop;
            const double p = nu0 + b1 * (j - 1) * j - b0 * j * (j + 1), sp = j * pop;
            const double q = nu0 + (b1 - b0) * j * (j + 1), sq = qBranch ? (2 * j + 1) * pop : 0;
            if (pass == 0) {
                top = std::max({top, sr, sp, sq});
                continue;
            }
            g->line(r, scale * sr / top, hw);
            if (j > 0) g->line(p, scale * sp / top, hw);
            if (qBranch) g->line(q, scale * sq / top, hw);
        }
}

// water vapour: an asymmetric top has no simple pattern; lines are spread over the band with P/R lobes and a
// realistic spread of strengths (a fixed pseudo-random set, the same every run)
void waterBand(Gas* g, double nu0, int lines, double lobe, double spread, double scale, std::uint32_t seed) {
    std::uint32_t s = seed;
    auto uni = [&] {
        s = s * 1664525u + 1013904223u;
        return (s >> 8) / double(1 << 24);
    };
    auto gauss = [&] { return std::sqrt(-2 * std::log(std::max(1e-12, uni()))) * std::cos(2 * kPi * uni()); };
    for (int n = 0; n < lines; ++n) {
        const double side = uni() < 0.5 ? -1 : 1;
        const double x = side * std::abs(lobe + spread * gauss());
        const double env = std::exp(-std::pow((std::abs(x) - lobe) / (1.4 * spread), 2));
        const double strength = std::exp(-1.3 + 1.3 * gauss());
        g->line(nu0 + x, scale * env * std::min(strength, 6.0), 0.09);
    }
}

const QVector<float>& gasTable() {
    static Gas g;
    static std::once_flag once;
    std::call_once(once, [] {
        g.k = QVector<float>(int(kFineMax / kFineStep) + 1, 0.f);
        linearBand(&g, 2349.143, 0.39022, 0.38714, false, 9.0, 0.075);   // CO2 antisymmetric stretch
        linearBand(&g, 667.380, 0.39022, 0.39064, true, 2.5, 0.075);     // CO2 bend
        linearBand(&g, 3714.78, 0.39022, 0.38660, false, 0.12, 0.075);   // CO2 combination bands
        linearBand(&g, 3612.84, 0.39022, 0.38750, false, 0.08, 0.075);
        waterBand(&g, 1594.7, 520, 95, 75, 2.2, 7);     // H2O bend
        waterBand(&g, 3755.9, 420, 105, 80, 1.5, 11);   // H2O antisymmetric stretch
        waterBand(&g, 3657.1, 160, 95, 70, 0.25, 13);   // H2O symmetric stretch
    });
    return g.k;
}

// the source through the optics, empty beam
double optics(double w) {
    if (w < 300 || w > 7900) return 0;
    const double planck = w * w * w / (std::exp(kC2 * w / 1250) - 1);
    const double split = 0.55 + 0.3 * std::cos(2 * kPi * (w - 2300) / 6500);   // KBr beamsplitter, broad oscillation
    const double kbr = 1 - std::exp(-(w - 300) / 70);                          // windows and beamsplitter substrate
    const double modulation = std::exp(-std::pow(w / 11000, 2));                 // alignment, more critical at short wavelengths
    return std::max(0.0, planck * split * kbr * modulation);
}

double opticsPeak() {
    static const double peak = [] {
        double m = 0;
        for (double w = 300; w <= 7900; w += 1) m = std::max(m, optics(w));
        return m;
    }();
    return peak;
}

struct Band {
    double c, a, hw;
};
// polystyrene film, ~38 um: positions as in reference films, strengths and widths approximate
const Band kPs[] = {{3103, .15, 6},  {3082, .55, 5},  {3060, .85, 5},  {3026, 1.25, 6}, {3001, .35, 5},  {2923, 1.6, 14},
                    {2850, .75, 10}, {1943, .12, 9},  {1871, .09, 9},  {1802, .07, 9},  {1745, .04, 9},  {1668, .03, 8},
                    {1601, .48, 4},  {1583, .16, 4},  {1493, 1.2, 4.5}, {1452, 1.1, 5},  {1372, .05, 6},  {1328, .05, 6},
                    {1311, .04, 6},  {1181, .07, 4},  {1154, .09, 4},  {1069, .22, 4},  {1028, .42, 4},  {965, .07, 5},
                    {906, .22, 4},   {841, .08, 5},   {757, 1.6, 5},   {698, 2.4, 6},   {621, .05, 4},   {540, .9, 7}};
}  // namespace

double polystyreneAbsorbance(double w) {
    double a = 0.02 + 0.06 * std::pow(w / 4000, 2);   // scattering: rising to high wavenumber
    for (const Band& b : kPs) {
        const double x = (w - b.c) / b.hw;
        a += b.a * (0.5 / (1 + x * x) + 0.5 * std::exp(-std::log(2.0) * x * x));   // pseudo-Voigt
    }
    return a;
}

QVector<double> singleChannel(int bins, double dnu, bool sample, double air) {
    QVector<double> out(bins, 0.0);
    const QVector<float>& k = gasTable();
    const double peak = opticsPeak();
    const double nd4pi = 4 * kPi * 1.59 * 38e-4;   // film fringes: 2 n d, period ~83 cm-1
    for (int j = 1; j < bins; ++j) {
        const double w = j * dnu;
        const double o = optics(w);
        if (o <= 0) continue;
        double t = 1;
        if (air > 0) {   // the bin's mean transmittance
            const int i0 = std::max(0, int((w - dnu / 2) / kFineStep)), i1 = std::min(int(k.size()) - 1, int((w + dnu / 2) / kFineStep));
            if (i1 >= i0) {
                double sum = 0;
                for (int i = i0; i <= i1; ++i) sum += std::exp(-air * k[i]);
                t = sum / (i1 - i0 + 1);
            }
        }
        if (sample) t *= std::pow(10.0, -polystyreneAbsorbance(w)) * (1 + 0.04 * std::cos(nd4pi * w));
        out[j] = o / peak * t;
    }
    return out;
}

}  // namespace sim
