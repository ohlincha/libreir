#pragma once
// Harry over Ethernet: plain HTTP/1.0 to the bench's own web server ("MicroWeb/1.0", 10.10.0.1:80),
// as the vendor software does it (protocols/harry.md; recorded 2026-12-01 with a mirrored switch port).
//
//   connect:  opuslinks.htm, cfg.htm?UTC=..&TIZ=..&DAL=0&IAM=.., msg.htm, opt_comp.htm, diag.htm,
//             cmd.htm?WRK=8&UNI=ITC%3d1
//   status:   stat.htm (an HTML table: MSTCO state SET/SCN/IDL..., SCAN, SRSC rest scans, DAFI result file,
//             pressures and vacuum states), polled every ~2.3 s by the vendor software
//   measure:  cmd.htm?WRK=1&... (the bench answers "Call stat.htm"), poll stat.htm until idle, then GET the result
//             file named in DAFI (w<N>.0: a spectrometer file with the interferogram); the spectrum is computed on the PC
//   stop:     cmd.htm?WRK=8&BRK=2 (the vendor software's Stop). BRK=1 (the vendor software's Abort; the bench's answer crashed the vendor software on Harry)
//             only on the operator's explicit Abort.
//   check signal (the vendor software 6.5): cmd.htm?WRK=3&... (one scan, a<N>.0) repeated; leaving it: cmd.htm?WRK=8&ABP=-1
//   vacuum:   cmd.htm?WRK=8&UNI=VAC%3d<n>: 1 evacuate bench, 2 vent bench, 4 evacuate sample room, 5 vent it
//
// Every request goes through harry::checkRequest (forms the vendor software was seen to send) right before it is sent.
#include "core/ft.h"
#include "core/specfile.h"
#include "core/spectrum.h"

#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QMutex>
#include <QJsonObject>
#include <QMap>
#include <atomic>
#include <functional>
#include <memory>

namespace ir {

class TrafficLog;

// The benches that speak this HTTP form. Harry: a vacuum bench (lists recorded 2026-12-01). Selene: a small purged bench
// with an IR microscope (Eos) on its right exit; its lists from the vendor's instrument files and a VM recording
// (2026-12-09), untested on the bench: one source, no vacuum, CHN picks the sample compartment or the microscope.
// Alfie: the teaching lab's small transmission bench (alfie.h), untested on the bench: one source, one detector,
// no aperture, no vacuum, a diode laser, a polystyrene film in its filter wheel.
enum class BenchModel { Harry, Selene, Alfie };

// ---- transport: one GET, one answer (the bench closes the connection: HTTP/1.0)
class HttpTransport {
public:
    virtual ~HttpTransport() = default;
    virtual bool get(const QString& pathAndQuery, QByteArray* body, QString* contentType, int timeoutMs, QString* error) = 0;
    virtual QString describe() const = 0;
    virtual bool isSimulated() const { return false; }
    void setLog(TrafficLog* log) { m_log = log; }
    void note(const QString& text);   // a line in the traffic log

protected:
    TrafficLog* m_log = nullptr;
};

class TcpHttpTransport : public HttpTransport {
public:
    explicit TcpHttpTransport(const QString& host, quint16 port = 80) : m_host(host), m_port(port) {}
    bool get(const QString& pathAndQuery, QByteArray* body, QString* contentType, int timeoutMs, QString* error) override;
    QString describe() const override { return QStringLiteral("%1:%2").arg(m_host).arg(m_port); }

private:
    QString m_host;
    quint16 m_port;
};

// ---- the scan settings LibreIR may send: every parameter of the vendor software's measure request (WRK=1), in the vendor software's order.
// Defaults: what the vendor software sent on Harry (2026-12-01). Codes are the bench's own (cfg.htm lists, read on connect);
// values are limited to those lists (as the vendor software's dropdowns) or to what the vendor software was seen to send.
struct ScanSettings {
    double resolution = 4;          // RES, cm-1: 4 and 2 seen
    int scans = 10;                 // NSS (SOT=0)
    double minutes = 0;             // > 0: measure for this many minutes (SOT=1&MIN=..., no NSS)
    int apertureUm = 8000;          // APT, um (sent as hex)
    double low = 400, high = 4000;  // the range LibreIR computes (cm-1); the vendor software's default 400-4000; not sent
    int source = 103;               // SRC: 103 MIR
    QString lowPass = "10.0";       // LPF, kHz (the cfg code)
    int highPass = 1;               // HPF: 1 on, 0 open
    int beamsplitter = 1;           // BMS: 1 KBr
    int detector = 0x4020;          // DTC: 0x4020 RT-DLaTGS
    QString velocity = "10.0";      // VEL, kHz (the cfg code)
    QString acquisition = "DD";     // AQM: DD, SD, DN
    double wantedHigh = 8000, wantedLow = 0;   // HFW, LFW, cm-1
    double phaseResolution = 32;    // PHR, cm-1
    int trigger = 0;                // SON: 0 off
    int preampSample = 3, preampBackground = 3;   // PGN: 3 Ref (each run its own, as the vendor software)
    int filter = 1;                 // OPF: 1 open
    int correlation = 0;            // CMA: 0 off
    int waitReady = 0;              // RDX: 0 (16 vacuum ready, 8 sample temperature, 2 detector cooled)
    int gainSample = -1, gainBackground = -1;     // GNS: -1 automatic (the vendor software's default), 1 (x1) ...
    int delayDevice = 0, delayMeasure = 0;        // DEL (the bench waits, status WAT), DLY (stored only), s
    int samplePosition = 0, backgroundPosition = 0;   // SNR: sample-changer positions (0 = the background position)
    int repeat = 1, repeatDelay = 0;              // REP (counts down n..1, one request each), DLR, s; samples only
    bool liveView = true;           // DDM=1 for samples: progress files during the run (the vendor software's default, 2026-12-08)
    // Sally only (experiment-file names GSG, GSW, PHZ): the gain switch (a higher gain away from the centre burst, over a
    // window of gainSwitchWidth points around it) and the phase correction ("ML" Mertz, the vendor default; "MLP" as in
    // Sally's own experiments: the same Mertz, the centre counted the other way)
    bool gainSwitch = false;
    int gainSwitchWidth = 1000;
    QString phaseCorrection = "ML";
    int channel = 1;                // CHN: Harry 1 (sample compartment); Selene 0 sample compartment, 1 microscope (right exit)

