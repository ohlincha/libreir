#pragma once
// From interferogram to spectrum, the way the vendor software does it for Harry (checked offline against the vendor software's own
// results: the processing notes in ../ftir/notes/; 2e-5 RMS of the maximum on 7 files).
//
//   - Acquisition DD: a forward and a backward sweep, concatenated, each with its zero path difference (ZPD) at its
//     largest absolute value.
//   - Each sweep: Blackman-Harris 3-term apodization over the whole sweep, zero-filled to 2^n >= 2 * sweep length
//     (ZFF=2: 16384 for 14730-point sweeps), rotated so ZPD is the first point, FFT.
//     These two are the defaults; the operator may choose others (FtOptions, LibreIR's own calculation: nothing is
//     sent to the bench): zero filling 1, 2, 4, 8 (1: half of 2's points; a sweep longer than the transform is
//     wrapped around, which samples the same spectrum more coarsely), apodization Blackman-Harris 3-term (bh3),
//     4-term (bh4), Happ-Genzel, triangular, Norton-Beer weak, medium, strong (nb-weak ...), boxcar (none), each over the whole sweep.
//   - Phase, double-sided sweeps: the magnitude spectrum (as the vendor software's power-spectrum mode). Mertz matched
//     equally on 6 files but flipped sign on a 180-degree phase jump in one; the magnitude cannot.
//   - Phase, single-sided sweeps: Mertz (the phase from the short double-sided part, and the ramp
//     over it; the phase resolution's points, 3.6 LWN / PHR); the magnitude of a single-sided sweep makes lines 1.5-1.7
//     times too wide. Fewer than 16 points before
//     the zero path difference: the magnitude.
//   - The sweeps averaged; sample spacing half a laser fringe, so point k is at k * 2 * LWN / N cm-1.
//   - The interferogram times its CSF, and the sum of the sweeps times 0.0625 (empirical): the vendor software's single-channel units.
#include "core/spectrum.h"

#include <QStringList>
#include <QVector>
#include <complex>

namespace ir {

using cplx = std::complex<double>;
void fft(QVector<cplx>& a);   // in place, size a power of two

QVector<double> blackmanHarris3(int n);

struct FtOptions {
    int zeroFill = 2;                               // 1, 2, 4, 8
    QString apodization = QStringLiteral("bh3");   // bh3, bh4, happ-genzel, triangular, nb-weak, nb-medium, nb-strong, boxcar
    // the phase correction of double-sided sweeps: "magnitude" (power spectrum, the default) or "mertz" (Mertz's method:
    // the real part turned back by the phase of the centre, so the noise at 0 %T averages to zero instead of a positive floor);
    // single-sided sweeps always use Mertz's method (the magnitude when too short a side was measured)
    QString phase = QStringLiteral("magnitude");
    bool isDefault() const { return zeroFill == 2 && apodization == "bh3" && phase == "magnitude"; }
    bool operator==(const FtOptions& o) const { return zeroFill == o.zeroFill && apodization == o.apodization && phase == o.phase; }
    bool operator!=(const FtOptions& o) const { return !(*this == o); }
    static const QStringList& apodizations();
    static QString apodizationName(const QString& code);   // "Blackman-Harris 3-term" ...
};
QVector<double> apodization(int n, const QString& code);   // over n points (empty for an unknown code)

struct FtParams {
    double laserWavenumber = 15799.797586;   // LWN (cm-1)
    int sweeps = 2;                          // AQM=DD: 2 (forward + backward); single-sided acquisition: 1
    int zeroFill = 2;                        // ZFF (1, 2, 4, 8)
    QString apodization = QStringLiteral("bh3");
    double phaseResolution = 32;             // PHR (cm-1): a single-sided sweep's phase from 3.6 LWN / PHR points around ZPD
                                             // (the vendor software's count: 1777 at 32 cm-1 on Harry), Mertz only
    double low = 400, high = 4000;           // output range, cm-1
    double csf = 1.0;                        // the interferogram block's scale factor (CSF: 0.2 at 10 scans, 0.1 at 20)
    // where the zero path difference should be in the first sweep (from the scan geometry; later sweeps alternate
    // forward/backward, so the backward one's is mirrored): the largest point is looked for only within zpdSearch
    // points of it, and the sidedness follows from it, so noise cannot change the transform. -1: the largest point.
    int zpd = -1;
    int zpdSearch = 64;
    bool mertzDoubleSided = false;           // Mertz's phase correction for double-sided sweeps too (FtOptions::phase "mertz")
};

// The single channel (ordinate "SC") from an interferogram, over [low, high] cm-1, highest wavenumber first (as
// The vendor software stores it). Returns false if the interferogram is too short.
bool singleChannel(const QVector<float>& ifg, const FtParams& p, Spectrum* out, QString* error);

}  // namespace ir
