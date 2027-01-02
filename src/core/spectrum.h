#pragma once
// An IR spectrum: wavenumber axis (cm-1, highest first as the vendor software stores it) and one ordinate, plus metadata.
#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace ir {

struct FtOptions;   // ft.h

inline const QString kSingleChannel = QStringLiteral("SC");   // the FT of one interferogram (sample or background)
inline const QString kAbs = QStringLiteral("A");              // -log10(sample / background)
inline const QString kPercentT = QStringLiteral("%T");        // 100 * sample / background
// a normalised or derivative spectrum read from a file LibreIR saved: shown as it is (meta y_label, processing),
// never converted between A and %T nor processed again
inline const QString kProcessed = QStringLiteral("processed");

struct Spectrum {
    QVector<double> x;   // cm-1
    QVector<double> y;
    QString ordinate = kAbs;
    QString title;
    QDateTime time;
    QJsonObject meta;
    QVector<float> detector;   // a Check signal curve: its interferogram as measured, in ADC counts, one value per point

    bool isEmpty() const { return x.isEmpty(); }
    int size() const { return int(x.size()); }
    QJsonObject toJson(bool withPoints = true) const;
};

// sample / background on the same axis: A = -log10(S/B) (block 0x100f), or %T = 100 S/B.
QVector<QPair<double, double>> cutBands(const Spectrum& s);   // where a too thick sample cut its bands (cm-1, low to high)
QString phaseHint(const Spectrum& result);   // a hint to try Mertz when a magnitude-corrected band is near 0 %T (empty: none)
QString measurementNotes(const QJsonObject& meta);   // stopped early, background, too thick, the bench's note: "" when as asked
bool ratio(const Spectrum& sample, const Spectrum& background, const QString& ordinate, Spectrum* out, QString* error);

bool writeCsv(const Spectrum& s, const QString& path, QString* error);
bool writeJcamp(const Spectrum& s, const QString& path, QString* error);
QByteArray toCsv(const Spectrum& s);
QByteArray toJcamp(const Spectrum& s);
bool readCsv(const QString& path, Spectrum* out, QString* error);   // the first spectrum of readCsvSpectra
// Every data column its own spectrum (named from its heading when there are several); deviations and errors (SD, std,
// error, uncertainty, ±) and columns without numbers left out, said in *notes. LibreIR's own CSV comes back with its
// title, time and every setting it wrote; its comparison files with each spectrum on its own axis.
// A heading's quantity comes from its unit ("%T", "Film (%T)", "film A", "Temperature (K)"); a column without one is read
// in the first column's quantity only when that came from its heading and the values fit; other quantities (a
// temperature, a second wavelength column) and such columns come back in *listed ("name"), said in *notes.
bool readCsvSpectra(const QString& path, QVector<Spectrum>* out, QStringList* notes, QString* error, QStringList* listed = nullptr);
// a CSV cell: quoted when it holds a separator, a quote or a line break
QString csvField(const QString& v);

// A file as the window, the CLI and --remote open it: a CSV's spectra overlaid in one quantity, `into` (the window's
// ordinate, A or %T) when given, else the first one's (%T and A converted, A = 2 - log10 %T, %T <= 0 left out and
// counted; a spectrum with no point left is listed); other quantities listed, not shown. The one conversion: what
// comes back is what the window shows and saves.
struct OpenedSpectra {
    QVector<Spectrum> shown;   // the first is the file's main spectrum; meta["file_name"] set on each
    QStringList listed;        // "name (quantity)": in the file, not shown
    QStringList notes;         // what was left out, converted, listed
    QString message;           // "Opened 3 spectra from mix.csv." (empty for a file with one spectrum)
    QString text() const;      // the message and the notes, as the window shows them
};
bool openSpectra(const QString& path, OpenedSpectra* out, QString* error, const FtOptions* ft = nullptr, const QString& into = QString());
// "title (file name)" when the file's name is not the title already, so that repeats of one sample differ
QString displayName(const Spectrum& s);
// A spectrometer file: its absorbance if the vendor software computed one, else the spectrum LibreIR computes from its interferogram.
// ft: zero filling and apodization when the spectrum is computed from the interferogram (default: the defaults).
bool readSpecFileSpectrum(const QString& path, Spectrum* out, QString* error, const FtOptions* ft = nullptr);
// the same from the file's bytes (path: its name, for the title and messages)
bool specFileSpectrum(const QByteArray& bytes, const QString& path, Spectrum* out, QString* error, const FtOptions* ft = nullptr);
// JCAMP-DX (4.24/5): XYPOINTS, PEAK TABLE, or XYDATA=(X++(Y..Y)) plain or compressed (SQZ, DIF, DUP), as the vendor software exports.
bool readJcamp(const QString& path, Spectrum* out, QString* error);
bool parseJcamp(const QByteArray& text, Spectrum* out, QString* error);
// meta["measured_on"], when the file itself, the sidecar next to a bench's own file, or the simulator's serial number says so
void readOrigin(const QString& path, Spectrum* s);
bool readSpectrumFile(const QString& path, Spectrum* out, QString* error,
                      const FtOptions* ft = nullptr);   // spectrometer, JCAMP-DX or CSV (by content)
bool saveSpectrumFile(const Spectrum& s, const QString& path, QString* error);   // .jdx/.dx: JCAMP-DX, else CSV

// The band maximum within [lo, hi] cm-1 (for A: the strongest band), NaN if none.
bool strongestBand(const Spectrum& s, double* x, double* y, double lo = 0, double hi = 1e9);
double valueAt(const Spectrum& s, double wavenumber);   // linear interpolation, NaN outside

}  // namespace ir