    QJsonObject toJson() const;
    static ScanSettings fromJson(const QJsonObject& o, const ScanSettings& base);
    // what a background must have been measured with for a sample to use it (all but the sample's own gain,
    // preamp, repeats and live view)
    QJsonObject backgroundKey() const;
    double estimateSeconds() const;   // one run (recorded: 8.41 s for 10 scans at 4 cm-1, 10 kHz)
};

// A list the bench offers for one parameter (cfg.htm "COMBO Cmds": code=name)
struct Choice {
    QString code, name;
};
using Choices = QMap<QString, QVector<Choice>>;

namespace harry {
using M = BenchModel;
bool checkRequest(const QString& pathAndQuery, QString* why, bool operatorAbort = false, M m = M::Harry);
// The WRK=1 request, parameters in the vendor software's order. sample: the sample's gain and preamp, and DDM=1 with the live view;
// repLeft: REP (the vendor software counts down n..1, one request per repeat).
QString measureRequest(const ScanSettings& s, bool sample = false, int repLeft = 1, int del = -1,
                       M m = M::Harry);   // del: DEL, -1 the device delay
// The vendor software 6.5's Check Signal: a WRK=3 loop with its own resolution, mode and range, the experiment's optics
QString checkSignalRequest(const ScanSettings& s);
// a WRK=1 or WRK=3 request back into settings (for the allowlist); false if it is not one of the vendor software's forms
bool parseMeasureRequest(const QString& pathAndQuery, ScanSettings* s, bool* sample, int* repLeft, bool* preview);
bool validate(const ScanSettings& s, QString* why, M m = M::Harry);   // every value within the lists / ranges below
// The single channel of a measurement file again, with other zero filling / apodization (LibreIR's own FT; nothing is
// sent): over [low, high] cm-1, as the driver computes it after a measurement.
bool singleChannelFromFile(const QByteArray& file, double low, double high, const FtOptions& ft, Spectrum* sc, QString* error);
QMap<QString, QString> parseStatus(const QByteArray& html, bool anyForm = false);   // stat.htm: ID -> value (anyForm: Alfie's page, quoted or not)
QString instrumentName(const QByteArray& linksPage);          // the model and serial number in the page title
QJsonObject parseDiagnostics(const QByteArray& html);   // /diag.htm: function -> OK / not OK
QJsonArray parseDiagnosticRows(const QByteArray& html); // /diag.htm: [{id, name, result, color}] in page order
QJsonArray parseMessages(const QByteArray& html, int max = 20);   // /msg.htm: [{id, text, color}] (the first max)
Choices parseChoices(const QByteArray& cfgHtml);        // cfg.htm: the COMBO lists
Choices choicesFrom(const QMap<QString, QString>& values);   // the same from ID -> text (alfie::values)
Choices allowedChoices(M m = M::Harry);   // the codes LibreIR may send: the bench's cfg lists, AQM and CMA only as sent
Choices offeredChoices(const Choices& bench, M m = M::Harry);   // what to offer: the bench's lists within the allowed ones
QJsonObject choicesToJson(const Choices& c);
QStringList resolutions(M m = M::Harry);                      // offered: 4, 2 (seen)
QList<int> apertures(M m = M::Harry);                         // the allowed aperture codes (um)
QByteArray simulatedConfigPage(M m = M::Harry);   // the simulator's cfg.htm: the lists only (no owner data)
ScanSettings defaults(M m);   // the vendor software's own defaults for the bench
// Selene's microscope (Eos) switches, sent as direct bench commands: "ir", "vis", "refl", "trans" (MOT56=1, 2, 4, 5);
// "panel" and "light" read the microscope's front panel and illumination (MSR56=4, 5). Empty: not one of them.
QString microscopeRequest(const QString& what);
// The administrator's direct command (as the vendor software's command line): one mnemonic with an optional value,
// e.g. "MSR56=4", sent as cmd.htm?WRK=8&UNI=MSR56%3d4. Empty: not a command of that form.
QString directRequest(const QString& command);
QString directCommandText(const QString& command);   // the command as sent (NAME or NAME=value), empty if not one
}  // namespace harry

struct BenchStatus {
    QString state;               // MSTCO: IDL idle, SET setting up, SCN scanning, SFW, BSY ...
    int scan = 0, restScans = 0;
    double restTime = 0;
    QString resultFile, intermediateFile;   // DAFI, IMDAFI
    QStringList resultFiles;     // Alfie: every DAFI (a file for each scan)
    int error = 0;               // NERR (a counter)
    double pressureBench = NAN, pressureSample = NAN;   // hPa (PRESIC, PRESSM)
    int vacuumBench = -1, vacuumSample = -1;            // STPRESIC/STPRESSM: 1 vented, 2 evacuated, +0x100 changing
    int flaps = -1;              // STFLAPS: 1 open (bench and sample room joined), 0 closed
    QJsonObject toJson() const;
};
QString vacuumText(int code);    // "vented", "evacuated", "venting…", "evacuating…"

class HarryDriver {
public:
    explicit HarryDriver(HttpTransport* io, BenchModel m = BenchModel::Harry) : m_io(io), m_model(m) {}
    bool connectBench(QJsonObject* identity, QString* error);
    bool status(BenchStatus* st, QString* error);
    using Progress = std::function<void(int done, int total, const BenchStatus&)>;
    using Live = std::function<void(const Spectrum& singleChannel, int scansSoFar)>;
    struct Run {
        bool sample = false;   // the sample's gain/preamp; DDM=1 with the live view
        int repLeft = 1;       // REP
        int del = -1;          // DEL for this run (repeats: the rest of the interval); -1 the device delay
        Live live;             // progress files (DDM=1), as single channels
        const std::atomic_bool* abort = nullptr;   // the operator's Abort: BRK=1, no result
        FtOptions ft;          // LibreIR's FT for the progress files and the result (never sent)
    };
    // One measurement (background or sample: the bench does the same; the vendor software keeps them apart). Returns the result
    // file's bytes (a spectrometer file) and the single channel computed from it. Stop: BRK=2, then the result of the scans
    // so far if the bench gives one (as the vendor software's Stop), else "stopped".
    bool measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                 QByteArray* specFile, Spectrum* singleChannel, QString* error);
    bool measure(const ScanSettings& s, const Progress& progress, const std::atomic_bool& stop, QByteArray* specFile,
                 Spectrum* singleChannel, QString* error) {
        return measure(s, Run(), progress, stop, specFile, singleChannel, error);
    }
    // Check Signal (the vendor software 6.5): one-scan previews (WRK=3) until stop (or `count` previews), each shown; then
    // WRK=8&ABP=-1 as the vendor software 6.5 sends when leaving it.
    using Preview = std::function<void(const Spectrum& singleChannel, double peakAmplitude, int peakPoint)>;
    bool checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count, QString* error);
    bool stopScan(QString* error);
    bool abortScan(QString* error);          // BRK=1: only on the operator's explicit Abort
    bool vacuum(int code, QString* error);   // 1, 2, 4, 5 (see above)
    bool microscope(const QString& what, QString* answer, QString* error);   // Selene: harry::microscopeRequest
    bool directCommand(const QString& command, QString* answer, QString* error);   // the administrator's command line
    Choices choices() const { return m_choices; }   // from cfg.htm on connect
    // health: the diagnostics and message pages (read on connect; checkHealth reads both again, as the bench's own
    // Refresh does). {diag: parseDiagnosticRows, messages: parseMessages, checked: ISO time}
    bool checkHealth(QString* error);
    QJsonObject healthReport() const;
    // Alfie: the pages read (name -> bytes), for a report when something is not as expected
    QMap<QString, QByteArray> pages() const { return m_pages; }
    bool hasFilm() const { return m_film; }        // Alfie: polystyrene in its filter list
    // Alfie: the scans of the last run as the bench gave them (name -> bytes), once
    QMap<QString, QByteArray> takeScans() { return std::exchange(m_scans, {}); }
    // Alfie: where runs that were not brought to rest are remembered, by model and serial number, also after the program
    // was closed (a line for each bench; "": only as long as this object lives)
    void setMemory(const QString& file) { m_memory = file; }
    QString takeNotice() { return std::exchange(m_notice, {}); }   // for the operator: what was put right, once
    void forgetPages() { m_pages.clear(); }   // once saved: a result among them belongs to who measured it

