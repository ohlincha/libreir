#pragma once
// One LibreIR session: the connection to a bench (or the simulator), the scan settings, the background, the last
// sample, autosave and the day log. The GUI, the command line and the local API (agents) all drive it through
// handle() with the same JSON, so an agent sees exactly what the operator sees.
//
// Instrument work runs on a worker thread (one job at a time); the status is polled while idle, as the vendor software does.
#include "core/baseline.h"
#include "core/processing.h"
#include "core/spectrum.h"
#include "core/trafficlog.h"
#include "core/bench.h"
#include "core/harry.h"
#include "core/mclstage.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QMutex>
#include <QRecursiveMutex>
#include <QObject>
#include <atomic>
#include <functional>
#include <memory>

class QThread;
class QTimer;

namespace ir {

class BenchLock;

class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(const QString& dataRoot = {}, QObject* parent = nullptr);
    ~Session() override;

    QJsonObject handle(const QJsonObject& request);
    void setGuard(std::function<QString(const QJsonObject&)> f) { m_guard = std::move(f); }   // why a request is refused ("": it is not)
    bool simulated() const { return state()["simulated"].toBool(); }
    bool stageIsReal();                                  // a stage is connected and it is not the simulated one
    static QJsonObject commandHelp();
    // vacuumNote: a sample measured at a different sample-compartment state than its background ("" when they match)
    QString vacuumNote() const;
    bool sampleVented() const;
    QJsonObject state() const;
    bool isActive() const { return m_busy; }
    bool isConnected() const;
    TrafficLog* log() { return &m_log; }
    Spectrum shown() const;          // what the plot shows: the sample (baseline-corrected and processed if chosen), or a single channel
    Spectrum shownRaw() const;       // the same without baseline correction
    Spectrum shownBaseline() const;  // the baseline under shownRaw(), empty if none
    Baseline baseline() const;
    Processing processing() const;
    QVector<Peak> shownPeaks() const;   // the peaks picked on shown() (Processing::peaks), by decreasing wavenumber
    // shown() and its peaks from one snapshot (picked: whether peaks were searched for on it)
    Spectrum shownProcessed(QVector<Peak>* peaks = nullptr, bool* picked = nullptr) const;
    // Compare: spectra side by side, each in the chosen ordinate (A or %T) with the baseline and processing applied, offset if asked
    // with: other processing settings than the current ones
    // stacked=false: without the display offset (peak lists: the heights as they are)
    QVector<Spectrum> compared(QVector<QVector<Peak>>* peaks = nullptr, const Processing* with = nullptr,
                               bool stacked = true) const;
    bool compareOffset() const { return m_cmpOffset; }
    double compareStep() const { return m_cmpStep; }    // the offset between spectra (ordinate units; 0: automatic)
    int compareAngle() const { return m_cmpAngle; }     // degrees: each spectrum also shifted sideways (drawn so)
    double compareStepUsed() const { return m_cmpStepUsed; }   // the offset compared() last applied (0: none)
    Spectrum background() const;
    Spectrum resultBackground() const;   // the background the result was made with
    Spectrum sampleBackground() const;   // the background to show with the sample channel (its own, if it is not of this bench)
    Spectrum sampleChannel() const;
    Spectrum result() const;   // the last sample's result (A or %T), as measured
    Spectrum checkCurve() const { QMutexLocker l(&m_mutex); return m_check; }
    QVector<QPair<QDateTime, double>> checkCourse() const { QMutexLocker l(&m_mutex); return m_checkCourse; }
    void setSimTimeScale(double s) { m_simScale = s; }
    void setPollInterval(int ms) { m_pollMs = ms; }
    bool waitIdle(int timeoutMs);
    QString dataRoot() const { return m_root; }
    void setDataRoot(const QString& dir) { if (!dir.isEmpty()) m_root = dir; }
    QString folder() const;          // <root>/<user>/<yyyy-mm-dd> (files from before 0.4.0: <root>/<date>/<operator>)
    QString operatorName() const { return m_operator; }
    void setOperator(const QString& n);
    // Who is signed in (the program's log-in): files in <root>/<slug>/<date>, methods in <root>/<slug>/methods.
    // admin: bench vent/evacuate and lab methods are allowed (also for agents using this session).
    void setUser(const QString& name, const QString& slug, bool admin);
    void clearUser();
    void setRequireUser(bool on) { m_requireUser = on; }   // measuring and vacuum need a signed-in user
    bool isAdmin() const { return m_admin; }
    // Settings only the administrator changes while a user is signed in (refused by set; a lab method applies them).
    static const QStringList& adminSettings();
    bool restricted() const { return (m_requireUser || !m_userSlug.isEmpty()) && !m_admin; }
    QString userSlug() const;
    QString userFolder() const { return m_root + "/" + userSlug(); }
    QString methodsDir() const { return userFolder() + "/methods"; }
    QString labMethodsDir() const { return m_root + "/methods"; }
    void resetForNextUser();   // forget the background, results, comparison, baseline and processing (not the connection)
    // "Current settings" back to the defaults, the administrator's settings included (at every sign-in and sign-out);
    // they go to the bench with the next measurement, as always
    void loadDefaults();
    QString sampleName() const { return m_sampleName; }
    // Sally: the folder of the owner's copy of the vendor software (board program, firmware, the bench's lists)
    void setSallyFiles(const QString& dir) { m_sallyFiles = dir; }
    QString sallyFiles() const { return m_sallyFiles; }
    void setSampleName(const QString& n) { m_sampleName = n; }
    // At the start of the window: which bench answers at host (Harry's address), from ONE read of its first page, as the
    // connect's own check does; nothing else is sent, and nothing is connected. Asynchronous (on the worker thread, before
    // any connect asked for later); the answer comes with probed() and in state()["startup_probe"]. Skipped while another
    // LibreIR on this computer holds the bench's lock, and while this one is connected or busy. False: not asked.
    bool startProbe(const QString& host, int timeoutMs = 1500);

signals:
    // the start-up probe's answer: "harry" or "alfie" (alfie::kKey); "" when nothing answered as either, or it was skipped
    void probed(const QString& bench);
    void stateChanged();
    void spectrumChanged();
    // a file was opened (from the window or from outside): what the window says, and whether its spectra went to Compare
    void fileOpened(const QString& text, bool toCompare);
    void jobFinished(const QString& job, bool ok, const QString& error);
    void idle();
    // for the usage log: measurement, vacuum, vacuum_state, check_signal, error, aborted, connect, disconnect, method
    void event(const QJsonObject& e);

private:
    QJsonObject cmdConnect(const QJsonObject& r);
    QJsonObject cmdMeasure(const QJsonObject& r, bool background);
    ScanSettings keptSettings(const QJsonObject& o) const;
    QJsonObject cmdStoppedBackground(const QJsonObject& r);
    QJsonObject cmdFilmCheck();
    void savePages(Bench& bench, QString* error);
    void saveScans(Bench& bench, Spectrum* sc);
    QJsonObject cmdVacuum(const QJsonObject& r);
    QJsonObject cmdMicroscope(const QJsonObject& r);
    QJsonObject cmdDirect(const QJsonObject& r);
    void clearDirect();   // the command history goes with the administrator, the user and the connection
    QJsonObject cmdStage(const QJsonObject& r);
    QJsonObject stageState(bool read);
    QJsonObject cmdAbort(const QJsonObject& r);
    QJsonObject cmdCheckSignal(const QJsonObject& r);
    QJsonObject cmdSet(const QJsonObject& r, bool adminValues = false);   // adminValues: a lab method's
    QJsonObject cmdOpen(const QJsonObject& r);
    QJsonObject cmdSave(const QJsonObject& r);
    QJsonObject cmdBaseline(const QJsonObject& r);
    QJsonObject cmdProcess(const QJsonObject& r);
    static QJsonArray peaksJson(const QVector<Peak>& peaks);
    Spectrum shownRawLocked() const;   // with m_mutex held
    QJsonObject cmdCompare(const QJsonObject& r);
    QJsonObject cmdAdmin(const QJsonObject& r);
    QJsonObject cmdMethod(const QJsonObject& r, const QString& cmd);
    void noteVacuum();
    void startJob(const QString& job, std::function<bool(QString*)> work);
    void pollStatus();
    bool save(const QString& kind, const QString& name, const QByteArray& specFile, const Spectrum& sc,
              const Spectrum& result, QJsonObject* row, QString* error);
    QString nextName(const QString& name) const;

