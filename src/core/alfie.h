#pragma once
// The teaching lab's small transmission bench: the same web server form as Harry (harry.h), other lists. What is seen,
// inferred and unknown: protocols/alfie.md. Built from the bench's own pages and from files its original software
// had saved, and a recording (2026-12-23). Its scans: alfiescan.h.
//
// Key and name are these two constants (menu, simulator, messages,
// help, settings, host prefix); by hand only: README.md, AGENTS.md, protocols/alfie.md and the file names.
#include "core/harry.h"

#include <QJsonObject>
#include <QStringList>

namespace ir::alfie {

inline const QString kKey = QStringLiteral("alfie");
inline const QString kName = QStringLiteral("Alfie");

Choices choices();            // the codes LibreIR may send (all of them in the bench's own lists, or 0 for "off")
QStringList resolutions();    // cm-1, within the bench's 2 to 256
ScanSettings defaults();      // the bench's own transmission method: 4 cm-1, 16 + 16 scans, 4000 to 700 cm-1
bool validate(const ScanSettings& s, QString* why);
// what the bench does not have back to the defaults (aperture, low-pass, gain, ...), and its own code for the velocity
void fit(ScanSettings* s);
QStringList unusedSettings();   // not taken by the bench, or with one possible value only: not shown

// The measure request: Harry's, without the parameters this bench does not list (AMD, LPF, APT, PHR, LCL, LCH, GNS,
// DDM, DLR) and TSR, with ITC=2, COR=0 and twice the scans in NSS: as recorded from the original software (2026-12-23)
QString measureRequest(const ScanSettings& s, bool sample, int repLeft, int del);
// Check signal, as recorded: one short sweep (WRK=3), the optics as set. laser: the bench's stored calibration (cm-1), 10 above
// the highest wavenumber asked for. Repeated; at the end checkSignalEnd().
QString checkSignalRequest(const ScanSettings& s, double laser);
QString checkSignalEnd();
constexpr double kCheckResolution = 10.452157;   // cm-1
// Before the first measurement of a connection: clock, time zone and this program's name, as at the start of Harry's
QString registerRequest(qint64 utc, int offset);
bool checkRequest(const QString& pathAndQuery, QString* why, bool operatorAbort);

// the page heading "<model> <serial> - <page>"; false when it is not this kind of bench
bool identity(const QByteArray& linksPage, QString* model, QString* serial);
QMap<QString, QString> values(const QByteArray& page);   // every cell with an ID: ID -> text
// cfg.htm: is this the bench LibreIR knows (every parameter it sends is listed, its fixed codes are offered)?
bool knownBench(const QByteArray& cfgPage, QString* why);
// a measure request against what the connected bench itself lists (values(cfg.htm)): every name, and every code of a list
// (0 is "off" where the list has bits only; CMA and RDX are sums of listed bits)
bool fitsLists(const QString& pathAndQuery, const QMap<QString, QString>& listed, QString* why);
QStringList resultNames(const QByteArray& statPage);   // every file the status page lists, oldest first
bool resultName(const QString& name);   // a plain file name, as named by the status page

// one of the bench's messages in plain words
struct Message {
    int code;
    const char* part;      // health part: source, laser, ready
    const char* text;      // what the bench reports
    const char* spectra;   // what it means for the spectra
    const char* advice;
};
const Message* message(int code);   // nullptr: not known

// ---- the simulator
// fault: none, warning (the three warnings), error; bad: messages about refused parameters
QByteArray simPage(const QString& name, const QString& body);
QByteArray simStaticPage(const QString& path, const QString& fault, const QStringList& refused);   // empty: no such page
QStringList notListed(const QString& query);   // parameters of a request that the bench does not list
constexpr double kSimLaser = 11615.0;          // cm-1
double simScaleError(const QString& fault);    // relative error of the simulated wavenumber scale
double builtInFilm(double w, int filter);      // absorbance of the built-in films (OPF 1, 2) at w cm-1

}  // namespace ir::alfie