private:
    void keepHealth(const QByteArray& msg, const QByteArray& diag);
    bool readyAlfie(const Run& run, const std::atomic_bool& stop, BenchStatus* before, QString* error);
    bool connectAlfie(QJsonObject* identity, QString* error);
    bool measureRun(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                    QByteArray* specFile, Spectrum* singleChannel, QString* error);
    bool measureScans(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                      QByteArray* specFile, Spectrum* singleChannel, QString* error);   // Alfie
    // Alfie: one-sweep previews, as recorded; always left with the bench idle, its files fetched and the closing command
    bool checkScans(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count, QString* error);
    bool previewScan(const QString& request, const std::atomic_bool& stop, QByteArray* scan, SpecFile* settings, QString* name,
                     QString* error);
    bool clearPlaces(QString* error);   // files left from an earlier run
    // A run that may still go on, or have files on the bench: noted before its request, struck out only at rest
    enum Unfinished { None, Measuring, Checking };
    bool remember(Unfinished u);
    bool recover(QString* error);   // brings such a run to rest, before anything else
    bool sameBench(QString* error);   // after a failed request: still the bench that was connected?
    // All the cleaning up after a run shares one deadline; no request gets more time than is left of it
    struct Cleanup {
        Cleanup(HarryDriver* d, int ms) : driver(d), outer(d->m_deadline) { if (outer.isForever()) d->m_deadline.setRemainingTime(ms); }
        ~Cleanup() { driver->m_deadline = outer; }
        HarryDriver* driver;
        QDeadlineTimer outer;
    };
    QDeadlineTimer m_deadline{QDeadlineTimer::Forever};
    bool m_doubt = false, m_paused = false, m_otherBench = false;   // a request failed since the bench last said who it is; another one answered
    QElapsedTimer m_sinceAnswer;   // since the last answer
    Unfinished m_unfinished = None;
    QString m_memory, m_notice;
    bool settle(int stopAfterMs, bool unsure, bool keep, QString* error);
    void keepScans();
    void explainFailure(int errorsBefore, QString* error);   // Alfie: the bench's own pages after a failed run
    mutable QMutex m_healthMx;
    QJsonObject m_health;
    bool req(const QString& pq, QByteArray* body, QString* error, int timeoutMs = 8000, QString* type = nullptr);
    bool waitResult(const QString& before, QChar kind, int timeoutMs, BenchStatus* st, QString* error);
    HttpTransport* m_io;
    BenchModel m_model;
    Choices m_choices;
    std::atomic_bool m_film{false};
    QString m_heading;                    // Alfie: model and serial number at the connect (checked before every run)
    QMap<QString, QString> m_listed;      // Alfie: its configuration page (every request is held against it)
    bool m_registered = false;            // Alfie: this program has announced itself (before the first measurement)
    QMap<QString, QByteArray> m_scans;    // Alfie: the raw scans and the settings file of the last run
    QMap<QString, QByteArray> m_pages;    // Alfie: the bench's last pages, whole
};