    mutable QMutex m_mutex;
    TrafficLog m_log;
    QThread* m_worker = nullptr;
    QObject* m_workerObj = nullptr;
    QTimer* m_pollTimer = nullptr;
    std::unique_ptr<Bench> m_driver;   // Harry or Sally (or a simulator of either)
    std::unique_ptr<BenchLock> m_benchLock;   // held while connected to a real bench: one LibreIR per bench on this computer
    QString m_benchLockKey;
    QString m_sallyFiles;              // the folder with the owner's board files for Sally
    QString m_settingsKind = QStringLiteral("harry");   // the kind of bench m_settings' codes are for
    std::atomic_bool m_busy{false}, m_stop{false}, m_abort{false};
    bool m_connected = false;
    QString m_simFault = QStringLiteral("none");   // the simulator's fault (none, warning, error)
    QString m_host, m_job, m_lastJob, m_lastError;
    bool m_lastOk = true;
    QJsonObject m_identity;
    bool adoptBench(const Bench& bench, const QJsonObject& identity);   // under m_mutex: drops a background from another one (true: another bench than before)
    QString m_benchSeen;                    // the bench last connected: kind, model, serial number, simulated or not
    QString m_benchLabel;                   // the same for the operator: "Harry, serial number 356", "the simulator (Harry)"
    QString m_bgFromKey;                    // m_bgFrom's m_benchSeen
    QString m_fileSerial;                   // the serial number in this bench's result files (the first one seen)
    bool m_sampleElsewhere = false;         // the sample shown was measured on another bench than the connected one
    Spectrum m_stoppedBg;                   // a background stopped early, until it is used or left
    QByteArray m_stoppedBgFile;
    double m_stoppedBgLow = 0, m_stoppedBgHigh = 0;
    QJsonObject m_lastStopped;              // the last job, when it stopped early: name, text, in_use
    std::atomic_bool m_ask{false};          // the window asks about it
    QString m_bgFrom;                       // where a background dropped with its bench came from (until a new one)
    std::atomic_bool m_wrongBench{false};   // after a lost link another bench answered: nothing is sent to it
    QJsonObject m_filmCheck;   // the last check with the built-in polystyrene (this connection)
    std::unique_ptr<mcl::Stage> m_stage;   // the microscope stage (its own serial port; independent of the bench)
    QRecursiveMutex m_stageMutex;
    int m_directSeq = 0, m_directCount = 0;   // seq: changes when administrator mode or the user changes
    QJsonArray m_direct;   // the administrator's direct commands this connection: {time, command, answer | error}, newest last
    QJsonObject m_scope;   // the microscope as last set or read: view ir|vis, mode refl|trans, panel bits
    BenchStatus m_status;
    double m_statusTime = 0;
    int m_done = 0, m_total = 0, m_run = 0, m_runs = 0;
    QVector<QPair<QDateTime, double>> m_checkCourse;   // the peak height over the last minute
    QString m_shownBeforeCheck, m_simBeam = QStringLiteral("auto");
    Spectrum m_check;          // the last Check Signal preview (single channel)
    double m_checkPeak = 0;
    int m_checkPoint = 0, m_checkCount = 0;
    Choices m_choices = harry::allowedChoices();   // offered: the bench's lists within the allowed ones
    ScanSettings m_settings;
    Spectrum m_background, m_sampleSc, m_result;
    QString m_ordinate = kAbs;   // A or %T for samples
    QString m_shownKind;         // "sample", "background", "file"
    Spectrum m_file;
    Baseline m_baseline;
    Processing m_processing;
    QVector<Spectrum> m_cmp;   // as opened or measured (raw)
    bool m_cmpOffset = false;
    double m_cmpStep = 0;   // 0: automatic (0.6 of the range)
    int m_cmpAngle = 0;
    mutable std::atomic<double> m_cmpStepUsed{0};
    QString m_root, m_operator = "Guest", m_sampleName = "sample";
    // LibreIR's own FT (zero filling, apodization; never sent to the bench) and the measurement files it is applied to
    // again when they change: the last background and sample (Harry, Selene), and the spectrometer file opened
    // (each kept with its spectrum, only after the measurement succeeded; the result keeps its own background, which may
    // be older than the last one measured)
    FtOptions m_ft;
    QByteArray m_bgFile, m_sampleFile, m_resultBgFile;
    double m_bgLow = 400, m_bgHigh = 4000, m_sampleLow = 400, m_sampleHigh = 4000, m_resultBgLow = 400, m_resultBgHigh = 4000;
    Spectrum m_resultBg;   // the background the result was computed with
    QByteArray m_fileBytes;   // the spectrometer file opened, as read then
    QString m_filePath;
    quint64 m_measured = 0;   // counts kept measurements (applyFt keeps nothing if one finished meanwhile)
    void clearKept();         // m_mutex held
    // recompute what was measured or opened (m_mutex not held); ord: the ordinate of the result
    bool applyFt(const FtOptions& ft, const QString& ord, QString* error);
    QString m_userSlug, m_vacSeen;
    bool m_admin = false, m_requireUser = false;
    bool m_keepRaw = true;   // the raw scans of every run in the day's folder (Alfie); under m_mutex
    QJsonObject m_startupProbe{{"result", "not asked"}};   // what startProbe() found; under m_mutex
    QJsonObject m_method;   // the method loaded last: name, path, settings
    double m_simScale = 1;
    std::atomic_bool m_simFilmByHand{false};   // "sim sample=" used: the film no longer follows background/sample
    int m_pollMs = 2500;
    // idle status polling: at most one request queued; after failures, wait longer (2.5 s doubling to 40 s) and
    // register again (cfg.htm) once the bench answers, as the vendor software does on connect
    std::atomic_bool m_pollPending{false};
    std::atomic_int m_pollFails{0}, m_pollSkip{0};
    std::function<QString(const QJsonObject&)> m_guard;
};

}  // namespace ir
