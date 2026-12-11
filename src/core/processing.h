#pragma once
// Spectral processing of what is shown (the raw data are never changed), after the baseline:
//   baseline (baseline.h, in absorbance) -> smooth -> normalise -> derivative; peaks picked on the result.
//
// smooth      Savitzky-Golay, `smooth` points (odd, 5-51), polynomial order 2, 3 or 4; 0 = off. Orders 2 and 3 give
//             the same smoothing (and 2nd derivative): a symmetric window's odd terms drop out; order 4 keeps narrow
//             bands better.
// normalise   none
//             area    the area under the whole spectrum is 1 (y / ∫y dν̃, trapezoids, ν̃ in cm-1)
//             max     the largest value is 1 (y / max)
//             minmax  from 0 to 1 ((y - min) / (max - min))
//             region  the area between two wavenumbers is 1 (y / ∫ from lo to hi of y dν̃)
//             offset  the mean between two wavenumbers is 0 (y - mean in the region; a region without bands);
//                     no effect on a derivative, so not applied with one
//             region and offset need measured points over at least 80 % of the region (3 or more).
// derivative  1st or 2nd with respect to wavenumber (dA/dν̃ per cm-1, d²A/dν̃² per cm-2): one Savitzky-Golay
//             derivative over the smoothing window (9 points when smoothing is off), so smoothing is part of the same
//             step. Needs evenly spaced wavenumbers (skipped otherwise, with the reason in the steps).
// peaks       noise-based: local maxima more than `snr` times the noise above their surroundings (prominence). The
//             noise is estimated on the unprocessed data (point-to-point differences, median-based) and carried
//             through the smoothing or derivative filter (its coefficients' root sum of squares), so smoothing does
//             not make noise look like bands. Bands are maxima in A, minima in %T and in a 2nd derivative; none are
//             picked on a 1st derivative. Heights are those of the curve shown.
// Missing values (NaN) split the spectrum into parts; each part is smoothed, differentiated and searched for peaks
// on its own (a part shorter than the window is left as measured, or without a derivative), and normalisation uses
// measured points only. Normalisation and derivatives apply to absorbance only; in %T only smoothing and peaks
// apply. Single channels and spectra already processed (ordinate "processed", e.g. a processed file opened again)
// are never processed. Ported in part from LibreRaman (lr::sig::savgolFilter, findPeaks; lr::peaks::pick).
#include "core/spectrum.h"

#include <QJsonObject>

namespace ir {

struct Processing {
    int smooth = 0;                              // Savitzky-Golay window in points (odd), 0 = off
    int order = 2;                               // 2, 3 or 4
    QString normalise = QStringLiteral("none");  // none, area, max, minmax, region, offset
    double regionLo = 0, regionHi = 0;           // cm-1, for region and offset
    int derivative = 0;                          // 0, 1, 2
    bool peaks = false;
    double snr = 10;                             // peak threshold: prominence / noise

    bool isActive() const { return smooth > 0 || normalise != "none" || derivative > 0 || peaks; }
    bool needsRegion() const { return normalise == "region" || normalise == "offset"; }
    QJsonObject toJson() const;
    // Changes only what o gives (smooth, order, normalise, region ("lo,hi" or [lo, hi]), derivative, peaks, snr);
    // values of the wrong type or out of range are refused (nothing changed).
    static bool fromJson(const QJsonObject& o, Processing* out, QString* error);
    QString chip() const;       // short: "smooth · area · 2nd deriv · peaks" ("none")
};

struct Peak {
    double x = 0, y = 0, snr = 0;   // cm-1, the value shown, signal-to-noise
};

// s processed (title and metadata kept): meta["processing"] the steps applied, as text (baseline included; a step
// that could not be applied says why), meta["y_label"] for the plot ("A · area-normalised", "d²A/d(cm⁻¹)²"),
// meta["y_column"] for CSV; with peaks, meta["peaks"] (text). peaks: those found, by decreasing wavenumber;
// picked: whether peaks were searched for (false on a 1st derivative, a single channel ...).
Spectrum process(const Spectrum& s, const Processing& p, QVector<Peak>* peaks = nullptr, bool* picked = nullptr);
// One CSV: wavenumber, the value shown, S/N (and a first column with the spectrum's title when titled is given).
QByteArray peaksCsv(const QVector<Peak>& peaks, const QString& yLabel, const QString& title = {});

namespace sig {
// Savitzky-Golay filter (scipy.signal.savgol_filter, mode "interp"): the deriv-th derivative per point.
QVector<double> savgol(const QVector<double>& y, int window, int order, int deriv = 0);
// Its coefficients in the middle of the window (per point; the filter is their dot product with the window).
QVector<double> savgolCoefficients(int window, int order, int deriv = 0);
double noiseLevel(const QVector<double>& y);   // sigma from the first differences (median absolute deviation)
// Peaks (maxima, or minima) more prominent than snr times sigma (noiseLevel(y) when sigma <= 0), by decreasing x.
// presmooth: located on a 7-point smoothed copy (for unsmoothed data); heights are y's. Prominence as
// scipy.signal.peak_prominences, in O(n log n).
QVector<Peak> pickPeaks(const QVector<double>& x, const QVector<double>& y, double snr, bool minima, double sigma = -1,
                        bool presmooth = true);
}  // namespace sig

}  // namespace ir