// ---- the simulator: a bench that answers like the recorded one, with synthetic interferograms
// the simulators' test film (polystyrene-like), absorbance at w cm-1; shared by every simulated bench
double simFilmAbsorbance(double w);
void setSimFilm(const QString& name);
void setSimBlocked(bool on);   // instead of the film a card that lets nothing through
bool simBlocked();
void setSimThick(bool on);     // the film five times as thick
int simFilm();   // 0 polystyrene, 1 protein, 2 blocked, +3 thick (caches of simulated scans key on it)   // the simulators' test film: "protein"/"BSA", else polystyrene

class HarrySimulator {
public:
    explicit HarrySimulator(BenchModel m = BenchModel::Harry);
    QByteArray handle(const QString& pathAndQuery, QString* contentType, int* status);
    void setTimeScale(double s) { m_scale = s > 0 ? s : 1e-6; }
    void setSample(bool in) { m_sample = in; }
    void setSerial(const QString& s) { m_serial = s; }   // in its result files (tests)
    bool sampleIn() const { return m_sample; }
    // emulating for the vendor software: its sample runs ask for progress files (DDM=1), its backgrounds do not; the film follows that
    void setSampleFollowsDdm(bool on) { m_sampleFollowsDdm = on; }
    // simulated health: "none", "warning" (the source not OK), "error" (the bench not ready); read with diag.htm
    void setFault(const QString& f) { m_fault = f; }
    QString fault() const { return m_fault; }

private:
    double now() const { return m_clock.elapsed() / 1000.0 / m_scale; }
    QByteArray statPage();
    QByteArray resultFile(int n);
    void keepFile(int n, const ScanSettings& s, int kind);
    void advanceVacuum();
    QElapsedTimer m_clock;
    BenchModel m_model;
    int m_scopePanel = 0x05;   // Selene's microscope: IR (bit 0) and reflection (bit 2) set; the real bits are not known yet
    double m_scale = 1;
    QString m_serial = QStringLiteral("SIM");
    std::atomic_bool m_sample{false};   // the film may be moved from the GUI thread during a run
    bool m_sampleFollowsDdm = false;
    // measurement
    bool m_measuring = false;
    bool m_preview = false;    // WRK=3 (the vendor software's live preview): the result is a<N>.0
    bool m_progress = false;   // DDM=1: progress files d<N>.0 about every 2 scans
    double m_measStart = 0, m_measDur = 0, m_setup = 0.5, m_scanTime = 0.841;
    ScanSettings m_meas;
    int m_fileNo = 3860269, m_previewNo = 3456;
    int m_lastProgressScan = 0;
    QString m_result, m_progressFile;
    QMap<int, ScanSettings> m_files;   // result number -> settings used
    QMap<int, QString> m_fileQuery;    // result number -> the request's parameters (mirrored into the file)
    QMap<int, int> m_fileKind;         // 0 result (w), 1 preview (a), 2 progress (d)
    QMap<int, int> m_fileDone;         // progress files: scans done so far
    QString m_measQuery;
    QMap<int, bool> m_fileSample;
    QMap<int, int> m_previewFiles;     // a<N>.0 -> the w-style number its contents are kept under
    // vacuum: target state and when it was asked for
    int m_vacBench = 2, m_vacSample = 2;
    double m_vacChange = -1;
    int m_vacFromB = 2, m_vacFromS = 2;
    int m_errFlag = 336;
    QString m_fault = QStringLiteral("none");
    // Alfie: its files (number -1: the settings), the unfetched ones in order, and the last interferogram computed
    struct SimScan { int number = -1; bool sample = false; QString query; double resolution = 4; };
    void advanceScans();
    void endScans(bool withSettings);
    QByteArray scanFile(const QString& name);
    QMap<QString, SimScan> m_scanFiles;
    QStringList m_listedScans;
    int m_scansDone = 0;
    double m_scanDue = 0;
    QVector<float> m_wave;
    QString m_waveKey;
    QStringList m_refused;   // Alfie: parameters it did not know (its message page lists them)
};

class SimHttpTransport : public HttpTransport {
public:
    explicit SimHttpTransport(std::shared_ptr<HarrySimulator> sim) : m_sim(std::move(sim)) {}
    bool get(const QString& pathAndQuery, QByteArray* body, QString* contentType, int timeoutMs, QString* error) override;
    QString describe() const override { return QStringLiteral("simulated bench"); }
    bool isSimulated() const override { return true; }
    HarrySimulator* simulator() { return m_sim.get(); }

private:
    std::shared_ptr<HarrySimulator> m_sim;
};

}  // namespace ir
