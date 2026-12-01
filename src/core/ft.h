#pragma once
// From interferogram to spectrum, the way OPUS does it for the VERTEX 80v (checked offline against OPUS's own
// results: ftir/notes/vertex80v-processing.md; 2e-5 RMS of the maximum on 7 files).
//
//   - Acquisition DD: a forward and a backward sweep, concatenated, each with its zero path difference (ZPD) at its
//     largest absolute value.
//   - Each sweep: Blackman-Harris 3-term apodization over the whole sweep, zero-filled to 2^n >= 2 * sweep length
//     (ZFF=2: 16384 for 14730-point sweeps), rotated so ZPD is the first point, FFT.
//   - Phase: the magnitude spectrum (as OPUS's power-spectrum mode). Mertz matched equally on 6 files but
//     flipped sign on a 180-degree phase jump in one; the magnitude cannot.
//   - The sweeps averaged; sample spacing half a laser fringe, so point k is at k * 2 * LWN / N cm-1.
//   - The interferogram times its CSF, and the sum of the sweeps times 0.0625 (empirical): OPUS's single-channel units.
#include "core/spectrum.h"

#include <QVector>
#include <complex>

namespace ir {

using cplx = std::complex<double>;
void fft(QVector<cplx>& a);   // in place, size a power of two

QVector<double> blackmanHarris3(int n);

struct FtParams {
    double laserWavenumber = 15799.797586;   // LWN (cm-1)
    int sweeps = 2;                          // AQM=DD: 2 (forward + backward); single-sided acquisition: 1
    int zeroFill = 2;                        // ZFF
    int phasePoints = 1024;                  // around ZPD (OPUS PHR 32 cm-1 on the VERTEX 80v)
    double low = 400, high = 4000;           // output range, cm-1
    double csf = 1.0;                        // the interferogram block's scale factor (CSF: 0.2 at 10 scans, 0.1 at 20)
};

// The single channel (ordinate "SC") from an interferogram, over [low, high] cm-1, highest wavenumber first (as
// OPUS stores it). Returns false if the interferogram is too short.
bool singleChannel(const QVector<float>& ifg, const FtParams& p, Spectrum* out, QString* error);

}  // namespace ir
