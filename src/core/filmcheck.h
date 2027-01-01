#pragma once
// The check with a built-in polystyrene film: the film's bands against certified positions, the separation of two
// close pairs of bands, and the noise, with a verdict and advice. Works on any absorbance spectrum of the film.
//
// Band positions: NIST Standard Reference Material 1921b, certificate of 15 September 2026, table 4 (certified band
// minimum, vacuum wavenumbers; an FT spectrometer whose laser wavenumber is the vacuum value needs no air correction);
// method: D. Gupta, L. Wang, L. M. Hanssen, J. J. Hsia, R. V. Datla, NIST Special Publication 260-122 (1995),
// doi:10.6028/NIST.SP.260-122. Of its 14 bands the ones the pharmacopoeia uses too (and 906.6): the others are certified
// no better than 1 cm-1 (539, 842, 1069), or stand on the flank of a stronger band, so that their maximum moves with the
// resolution and apodization (3001, 3026, 3082).
// Limits: 1.0 cm-1 for each band, and for the resolution A(2849.5) - A(2870) > 0.33 and A(1583) - A(1589) > 0.08 (a film
// about 35 um thick): European Pharmacopoeia 7.0, general chapter 2.2.24, Fourier-transform instruments. The built-in
// film is not a certified one and its thickness is not known: the second limit pair depends on it.
// Noise: root mean square around a parabola from 2050 to 2200 cm-1 (no strong bands, no CO2), in %T; the limit
// (0.1 %T for 16 scans at 4 cm-1) is LibreIR's own, a few times the noise of the quietest spectra saved from the bench.
#include "core/spectrum.h"

#include <QJsonObject>
#include <QVector>

namespace ir::film {

struct Reference {
    double position, uncertainty;   // cm-1; expanded uncertainty (k = 4)
};
const QVector<Reference>& references();
constexpr double kMaxShift = 1.0, kMinA2850 = 0.33, kMinA1583 = 0.08, kMaxNoise = 0.1;

struct Band {
    double reference = 0, uncertainty = 0;
    double found = NAN, shift = NAN;   // cm-1; NAN: not found
};

struct Report {
    QVector<Band> bands;
    bool film = false;           // the film's strong bands are there
    double scale = NAN;          // relative error of the wavenumber scale (fit through 0)
    double scatter = NAN;        // what the fit leaves, RMS, cm-1
    double largest = NAN;        // the largest shift, cm-1, with its sign
    double a2850 = NAN, a1583 = NAN;   // the resolution test's two absorbance differences
    double noise = NAN;          // RMS, %T
    double noiseA = NAN;         // the same as absorbance, at the measured transmittance (used to place weak bands)
    QString level;               // green, yellow, red
    QString verdict;             // one line
    QStringList advice;
    QJsonObject toJson() const;
};

// fine: the film's absorbance with close points (zero filling 8) and no apodization (the certificate asks for that at
// 4 cm-1), for positions and resolution; plain: the usual calculation, for the noise
Report check(const Spectrum& fine, const Spectrum& plain);
QByteArray toCsv(const QJsonObject& report);   // the table, with the verdict as comment lines

}  // namespace ir::film
