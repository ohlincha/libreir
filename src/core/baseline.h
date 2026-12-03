#pragma once
// Baseline correction. Always done on absorbance, so A and %T agree:
//   A_corrected = A - b,   %T_corrected = %T * 10^b   (b: the baseline in absorbance)
// Methods:
//   rubberband  the lower convex hull of the spectrum (as the vendor software's rubberband, without its "bowing")
//   points      straight lines through points the operator chose (each: the spectrum's mean within ±2 points);
//               level beyond the first and last point; one point = a constant offset
// The raw spectrum is never changed; a single channel is never corrected.
#include "core/spectrum.h"

#include <QJsonObject>

namespace ir {

struct Baseline {
    QString method = QStringLiteral("none");   // none, rubberband, points
    QVector<double> points;                     // cm-1, for "points"

    bool isActive() const { return method == "rubberband" || (method == "points" && !points.isEmpty()); }
    QJsonObject toJson() const;
    static bool fromJson(const QJsonObject& o, Baseline* out, QString* error);
};

// The baseline in absorbance on s's axis (s in A or %T). False if it does not apply.
bool baselineAbsorbance(const Spectrum& s, const Baseline& b, QVector<double>* out);
// s corrected (title and metadata kept, meta["baseline"] set), and optionally the baseline in s's ordinate.
Spectrum correctBaseline(const Spectrum& s, const Baseline& b, Spectrum* baselineCurve = nullptr);

}  // namespace ir
