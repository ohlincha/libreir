#pragma once
// The simulators' optical model: what reaches the detector at each wavenumber.
// - the source and optics: a ~1200 K glow bar, a KBr beamsplitter (its efficiency oscillates across the range and falls
//   off at both ends), KBr windows cutting off below ~400 cm-1, a DLaTGS detector (flat);
// - the air in the beam: CO2 (rotational lines of the 2349 and 667 cm-1 bands) and water vapour (lines of the bend near
//   1595 and the stretches near 3700 cm-1), scaled by how much air is left (0: evacuated);
// - with the sample in: a polystyrene reference film (~38 um), its bands and its interference fringes.
// Lines are much narrower than the bench's resolution: the transmittance is averaged over each bin, as an
// interferometer of that resolution sees it.
#include <QVector>

namespace sim {

// detector signal per bin (bin k covers k*dnu +- dnu/2), peak of the empty-beam signal = 1
QVector<double> singleChannel(int bins, double dnu, bool sample, double air);

double polystyreneAbsorbance(double w);   // decadic, the film alone (no fringes)

}  // namespace sim
