#pragma once
// Spectrometer files (the bench's binary format): what Harry sends after a scan (w<N>.0, a<N>.0, d<N>.0) and what the vendor software saves.
//
// Layout (little-endian): a 24-byte header (magic 0x0a0afefe, version double, directory offset, max blocks,
// block count), then a directory of 12-byte entries (type, length in 4-byte words, offset). A block is either data
// (float32 values) or a parameter list: entries of a 3-letter name + NUL, a uint16 type (0 int32, 1 double,
// 2..4 text), a uint16 size in 2-byte words, then the value; ended by "END".
//
// Block types seen (protocols/harry.md): 0x0807 sample interferogram, 0x080b background interferogram,
// 0x0817/0x081b their data parameters (NPT, CSF, DAT, TIM), 0x20/0x28 instrument parameters (LWN laser wavenumber),
// 0x30 acquisition (NSS, RES, AQM), 0x40 FT (APF, ZFF, PHR, PHZ, LFQ, HFQ), 0x60 optics (APT, SRC, BMS, DTC, VEL),
// 0xa0 sample (SNM, CNM); the vendor software's own results: 0x0407/0x040b single channels, 0x100f absorbance, 0x140f transmittance (1 = 100 %), 0x0c07 phase.
#include <QByteArray>
#include <QMap>
#include <QString>
#include <QVariant>
#include <QVector>

namespace ir {

struct SpecBlock {
    quint32 type = 0;
    QMap<QString, QVariant> params;   // parameter blocks
    QVector<float> data;              // data blocks
    bool isParams = false;
};

struct SpecFile {
    QVector<SpecBlock> blocks;
    const SpecBlock* find(quint32 type) const;
    // A parameter from the first parameter block that has it (or from `type` if given).
    QVariant param(const QString& name, quint32 type = 0) const;
    const QVector<float>* data(quint32 type) const;
};

bool parseSpecFile(const QByteArray& bytes, SpecFile* out, QString* error);
bool readSpecFile(const QString& path, SpecFile* out, QString* error);
// Sweeps in an interferogram of `points`: two for the forward-backward modes (DD, SD), else one. Files with a diode
// laser's wavenumber (below 15000 cm-1): from the points themselves (a sweep is about 1.8645 x 2 x LWN / RES long, as
// Harry's), because it is not known whether that bench keeps the two directions apart.
int sweepCount(const SpecFile& f, qsizetype points);
// For the simulator and tests: writes the blocks in order (parameter values: int, double or QString).
QByteArray writeSpecFile(const SpecFile& f);

namespace specfile {
constexpr quint32 kSampleIfg = 0x0807, kSampleIfgParams = 0x0817, kBackgroundIfg = 0x080b,
                  kBackgroundIfgParams = 0x081b, kInstrument = 0x20, kInstrumentRef = 0x28, kAcquisition = 0x30,
                  kFt = 0x40, kOptics = 0x60, kSample = 0xa0, kSampleSc = 0x0407, kBackgroundSc = 0x040b,
                  kAbsorbance = 0x100f, kTransmittance = 0x140f;
}

}  // namespace ir
