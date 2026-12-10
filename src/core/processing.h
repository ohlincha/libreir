#pragma once
// Spectral processing of what is shown (the raw data are never changed), after the baseline:
//   baseline (baseline.h, in absorbance) -> smooth -> normalise -> derivative; peaks picked on the result.
//
// smooth      Savitzky-Golay, `smooth` points (odd, 5-51), polynomial order 2 or 3; 0 = off.
// normalise   none
//             area    the area under the whole spectrum is 1 (y / ∫y dν̃, trapezoids, ν̃ in cm-1)
//             max     the largest value is 1 (y / max)
//             minmax  from 0 to 1 ((y - min) / (max - min))
//             region  the area between two wavenumbers is 1 (y / ∫ from lo to hi of y dν̃)
//             offset  the mean between two wavenumbers is 0 (y - mean in the region; a region without bands)
// derivative  1st or 2nd with respect to wavenumber (dA/dν̃ per cm-1, d²A/dν̃² per cm-2): Savitzky-Golay
//             derivative over the smoothing window (9 points when smoothing is off), so it is smoothed in one step
//             (not smoothed twice).
// peaks       noise-based: local maxima more than `snr` times the noise above their surroundings (prominence);
//             noise from the point-to-point differences (robust, median-based). Bands are maxima in A, minima in
//             %T and in a 2nd derivative; none are picked on a 1st derivative.
// Normalisation and derivatives apply to absorbance only; in %T only smoothing and peaks apply. A single channel
// is never processed. Ported in part from LibreRaman (lr::sig::savgolFilter, findPeaks; lr::peaks::pick).
#include "core/spectrum.h"

#include <QJsonObject>

namespace ir {

struct Processing {
    int smooth = 0;                              // Savitzky-Golay window in points (odd), 0 = off
    int order = 2;                               // 2 or 3
    QString normalise = QStringLiteral("none");  // none, area, max, minmax, region, offset
    double regionLo = 0, regionHi = 0;           // cm-1, for region and offset
    int derivative = 0;                          // 0, 1, 2
    bool peaks = false;
    double snr = 10;                             // peak threshold: prominence / noise

    bool isActive() const { return smooth > 0 || normalise != "none" || derivative > 0 || peaks; }
    bool needsRegion() const { return normalise == "region" || normalise == "offset"; }
    QJsonObject toJson() const;
    // Changes only what o gives (smooth, order, normalise, region ("lo,hi" or [lo, hi]), derivative, peaks, snr).
    static bool fromJson(const QJsonObject& o, Processing* out, QString* error);
    QString describe() const;   // one line for file headers: "smoothing Savitzky-Golay 9 points, order 2; ..."
    QString chip() const;       // short: "smooth · area · 2nd deriv · peaks" ("none")
};

struct Peak {
    double x = 0, y = 0, snr = 0;   // cm-1, the value shown, signal-to-noise
};

// s processed (title and metadata kept): meta["processing"] the steps as text (baseline included), meta["y_label"]
// for the plot ("A · area-normalised", "d²A/dν̃²"), meta["y_column"] for CSV; with peaks, meta["peaks"] (text).
// peaks: those found, by decreasing wavenumber.
Spectrum process(const Spectrum& s, const Processing& p, QVector<Peak>* peaks = nullptr);
QByteArray peaksCsv(const QVector<Peak>& peaks, const QString& yLabel);

namespace sig {
// Savitzky-Golay filter (scipy.signal.savgol_filter, mode "interp"): the deriv-th derivative per point.
QVector<double> savgol(const QVector<double>& y, int window, int order, int deriv = 0);
double noiseLevel(const QVector<double>& y);   // sigma from the first differences (median absolute deviation)
// Peaks (maxima, or minima) more prominent than snr times the noise (as scipy.signal.find_peaks), by decreasing x.
QVector<Peak> pickPeaks(const QVector<double>& x, const QVector<double>& y, double snr, bool minima);
}  // namespace sig

}  // namespace ir
