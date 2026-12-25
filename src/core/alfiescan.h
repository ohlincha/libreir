#pragma once
// Alfie's scans: the bench hands out every sweep of the mirror as a file of its own, sampled at constant time, not yet an
// interferogram over the path difference (protocols/alfie.md, seen 2026-12-23).
//
// Such a file: block 0x1800007, 32-bit integers, two interleaved channels of NPT values each: 0 the infrared signal (RDR
// samples/s), 1 the time stamp of the last laser fringe, value / 2^28 of a sample. It jumps when a new fringe came.
// Block 0x1800017: NPT, CSF, NSN (the scan's number, from 0), DAT, TIM, RDR, ALW (the laser's wavenumber as the bench
// has measured it for this scan; the LWN of the settings file is only nominal: 11619.63 against 11615.31 on 2026-12-23,
// when water vapour lines gave 11620.1 +- 0.6 and polystyrene bands lay 0.043 % low with LWN).
//
// From them: the signal at every laser fringe and midway between two (the point spacing of every file the bench's
// original software saved: half a fringe), averaged over the sweeps of each direction, and written as one ordinary file
// with a forward and a backward sweep. Everything after that is the same as for the other benches.
#include "core/specfile.h"

#include <QByteArray>
#include <QString>
#include <QVector>
#include <cmath>

namespace ir::alfie {

struct RawScan {
    int number = -1;              // NSN, from 0: even forward, odd backward
    double rate = 0;              // samples per second
    double laser = 0;             // ALW, cm-1; 0: not given
    QString date, time;
    bool saturated = false;       // a value at the end of the converter's range
    QVector<double> signal;       // times CSF
    QVector<qint32> stamp;
};
bool isScan(const QByteArray& file);   // has the time-sampled block
bool readScan(const QByteArray& file, RawScan* out, QString* error);

// The signal at the laser fringes and midway between them. [first, last]: where the mirror moved evenly (the turning
// points at the ends are not usable).
struct Sweep {
    QVector<double> y;
    int first = 0, last = -1;
};
bool resample(const RawScan& scan, Sweep* out, QString* error);

int pointsPerSide(double resolution);   // of the zero path difference: 5226 at 4 cm-1, as in the bench's saved files

class ScanSum {
public:
    explicit ScanSum(double resolution) : m_want(pointsPerSide(resolution)) {}
    bool add(const RawScan& scan, QString* error);
    int scans() const { return m_n[0] + m_n[1]; }
    int count(int direction) const { return m_n[direction]; }
    int center(int direction) const { return m_center[direction]; }   // of its first sweep, in half fringes
    double peak(int direction) const { return m_n[direction] ? std::abs(m_sum[direction][m_side]) / m_n[direction] / 65536 : 0; }   // there; 32768: full scale
    int side() const;   // points beside the centre in file()
    // One file with the averages. instrument: the bench's last small file (parameters only) or what is known without it;
    // it must hold LWN. The points are put half a fringe of that nominal laser apart, with the laser wavenumber the scans
    // give: so all spectra have the same points, whatever the laser does, as those of the bench's original software.
    double laser() const { return m_lasers ? m_laser / m_lasers : 0; }
    // Only when the two are within 0.3 % (fits); the bench's differ by 0.04 %.
    SpecFile file(const SpecFile& instrument) const;
    bool fits(double nominal) const { return laser() <= 0 || (nominal > 0 && std::abs(laser() / nominal - 1) < 0.003); }

private:
    int m_want, m_side = 0;
    int m_n[2] = {0, 0};
    double m_laser = 0;
    int m_lasers = 0;
    int m_center[2] = {0, 0};
    QVector<double> m_sum[2], m_ref[2];
    QString m_date, m_time;
};

// Such a file with only `side` points kept beside each sweep's centre (fewer than it has); empty if that is not possible
QByteArray shortened(const QByteArray& file, int side);

// The laser wavenumber the bench's configuration page gives for its stored calibration 2 (ITC=2, the one every request
// asks for): "*!2=11615.305517cm-1@*!1=...". 0: not given.
double storedLaser(const QString& itcList);

// The simulator's scan file: signal and time stamp in turn
QByteArray writeScan(int number, int fileNo, int samples, const QVector<qint32>& interleaved, const QString& date, const QString& time,
                     double laser);

}  // namespace ir::alfie
