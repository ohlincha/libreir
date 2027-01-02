#include "core/session.h"
#include "core/benchlock.h"
#include "core/alfiescan.h"
#include "core/health.h"
#include "core/filmcheck.h"

#include "core/experiment.h"
#include "core/methods.h"
#include "core/users.h"

#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QElapsedTimer>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace ir {

static QJsonObject ok(QJsonObject o = {}) {
    o["ok"] = true;
    return o;
}
static QJsonObject err(const QString& m) { return {{"ok", false}, {"error", m}}; }
static const QString kWrongBench = QStringLiteral("another spectrometer answers at this address: disconnect and connect again");
static double nowEpoch() { return QDateTime::currentMSecsSinceEpoch() / 1000.0; }

static QString safeName(QString n) {
    n = n.trimmed();
    n.replace(QRegularExpression("[\\\\/:*?\"<>|]+"), "-").replace(QRegularExpression("\\s+"), "_");
    return n.isEmpty() ? QStringLiteral("sample") : n;
}

Session::Session(const QString& dataRoot, QObject* parent) : QObject(parent) {
    m_root = dataRoot.isEmpty() ? QDir::homePath() + "/LibreIR" : dataRoot;
    m_worker = new QThread(this);
    m_workerObj = new QObject;
    m_workerObj->moveToThread(m_worker);
    connect(m_worker, &QThread::finished, m_workerObj, &QObject::deleteLater);
    m_worker->start();
    m_pollTimer = new QTimer(this);
    connect(m_pollTimer, &QTimer::timeout, this, [this] {
        if (m_busy || !isConnected() || m_pollPending) return;   // never a queue of polls (a backlog after link loss)
        if (m_pollSkip > 0) {
            --m_pollSkip;
            return;
        }
        m_pollPending = true;
        QMetaObject::invokeMethod(m_workerObj, [this] { pollStatus(); m_pollPending = false; });
    });
}

Session::~Session() {
    m_stop = true;
    m_worker->quit();
    m_worker->wait();   // always: it uses what is destroyed next. A run is stopped and cleaned up, which has its own deadline
}

bool Session::isConnected() const {
    QMutexLocker l(&m_mutex);
    return m_connected;
}

QString Session::userSlug() const {
    if (!m_userSlug.isEmpty()) return m_userSlug;
    const QString s = slugify(m_operator);
    return s.isEmpty() ? QStringLiteral("guest") : s;
}

QString Session::folder() const { return userFolder() + "/" + QDate::currentDate().toString("yyyy-MM-dd"); }

void Session::setOperator(const QString& n) {
    m_operator = n.trimmed().isEmpty() ? QStringLiteral("Guest") : n.trimmed();
    emit stateChanged();
}

void Session::setUser(const QString& name, const QString& slug, bool admin) {
    m_operator = name;
    m_userSlug = slug;
    m_admin = admin;
    clearDirect();
    emit stateChanged();
}

void Session::clearUser() {
    m_userSlug.clear();
    m_operator = "Guest";
    m_admin = false;
    clearDirect();
    emit stateChanged();
}

void Session::loadDefaults() {
    {
        QMutexLocker l(&m_mutex);
        m_settings = m_driver ? m_driver->defaults() : ScanSettings();
        m_method = {};
    }
    FtOptions ft;
    QString ord;
    {
        QMutexLocker l(&m_mutex);
        ft = m_ft;
        ord = m_ordinate;
    }
    if (ft != FtOptions()) {
        QString e;
        if (m_busy || !applyFt(FtOptions(), ord, &e)) {   // not computed again: kept as they are, but not offered again
            QMutexLocker l(&m_mutex);
            clearKept();
            m_ft = FtOptions();
        }
    }
    emit stateChanged();
}

void Session::resetForNextUser() {
    {
        QMutexLocker l(&m_mutex);
        m_background = m_stoppedBg = m_sampleSc = m_result = m_file = m_check = Spectrum();
        m_stoppedBgFile.clear();
        m_bgFrom.clear();
        m_filmCheck = {};
        clearKept();
        m_resultBg = Spectrum();
        m_cmp.clear();
        m_baseline = Baseline();
        m_processing = Processing();
        m_shownKind.clear();
        m_checkCount = 0;
        m_checkPeak = 0;
        m_method = {};
    }
    m_sampleName = "sample";
    emit spectrumChanged();
    emit stateChanged();
}

void Session::clearKept() {
    m_bgFile.clear();
    m_sampleFile.clear();
    m_resultBgFile.clear();
    m_fileBytes.clear();
    m_filePath.clear();
}

// A and %T into each other; anything else (single channel, processed) as it is
static Spectrum toOrdinate(Spectrum s, const QString& ord) {
    if (s.ordinate == ord || (s.ordinate != kAbs && s.ordinate != kPercentT)) return s;
    for (double& y : s.y) y = ord == kPercentT ? 100.0 * std::pow(10.0, -y) : (y > 0 ? -std::log10(y / 100.0) : NAN);
    s.ordinate = ord;
    s.meta.remove("y_label");   // a label read from a file ("A · smoothed") no longer fits
    return s;
}

Spectrum Session::shownRawLocked() const {
    if (m_shownKind == "file") return toOrdinate(m_file, m_ordinate);   // as in Compare: in the chosen ordinate
    if (m_shownKind == "check") return m_check;
    if (m_shownKind == "background") return m_background;
    return m_result;
}
Spectrum Session::shownRaw() const {
    QMutexLocker l(&m_mutex);
    return shownRawLocked();
}
Spectrum Session::shownProcessed(QVector<Peak>* peaks, bool* picked) const {
    Spectrum raw;
    Baseline b;
    Processing p;
    {   // one snapshot: the curve and its peaks always belong together
        QMutexLocker l(&m_mutex);
        raw = shownRawLocked();
        b = m_baseline;
        p = m_processing;
    }
    return process(correctBaseline(raw, b), p, peaks, picked);
}
Spectrum Session::shown() const { return shownProcessed(); }
QVector<Peak> Session::shownPeaks() const {
    QVector<Peak> pk;
    shownProcessed(&pk);
    return pk;
}
Processing Session::processing() const {
    QMutexLocker l(&m_mutex);
    return m_processing;
}
Spectrum Session::shownBaseline() const {
    Spectrum curve;
    correctBaseline(shownRaw(), baseline(), &curve);
    return curve;
}
Baseline Session::baseline() const {
    QMutexLocker l(&m_mutex);
    return m_baseline;
}
Spectrum Session::background() const {
    QMutexLocker l(&m_mutex);
    return m_background;
}
Spectrum Session::result() const {
    QMutexLocker l(&m_mutex);
    return m_result;
}
Spectrum Session::resultBackground() const {
    QMutexLocker l(&m_mutex);
    return m_resultBg;
}
Spectrum Session::sampleBackground() const {
    QMutexLocker l(&m_mutex);
    // (the check with the built-in polystyrene has a background of its own, and so has a sample from another bench)
    return !m_sampleSc.isEmpty() && (m_sampleElsewhere || m_sampleSc.meta.contains("film_check")) ? m_resultBg : m_background;
}
Spectrum Session::sampleChannel() const {
    QMutexLocker l(&m_mutex);
    return m_sampleSc;
}

QJsonObject Session::commandHelp() {
    return {
        {"state", "everything: connection, bench status (vacuum, pressures), settings, background, last result; "
                   "startup_probe: the bench found at the window's start (result found|nothing|skipped|asking|not asked, bench, model)"},
        {"connect", "host=10.10.0.1 | sim [time_scale=]  (a job)"},
        {"disconnect", ""},
        {"set", "zero_filling=1|2|4|8 apodization=bh3|bh4|happ-genzel|triangular|nb-weak|nb-medium|nb-strong|boxcar "
                "phase=magnitude|mertz (double-sided sweeps) (LibreIR's own calculation, "
                "state.calculation; the last background and sample and an opened spectrometer file are computed again; "
                "never sent to the bench); resolution=4|2 scans=1..1000 | minutes=0.1..600 (0: scans) aperture_mm=0.25..8 (aperture_um) low=400 "
                "high=4000 ordinate=A|%T; advanced (codes as listed in state.capabilities.choices): source filter "
                "detector beamsplitter velocity gain_sample gain_background preamp_sample preamp_background high_pass "
                "low_pass wanted_high wanted_low phase_resolution=16|32 delay_device delay_measure wait_ready trigger "
                "acquisition=DD|SD|DN correlation sample_position background_position (sample changer, choices.SNR) repeat=1..100 repeat_delay live_view=true|false; raw_scans=true|false (Alfie: the scans as the bench gave them, 300 at most, "
                "in raw-scans-<time> of the day's folder; default true)"},
        {"background", "[name=background] [use_stopped=true]: measure the background (empty beam), autosaved (a job). Stopped early it is "
                       "kept as a file but not used, unless use_stopped=true; the answer says so (\"stopped\", \"in_use\")"},
        {"stopped_background", "use=true|false: use the background that was stopped early, or leave it (the one before stays)"},
        {"measure", "[name=]: measure the sample (repeat times); shown and saved as A or %T against the background (a job)"},
        {"stop", "stop the measurement and keep the scans so far, or leave Check Signal"},
        {"abort", "confirm=true: abort (BRK=1), nothing kept. Only when the operator asks for it; sent once, "
                  "not retried"},
        {"check_signal", "[count=N]: one-scan previews until stop, or N of them (a job)"},
        {"vacuum", "part=sample|bench action=vent|evacuate (a job; the bench only for the administrator)"},
        {"direct", "command=MSR56=4: one command straight to the bench, its answer in state.direct (administrator; HTTP benches; a job)"},
        {"microscope", "set=ir|vis|refl|trans | read=panel|light: the bench's IR microscope (Selene; a job)"},
        {"stage", "the microscope stage (µm; disconnects with the bench): connect=PORT|sim [ini=FILE] | disconnect=true | x= y= (move to) | "
                  "dx= dy= (move by) | joystick=true|false; always answers the position (moving: still on its way)"},
        {"film_check", "the check with the built-in polystyrene film: the empty beam, then the film (16 scans at 4 cm-1 each), "
                       "band positions, resolution and noise with a verdict in state.film_check (benches with the film; a job)"},
        {"spectrum", "[points=true] the spectrum shown"},
        {"open", "path=FILE: a spectrometer file (.0, .1 ...), JCAMP-DX or CSV file, in the chosen ordinate (A or %T: what the "
                 "window shows); a CSV with several data columns: each its own spectrum, overlaid in Compare (notes: columns left "
                 "out, converted, listed)"},
        {"save", "path=FILE: the spectrum shown as .csv or .jdx"},
        {"compare", "add=result|PATH | remove=INDEX | clear=true | offset=true|false | step=N (0: automatic) | angle=DEG | save=PATH.csv: spectra side by side "
                    "(the Compare tab)"},
        {"baseline", "method=none|rubberband|points [points=[cm-1,...]] [add=cm-1] [remove=cm-1] [clear=true]: baseline "
                     "correction of what is shown (A and %T; the raw data are kept)"},
        {"process", "smooth=0|5..51 (odd; Savitzky-Golay points) [order=2|3|4 (2 and 3 smooth alike)] "
                    "normalise=none|area|max|minmax|region|offset [region=lo,hi (cm-1; region: area 1 there, offset: mean 0 "
                    "there)] derivative=0|1|2 peaks=true|false [snr=10] [clear=true] [save_peaks=PATH.csv "
                    "[source=result|compare]]: processing of what is shown after the baseline (smooth, normalise, "
                    "derivative; normalise and derivative in A only); peaks in state.processing.peak_list; the steps "
                    "applied (or why not) in spectrum.meta.processing"},
        {"operator", "name=: who is measuring (files go to <data>/<operator>/<date>); not while a user is signed in "
                     "in the program"},
        {"admin", "password= (the administrator's, set in the program) | off=true: bench vent/evacuate and lab methods"},
        {"methods", "the signed-in user's methods and the lab's"},
        {"method_save", "name= [note=] [lab=true (administrator)] [path=FILE] [replace=true]: the current settings as a method"},
        {"method_load", "name= | path=FILE: apply a method's settings (FILE may be an experiment file, .xpm)"},
        {"method_import", "paths=[FILE.xpm,...] [replace=true]: experiment files as lab methods (administrator)"},
        {"sample", "name=: the next sample's name (files: <name>_NNN)"},
        {"health", "the bench's health (as in state.health: level grey|green|yellow|red, one part per component with its "
                   "state, values and advice); check=true reads it from the bench again (a job)"},
        {"sim", "beam=auto|empty|sample|thick|blocked: what stands in the simulated beam; sample=true|false: insert or remove the simulator's test film; fault=none|warning|error: the "
                "simulator reports a warning or a fault (then reads the health again)"},
        {"log", "[since=seq]: the traffic log"},
        {"wait", "until the current job has finished"},
    };
}

static QJsonArray phaseList(const Bench* b) {
    QJsonArray a;
    for (double v : b ? b->phaseResolutions() : QList<double>{16, 32}) a.append(v);
    return a;
}

// settings kept with a spectrum or a method, as the connected bench writes them (its own code for a velocity ...)
ScanSettings Session::keptSettings(const QJsonObject& o) const {
    ScanSettings s = ScanSettings::fromJson(o, ScanSettings());
    if (m_driver) m_driver->fit(&s);
    else if (m_settingsKind == alfie::kKey) alfie::fit(&s);   // disconnected: its settings are still the window's
    return s;
}

QJsonObject Session::state() const {
    QJsonObject stage;   // taken before m_mutex (cmdStage holds the stage lock while it reports)
    {
        QMutexLocker sl(&const_cast<Session*>(this)->m_stageMutex);
        if (m_stage) stage = const_cast<Session*>(this)->stageState(false);
    }
    QMutexLocker l(&m_mutex);
    QJsonObject o{{"version", LIBREIR_VERSION}, {"connected", m_connected}, {"host", m_host},
                  {"simulated", m_driver && m_driver->isSimulated()}, {"sim_sample", m_driver && m_driver->simSampleIn()},
                  {"instrument", m_driver ? m_driver->kind() : QString()}, {"identity", m_identity}, {"busy", bool(m_busy)},
                  {"job", m_job}, {"last_job", m_lastJob}, {"last_ok", m_lastOk}, {"last_error", m_lastError},
                  {"progress", QJsonObject{{"done", m_done}, {"total", m_total}, {"run", m_run}, {"runs", m_runs}}},
                  {"settings", m_settings.toJson()},
                  // LibreIR's own FT (set with "set" too; never sent to the bench)
                  {"calculation", QJsonObject{{"zero_filling", m_ft.zeroFill}, {"apodization", m_ft.apodization}, {"phase", m_ft.phase}}},
                  {"raw_scans", m_keepRaw}, {"ordinate", m_ordinate}, {"operator", m_operator}, {"sample_name", m_sampleName},
                  {"user", QJsonObject{{"name", m_operator}, {"folder", userSlug()}, {"admin", m_admin},
                                       {"signed_in", !m_userSlug.isEmpty()}}},
                  {"folder", folder()}, {"data_root", m_root}, {"shown", m_shownKind},
                  {"baseline", m_baseline.toJson()}};
    {   // the processing, with the peaks of what is shown (from the same data, under this lock)
        QJsonObject proc = m_processing.toJson();
        if (m_processing.peaks) {
            QVector<Peak> pk;
            bool picked = false;
            const Spectrum raw = shownRawLocked();   // copied here, computed without the lock (the worker's updates wait otherwise)
            const Baseline b = m_baseline;
            const Processing pr = m_processing;
            l.unlock();
            process(correctBaseline(raw, b), pr, &pk, &picked);
            l.relock();
            if (picked) proc["peak_list"] = peaksJson(pk);
        }
        o["processing"] = proc;
    }
    {
        QJsonArray c;
        for (const Spectrum& s : m_cmp) c.append(QJsonObject{{"title", s.title}, {"name", displayName(s)}, {"ordinate", s.ordinate}, {"points", s.size()}, {"coverage", s.meta["coverage"].toString()},
                                   {"scale_guessed", s.meta["scale_guessed"].toString()}});
        o["compare"] = QJsonObject{{"spectra", c}, {"offset", m_cmpOffset}, {"step", m_cmpStep}, {"angle", m_cmpAngle}};
    }
    QJsonObject st = m_status.toJson();
    if (m_statusTime > 0) st["age_s"] = std::round((nowEpoch() - m_statusTime) * 10) / 10;
    o["status"] = st;
    o["startup_probe"] = m_startupProbe;   // the bench found at the window's start (result: asking, found, nothing, skipped, not asked)
    QJsonObject bg{{"valid", !m_background.isEmpty()}};
    if (m_background.isEmpty() && !m_bgFrom.isEmpty()) bg["other_bench"] = m_bgFrom;   // it was measured there
    if (!m_background.isEmpty()) {
        bg["time"] = m_background.time.toString(Qt::ISODate);
        bg["age_min"] = std::round(m_background.time.secsTo(QDateTime::currentDateTime()) / 6.0) / 10;
        bg["name"] = m_background.title;
        bg["settings"] = m_background.meta["settings"];
        bg["matches_settings"] = keptSettings(m_background.meta["settings"].toObject()).backgroundKey() ==
                                 m_settings.backgroundKey();
    }
    if (m_background.meta["coverage"].isString()) bg["coverage"] = m_background.meta["coverage"];
    if (!m_stoppedBg.isEmpty()) bg["stopped"] = QJsonObject{{"name", m_stoppedBg.title}, {"text", m_stoppedBg.meta["stopped"]}, {"ask", bool(m_ask)}};
    o["background"] = bg;
    if (!m_lastStopped.isEmpty()) o["last_stopped"] = m_lastStopped;
    if (m_driver && m_driver->hasMicroscope()) o["microscope"] = m_scope;
    if (m_admin) {
        o["direct"] = m_direct;
        o["direct_count"] = m_directCount;   // grows with every command (the list keeps the last 50)
    }
    if (!stage.isEmpty()) o["stage"] = stage;
    if (!m_filmCheck.isEmpty()) o["film_check"] = m_filmCheck;
    o["result"] = m_result.isEmpty() ? QJsonObject() : m_result.toJson(false);
    o["capabilities"] = QJsonObject{{"resolutions", QJsonArray::fromStringList(m_driver ? m_driver->resolutions() : harry::resolutions())},
                                    {"scans_max", 1000}, {"phase_resolutions", phaseList(m_driver.get())},
                                    {"choices", harry::choicesToJson(m_choices)},
                                    {"vacuum", !m_driver || m_driver->hasVacuum()},
                                    {"check_signal", !m_driver || m_driver->hasCheckSignal()},
                                    {"microscope", m_driver && m_driver->hasMicroscope()},
                                    {"film_check", m_driver && m_driver->hasFilmCheck()},
                                    {"direct_command", m_driver && m_driver->hasDirectCommand()},
                                    {"unused", QJsonArray::fromStringList(m_driver ? m_driver->unusedSettings() : QStringList())},
                                    {"defaults", (m_driver ? m_driver->defaults() : ScanSettings()).toJson()}};
    if (!m_method.isEmpty())
        o["method"] = QJsonObject{{"name", m_method["name"]}, {"path", m_method["path"]}, {"lab", m_method["lab"]},
                                  {"matches_settings", keptSettings(m_method["settings"].toObject()).toJson() ==
                                                           m_settings.toJson() &&
                                                       m_method["settings"].toObject()["zero_filling"].toInt(2) == m_ft.zeroFill &&
                                                       m_method["settings"].toObject()["apodization"].toString("bh3") == m_ft.apodization &&
                                                       m_method["settings"].toObject()["phase"].toString("magnitude") == m_ft.phase}};
    o["sim_beam"] = m_simBeam;
    o["check_signal"] = QJsonObject{{"previews", m_checkCount}, {"peak_amplitude", m_checkPeak}, {"peak_point", m_checkPoint},
                                     {"time", m_checkCount > 0 ? m_check.time.toString("HH:mm:ss") : QString()},
                                     {"full_scale", m_check.meta["peak_full_scale"].toDouble()},
                                     {"saturated", m_check.meta["saturated"].toBool()}};
    {
        QJsonObject h = health::evaluate(m_driver ? m_driver->kind() : QString(), m_connected && m_driver,
                                         m_driver ? m_driver->healthReport() : QJsonObject(), m_status);
        if (m_driver && m_driver->isSimulated()) h["sim_fault"] = m_simFault;
        o["health"] = h;
    }
    return o;
}

QJsonObject Session::handle(const QJsonObject& r) {
    const QString cmd = r["cmd"].toString().toLower();
    if (cmd == "help") return ok({{"commands", commandHelp()}});
    if (const QString why = m_guard ? m_guard(r) : QString(); !why.isEmpty()) return err(why);
    if (cmd == "state" || cmd == "status") return ok({{"state", state()}});
    if (cmd == "connect") return cmdConnect(r);
    if (cmd == "disconnect") {
        if (m_busy && m_job == "check_signal") {   // Stop first; the bench is at rest when the job ends
            m_stop = true;
            if (!waitIdle(60000)) return err("The spectrometer does not stop. Switch it off and on.");
            if (!isConnected()) return ok({{"disconnected", true}});   // (asked twice)
        }
        if (m_busy) return err("busy with " + m_job);
        if (isConnected()) emit event({{"kind", "disconnect"}});
        m_pollTimer->stop();
        {
            QMutexLocker sl(&m_stageMutex);   // the microscope's stage goes with its bench
            if (m_stage) m_log.note("stage disconnected");
            m_stage.reset();
        }
        QMetaObject::invokeMethod(m_workerObj, [this] {
            QMutexLocker l(&m_mutex);
            m_driver.reset();
            m_benchLock.reset();
            m_benchLockKey.clear();
            m_connected = false;
            m_direct = {};
        }, Qt::BlockingQueuedConnection);
        emit stateChanged();
        return ok({{"disconnected", true}});
    }
    if (cmd == "set") return cmdSet(r);
    if (cmd == "background") return cmdMeasure(r, true);
    if (cmd == "measure") return cmdMeasure(r, false);
    if (cmd == "film_check") return cmdFilmCheck();
    if (cmd == "stopped_background") return cmdStoppedBackground(r);
    if (cmd == "stop") {
        if (r.contains("ask")) m_ask = r["ask"].toBool();
        m_stop = true;
        return ok({{"stopping", bool(m_busy)}});
    }
    if (cmd == "abort") return cmdAbort(r);
    if (cmd == "check_signal") return cmdCheckSignal(r);
    if (cmd == "vacuum") return cmdVacuum(r);
    if (cmd == "microscope") return cmdMicroscope(r);
    if (cmd == "direct") return cmdDirect(r);
    if (cmd == "stage") return cmdStage(r);
    if (cmd == "spectrum") return ok({{"spectrum", shown().toJson(r["points"].toBool(true))}});
    if (cmd == "open") return cmdOpen(r);
    if (cmd == "save") return cmdSave(r);
    if (cmd == "baseline") return cmdBaseline(r);
    if (cmd == "process") return cmdProcess(r);
    if (cmd == "compare") return cmdCompare(r);
    if (cmd == "admin") return cmdAdmin(r);
    if (cmd == "methods" || cmd == "method_save" || cmd == "method_load" || cmd == "method_import") return cmdMethod(r, cmd);
    if (cmd == "operator") {
        if (r.contains("name") && m_requireUser) return err("signed in as " + m_operator + "; sign out in the program to change");
        if (r.contains("name")) setOperator(r["name"].toString());
        return ok({{"operator", m_operator}, {"folder", folder()}});
    }
    if (cmd == "sample") {
        if (r.contains("name")) m_sampleName = safeName(r["name"].toString());
        emit stateChanged();
        return ok({{"sample_name", m_sampleName}, {"next", nextName(m_sampleName)}});
    }
    if (cmd == "health") {
        if (r["check"].toBool()) {
            if (m_busy) return err("busy with " + m_job);
            if (!isConnected()) return err("not connected");
            startJob("health", [this](QString* e) { return m_driver->checkHealth(e); });
            return ok({{"job", "health"}, {"started", true}});
        }
        return ok({{"health", state()["health"]}});
    }
    if (cmd == "sim") {
        // the worker replaces the driver while connecting: nothing here touches it then; the whole request is checked
        // before any of it is applied
        if (m_busy && m_job == "connect") return err("busy with connect");
        if (!m_driver || !m_driver->isSimulated()) return err("not connected to the simulator");
        const QString f = r["fault"].toString();
        if (r.contains("fault")) {
            if (!QStringList{"none", "warning", "error"}.contains(f)) return err("fault=none|warning|error");
            if (m_busy) return err("busy with " + m_job);
        }
        if (r.contains("beam")) {
            const QString b = r["beam"].toString();
            if (!QStringList{"auto", "empty", "sample", "thick", "blocked"}.contains(b)) return err("beam=auto|empty|sample|thick|blocked");
            m_simBeam = b;
            m_simFilmByHand = b != "auto";
            setSimBlocked(b == "blocked");
            setSimThick(b == "thick");
            m_driver->setSimSample(b == "sample" || b == "thick" || b == "blocked");
            if (!r.contains("fault")) return ok({{"beam", b}, {"sample", m_driver->simSampleIn()}});
        }
        if (r.contains("sample")) {   // the film may go in or out during a run; set by hand, it stays as set
            m_simFilmByHand = true;
            m_driver->setSimSample(r["sample"].toBool());
        }
        if (!r.contains("fault")) return ok({{"sample", m_driver->simSampleIn()}, {"fault", m_simFault}});
        m_simFault = f;
        startJob("health", [this, f](QString* e) {   // on the worker, which also runs the simulator
            m_driver->setSimFault(f);
            return m_driver->checkHealth(e);
        });
        return ok({{"job", "health"}, {"started", true}, {"sample", m_driver->simSampleIn()}, {"fault", m_simFault}});
    }
    if (cmd == "log") {
        QJsonArray a;
        for (const auto& e : m_log.since(qint64(r["since"].toDouble(0)), 2000)) a.append(e.toJson());
        return ok({{"log", a}});
    }
    if (cmd == "wait") {
        waitIdle(r["timeout_s"].toInt(600) * 1000);
        return ok({{"state", state()}});
    }
    return err("unknown command " + cmd + " (help lists them)");
}

void Session::startJob(const QString& job, std::function<bool(QString*)> work) {
    m_busy = true;
    m_stop = false;
    m_abort = false;
    {
        QMutexLocker l(&m_mutex);
        m_job = job;
        m_done = m_total = m_run = m_runs = 0;
        m_lastStopped = {};
    }
    m_log.note("job " + job + " started");
    emit stateChanged();
    QMetaObject::invokeMethod(m_workerObj, [this, job, work] {
        QString e;
        // (another bench may have been found at the address after this job was asked for)
        // after a lost link nothing is measured before the bench has said again which one it is
        const bool measures = job == "measure" || job == "background" || job == "film_check";
        if (measures && m_pollFails > 0) pollStatus();
        if (measures && m_pollFails > 0 && !m_wrongBench) e = "the link to the spectrometer was lost: check the cable, and that it is on";
        const bool good = !e.isEmpty() ? false : m_wrongBench && job != "connect" ? (e = kWrongBench, false) : work(&e);
        const QString notice = m_driver ? m_driver->takeNotice() : QString();
        QMetaObject::invokeMethod(this, [this, job, good, e, notice] {
            {
                QMutexLocker l(&m_mutex);
                m_lastJob = job;
                m_lastOk = good;
                m_lastError = e;
                m_job.clear();
            }
            m_busy = false;
            m_log.note("job " + job + (good ? " done" : " failed: " + e));
            if (!good && job != "connect" && (e.contains("no answer from", Qt::CaseInsensitive) || e.contains("no HTTP answer", Qt::CaseInsensitive)))
                m_pollFails = 1;   // the link was lost during the job: register again when the bench answers
            if (good && job == "connect")
                emit event({{"kind", "connect"}, {"host", m_host}, {"simulated", m_driver && m_driver->isSimulated()}});
            else if (e == "aborted") emit event({{"kind", "aborted"}, {"job", job}});
            else if (!good && e != "stopped") emit event({{"kind", "error"}, {"job", job}, {"error", e}});
            if (job == "check_signal" && m_checkCount > 0)
                emit event({{"kind", "check_signal"}, {"peak", m_checkPeak}, {"previews", m_checkCount}});
            emit jobFinished(job, good, e);
            if (!notice.isEmpty()) emit event({{"kind", "notice"}, {"text", notice}});
            emit stateChanged();
            emit idle();
        });
    });
}

// The bench at an address, from its first page alone: Harry's check first (the model and serial number in the title), then
// Alfie's (its heading and links), as the connect to a bare address does. "": neither.
static QString benchOnPage(const QByteArray& page, QString* model, QString* serial) {
    const QString name = harry::instrumentName(page);
    if (!name.isEmpty()) {
        *model = name.section(" SN_", 0, 0);
        *serial = name.section(" SN_", 1);
        return QStringLiteral("harry");
    }
    if (alfie::identity(page, model, serial)) return alfie::kKey;
    return {};
}

bool Session::startProbe(const QString& host, int timeoutMs) {
    // Only what the connect itself would reach over the network: never the simulator, never Sally (cmdConnect, makeBench)
    const QString h = host.trimmed(), addr = h.section('@', -1).trimmed();
    QString skip;
    if (addr.isEmpty() || isSimulatedHost(h) || h.startsWith("sally", Qt::CaseInsensitive))
        skip = QStringLiteral("not a network address");
    else if (m_busy || isConnected())
        skip = QStringLiteral("already connected");
    {
        QMutexLocker l(&m_mutex);
        m_startupProbe = skip.isEmpty() ? QJsonObject{{"result", "asking"}, {"host", addr}}
                                        : QJsonObject{{"result", "skipped"}, {"host", addr}, {"why", skip}};
    }
    emit stateChanged();
    if (!skip.isEmpty()) {
        emit probed(QString());
        return false;
    }
    // One deadline for all of it, from now: waiting for the worker, the lock, the connection, the answer.
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    QMetaObject::invokeMethod(m_workerObj, [this, addr, timeoutMs, clock] {
        QJsonObject r{{"host", addr}};
        QString found;
        // One LibreIR per bench (cmdConnect): while another one on this computer holds the bench, nothing is sent to it.
        // The lock is held for the whole request (another LibreIR cannot connect meanwhile) and let go before the answer is told.
        const QString key = benchLockKey(addr);
        QString held;
        {
            QMutexLocker l(&m_mutex);
            held = m_benchLockKey;
        }
        QString skip;
        std::unique_ptr<BenchLock> lock;
        const qint64 left = timeoutMs - clock->elapsed();
        if (m_stop) {
            skip = QStringLiteral("the program is closing");
        } else if (isConnected() || m_busy) {   // (a connect asked for meanwhile goes first)
            skip = QStringLiteral("a connection was asked for");
        } else if (left <= 0) {
            skip = QStringLiteral("too late (the start is over)");
        } else if (key != held) {
            lock = std::make_unique<BenchLock>();
            bool busy = false;
            qint64 owner = 0;
            QString why;
            if (!lock->acquire(benchLockFolder() + "/libreir-bench-" + key + ".lock", &busy, &owner, &why))
                skip = busy ? QStringLiteral("another LibreIR on this computer is connected to this spectrometer")
                            : "the lock file cannot be opened (" + why + ")";
        }
        if (!skip.isEmpty()) {
            r["result"] = QStringLiteral("skipped");
            r["why"] = skip;
            m_log.note("start: no spectrometer asked (" + skip + ")");
        } else {
            const int port = addr.count(':') == 1 ? addr.section(':', 1).toInt() : 0;
            const bool given = port > 0 && port < 65536;
            TcpHttpTransport io(given ? addr.section(':', 0, 0) : addr, given ? quint16(port) : quint16(80));
            io.setLog(&m_log);
            m_log.note("start: which spectrometer is at " + io.describe() + " (its first page only)");
            QByteArray page;
            QString type, e, model, serial;
            const qint64 budget = std::max<qint64>(1, timeoutMs - clock->elapsed());
            const bool got = io.get(QStringLiteral("/opuslinks.htm"), &page, &type, int(budget), &e);
            if (got && clock->elapsed() > timeoutMs) {   // an answer after the deadline is not taken
                r["result"] = QStringLiteral("nothing");
                r["why"] = QStringLiteral("no answer in time");
            } else if (!got) {
                r["result"] = QStringLiteral("nothing");
                r["why"] = e;
            } else if ((found = benchOnPage(page, &model, &serial)).isEmpty()) {
                r["result"] = QStringLiteral("nothing");
                r["why"] = QStringLiteral("this address does not answer as a known spectrometer");
            } else {
                r["result"] = QStringLiteral("found");
                r["bench"] = found;
                r["model"] = model;
                r["serial"] = serial;
            }
            m_log.note("start: " + (found.isEmpty() ? "no spectrometer found (" + r["why"].toString() + ")" : "found " + found + " (" + model + ")"));
        }
        lock.reset();   // let go before the answer is told
        // (queued to the session: dropped by Qt if the session is gone; ~Session joins this thread before anything is destroyed)
        QMetaObject::invokeMethod(this, [this, r, found] {
            {
                QMutexLocker l(&m_mutex);
                m_startupProbe = r;
            }
            emit probed(found);
            emit stateChanged();
        }, Qt::QueuedConnection);
    });
    return true;
}

bool Session::waitIdle(int timeoutMs) {
    if (!m_busy) return true;
    QEventLoop loop;
    QTimer t;
    t.setSingleShot(true);
    connect(&t, &QTimer::timeout, &loop, &QEventLoop::quit);
    connect(this, &Session::idle, &loop, &QEventLoop::quit);
    if (timeoutMs > 0) t.start(timeoutMs);
    while (m_busy) {
        if (loop.exec() < 0) break;
        if (timeoutMs > 0 && !t.isActive()) break;
    }
    return !m_busy;
}

void Session::pollStatus() {
    QMutexLocker l(&m_mutex);
    if (!m_driver) return;
    l.unlock();
    BenchStatus st;
    QString e;
    bool good = m_driver->status(&st, &e);
    // (an answer of another form after a lost link: ask who it is, too)
    if (m_pollFails > 0 && (good || e.startsWith("unexpected status page") || e.contains("expected spectrometer"))) {   // the bench answers again: register again before polling on
        QJsonObject id;
        good = m_driver->connectBench(&id, &e);
        m_wrongBench = !good && e.contains("expected spectrometer");   // benches share an address: a cable was moved
        if (good) {
            QMutexLocker bl(&m_mutex);
            const bool other = adoptBench(*m_driver, id);
            m_identity = id;
            bl.unlock();
            if (const QString n = m_driver->takeNotice(); !n.isEmpty())
                QMetaObject::invokeMethod(this, [this, n] { emit event({{"kind", "notice"}, {"text", n}}); });
            if (other) QMetaObject::invokeMethod(this, [this] { emit spectrumChanged(); });   // its background is gone
        }
        m_log.note(good ? QStringLiteral("link back: registered again") : "link back, registering failed: " + e);
    }
    if (good) {
        m_pollFails = 0;
        m_pollSkip = 0;
    } else {
        m_pollFails = std::min(m_pollFails + 1, 4);
        m_pollSkip = (1 << m_pollFails) - 1;   // the next poll after 5, 10, 20, then every 40 s
        m_log.note("no status: " + e);
    }
    QMutexLocker l2(&m_mutex);
    if (good) {
        m_status = st;
        m_statusTime = nowEpoch();
    }
    l2.unlock();
    noteVacuum();
    QMetaObject::invokeMethod(this, [this] { emit stateChanged(); });
}

QString Session::vacuumNote() const {   // background and sample should share the sample-compartment state (air: water, CO2)
    const bool vented = sampleVented();
    QMutexLocker l(&m_mutex);
    const QString bg = m_background.meta["sample_compartment"].toString();
    if (m_background.isEmpty() || bg.isEmpty() || bg.startsWith("vent") == vented) return {};
    return vented ? QStringLiteral("The sample compartment is vented; the background was measured evacuated. "
                                   "Water and CO2 bands will not cancel: measure a new background.")
                  : QStringLiteral("The background was measured with the sample compartment vented; it is now evacuated. "
                                   "Water and CO2 bands will not cancel: measure a new background.");
}

bool Session::sampleVented() const {   // vented or venting (1, 0x101); unknown (-1) or evacuating is not
    QMutexLocker l(&m_mutex);
    return m_status.vacuumSample > 0 && (m_status.vacuumSample & 0xff) == 1;
}

void Session::noteVacuum() {   // a vacuum_state event when the sample compartment or the bench changes state
    QMutexLocker l(&m_mutex);
    const QJsonObject st = m_status.toJson();
    const QString now = st["vacuum_sample"].toString() + "|" + st["vacuum_bench"].toString();
    if (now == m_vacSeen || now == "|") return;
    m_vacSeen = now;
    const QJsonObject e{{"kind", "vacuum_state"}, {"sample", st["vacuum_sample"]}, {"bench", st["vacuum_bench"]}};
    QMetaObject::invokeMethod(this, [this, e] { emit event(e); });
}

// A background belongs to the bench it was measured on (model, serial number, simulated or not): with another bench it
// goes, and the operator is asked for a new one. The same bench again keeps it.
bool Session::adoptBench(const Bench& bench, const QJsonObject& id) {
    const QString kind = bench.kind(), serial = id["serial"].toString(),
                  name = kind == alfie::kKey ? alfie::kName : kind.left(1).toUpper() + kind.mid(1),
                  // (Sally gives no serial number: the port of its link stands for it)
                  key = QStringList{kind, id["instrument"].toString(), serial, id["link"].toString(), bench.isSimulated() ? "simulated" : "real"}.join('|'),
                  label = bench.isSimulated() ? "the simulator (" + name + ")" : serial.isEmpty() ? name : name + ", serial number " + serial;
    const bool other = key != m_benchSeen;
    if (other) {
        if (!m_background.isEmpty()) {
            m_bgFrom = m_background.meta["measured_on"].toString();
            m_bgFromKey = m_benchSeen;
        }
        m_fileSerial.clear();
        m_sampleElsewhere = !m_sampleSc.isEmpty();
        m_background = m_stoppedBg = Spectrum();
        m_bgFile.clear();
        m_stoppedBgFile.clear();
        ++m_measured;   // a calculation under way must not bring it back
    }
    if (m_bgFromKey == key) m_bgFrom.clear();
    else if (m_bgFrom == label) m_bgFrom = "another " + name;   // the same words for two benches
    m_benchSeen = key;
    m_benchLabel = label;
    return other;
}

// Background and sample with the same share of the mirror's path, else narrow bands do not divide out: the longer one is
// computed again with the length of the shorter
static bool sameLength(Spectrum* a, QByteArray* aFile, double aLow, double aHigh, Spectrum* b, QByteArray* bFile, double bLow,
                       double bHigh, const FtOptions& ft, QString* error) {
    const int la = a->meta["half_length"].toInt(), lb = b->meta["half_length"].toInt();
    if (la <= 0 || lb <= 0 || la == lb) return true;
    Spectrum* sc = la > lb ? a : b;
    QByteArray* file = la > lb ? aFile : bFile;
    const QByteArray cut = alfie::shortened(*file, std::min(la, lb));
    Spectrum re;
    if (cut.isEmpty()) return true;   // ratio refuses it, with the reason
    if (!harry::singleChannelFromFile(cut, la > lb ? aLow : bLow, la > lb ? aHigh : bHigh, ft, &re, error)) return false;
    sc->x = re.x;
    sc->y = re.y;
    sc->meta["half_length"] = std::min(la, lb);
    *file = cut;
    return true;
}

QJsonObject Session::cmdConnect(const QJsonObject& r) {
    if (m_busy) return err("busy with " + m_job);
    const QString host = r["host"].toString(r["port"].toString("10.10.0.1"));
    const bool sim = isSimulatedHost(host);
    const double scale = r["time_scale"].toDouble(m_simScale);
    const QString files = r.contains("files") ? r["files"].toString() : m_sallyFiles;
    {   // a stage of the other kind never stays: no real stage under the simulator, no simulated one with a real bench
        QMutexLocker sl(&m_stageMutex);
        if (m_stage && m_stage->simulated() != sim) {
            m_log.note(m_stage->simulated() ? "the simulator's stage disconnected (a real bench)" : "stage disconnected (the simulator)");
            m_stage.reset();
        }
    }
    startJob("connect", [this, host, sim, scale, files](QString* e) {
        // One LibreIR per real bench on this computer: a second program (a window, the command line) is refused while one is
        // connected, so that two never drive the same bench. A program that ended without disconnecting leaves no lock behind.
        std::unique_ptr<BenchLock> lock;
        const QString key = sim ? QString() : benchLockKey(host);
        if (!key.isEmpty() && key != m_benchLockKey) {
            const QString path = benchLockFolder() + "/libreir-bench-" + key + ".lock";
            lock = std::make_unique<BenchLock>();
            bool busy = false;
            qint64 owner = 0;
            QString why;
            if (!lock->acquire(path, &busy, &owner, &why)) {
                *e = busy ? QStringLiteral("another LibreIR on this computer is connected to this spectrometer%1. Disconnect it first, or "
                                           "drive that one with --remote").arg(owner > 0 ? QStringLiteral(" (process %1)").arg(owner) : QString())
                          : "the lock file " + QDir::toNativeSeparators(path) + " cannot be opened (" + why + "), so it is not known whether "
                            "another LibreIR is connected to this spectrometer. Check the folder's permissions";
                return false;
            }
        }
        QString used = host;
        std::unique_ptr<Bench> drv = makeBench(host, scale, &m_log, files, e);
        if (!drv) return false;
        QDir().mkpath(m_root);
        drv->setMemory(m_root + "/unfinished-runs.txt");
        QJsonObject id;
        m_log.note("connecting to " + drv->describe());
        if (!drv->connectBench(&id, e)) {
            // A bare address answers as Harry or as Alfie (both sit at 10.10.0.1): the bench's own pages say which.
            // Harry's check only read opuslinks.htm, so nothing was sent to the bench before Alfie's is tried.
            const bool bare = !sim && !host.contains('@') && !host.startsWith("sally", Qt::CaseInsensitive);
            std::unique_ptr<Bench> other;
            QJsonObject otherId;
            QString otherError;
            if (bare && *e == QLatin1String("this address does not answer as the expected spectrometer")) {   // that one only: an HTTP error is not a wrong bench
                other = makeBench(alfie::kKey + "@" + host, scale, &m_log, files, &otherError);
                if (other) {
                    other->setMemory(m_root + "/unfinished-runs.txt");
                    m_log.note("not Harry; connecting to " + other->describe());
                    if (!other->connectBench(&otherId, &otherError)) other.reset();
                }
            }
            if (!other) {
                savePages(*drv, e);
                return false;
            }
            drv = std::move(other);
            id = otherId;
            e->clear();
            used = alfie::kKey + "@" + host;
        }
        BenchStatus st;
        drv->status(&st, e);
        QMutexLocker l(&m_mutex);
        m_choices = drv->choices();
        const bool otherKind = drv->kind() != m_settingsKind;
        adoptBench(*drv, id);
        if (otherKind) {   // another kind of bench: its own codes and defaults
            m_settings = drv->defaults();
            m_settingsKind = drv->kind();
        }
        if (otherKind || drv->kind() == "sally") {   // its spectra are not computed from the last bench's files
            const QByteArray fb = m_fileBytes;
            const QString fp = m_filePath;
            clearKept();
            m_fileBytes = fb;   // (an opened file stays)
            m_filePath = fp;
        }
        m_driver = std::move(drv);
        if (lock || sim) {   // a new bench: the old one's lock goes, this one's is kept until the disconnect
            m_benchLock = std::move(lock);
            m_benchLockKey = key;
        }
        m_simFault = QStringLiteral("none");
        setSimBlocked(false);
        setSimThick(false);
        m_simBeam = QStringLiteral("auto");
        m_simFilmByHand = false;   // a new simulator: the film follows background and sample again
        m_identity = id;
        m_scope = {};
        m_direct = {};
        m_filmCheck = {};
        m_wrongBench = false;
        m_status = st;
        m_statusTime = nowEpoch();
        m_host = !sim ? used : host.startsWith("sim") ? QStringLiteral("sim") : host.toLower();
        m_connected = true;
        m_vacSeen.clear();
        l.unlock();
        noteVacuum();
        return true;
    });
    QMetaObject::invokeMethod(this, [this] { if (m_pollMs > 0) m_pollTimer->start(m_pollMs); }, Qt::QueuedConnection);
    return ok({{"job", "connect"}, {"started", true}, {"host", host}});
}

const QStringList& Session::adminSettings() {
    static const QStringList k{"source", "beamsplitter", "filter", "velocity", "wanted_high", "wanted_low",
                               "gain_sample", "gain_background", "preamp_sample", "preamp_background", "high_pass",
                               "low_pass", "wait_ready", "trigger", "acquisition", "correlation", "phase_resolution",
                               "delay_device", "gain_switch", "gain_switch_width", "phase_correction"};
    return k;
}

QJsonObject Session::cmdSet(const QJsonObject& r, bool adminValues) {
    // A / %T may change any time; scan settings not while the bench works with them
    const bool ordinateOnly = r.size() <= 1 || (r.size() == 2 && r.contains("ordinate"));
    if (m_busy && r.size() > 1 && !ordinateOnly)
        return err("busy with " + m_job + ": change the settings when it has finished");
    // everything checked first; then the calculation (it may fail), then the rest kept together
    FtOptions oldFt, ft;
    QString ord;
    {
        QMutexLocker l(&m_mutex);
        oldFt = ft = m_ft;
        ord = m_ordinate;
    }
    if (r.contains("zero_filling")) {   // LibreIR's FT: not the bench's settings
        const QJsonValue v = r["zero_filling"];
        const double z = v.isDouble() ? v.toDouble() : v.toString().toDouble();
        if (z != 1 && z != 2 && z != 4 && z != 8) return err("zero_filling: 1, 2, 4 or 8");
        ft.zeroFill = int(z);
    }
    if (r.contains("apodization")) {
        const QString a = r["apodization"].toString();
        if (!FtOptions::apodizations().contains(a)) return err("apodization: " + FtOptions::apodizations().join(", "));
        ft.apodization = a;
    }
    if (r.contains("phase")) {   // LibreIR's phase correction for double-sided sweeps (not the bench's phase_correction)
        const QString ph = r["phase"].toString();
        if (ph != "magnitude" && ph != "mertz") return err("phase: magnitude or mertz");
        ft.phase = ph;
    }
    if (r.contains("ordinate")) {
        ord = r["ordinate"].toString();
        if (ord != kAbs && ord != kPercentT) return err("ordinate: A or %T");
    }
    if (r.contains("raw_scans") && !r["raw_scans"].isBool()) return err("raw_scans: true or false");
    ScanSettings s, cur;
    {
        QMutexLocker l(&m_mutex);
        cur = m_settings;
        s = ScanSettings::fromJson(r, cur);
    }
    if (m_driver && !ordinateOnly) m_driver->fit(&s);   // (an ordinate may change while the worker connects: no driver then)
    if (!ordinateOnly) {
        if (restricted() && !adminValues) {   // the same values are fine (the window sends them all)
            const QJsonObject now = cur.toJson(), want = s.toJson();
            for (const QString& k : adminSettings())
                if (want[k] != now[k]) return err(k + " is set by the administrator");
        }
        QString why;
        if (m_driver ? !m_driver->validate(s, &why) : !harry::validate(s, &why)) return err(why);
    }
    if (ft != oldFt) {   // the spectra computed again from their interferograms
        if (m_busy) return err("busy with " + m_job + ": change the settings when it has finished");
        QString e;
        if (!applyFt(ft, ord, &e)) return err(e);
    }
    {
        QMutexLocker l(&m_mutex);
        if (r.contains("raw_scans")) m_keepRaw = r["raw_scans"].toBool();
        if (!ordinateOnly) m_settings = s;   // (an ordinate alone leaves the settings a running measurement uses)
        if (ord != m_ordinate) {
            m_ordinate = ord;
            const Spectrum& bg = m_resultBg.isEmpty() ? m_background : m_resultBg;   // the result's own background
            if (!m_sampleSc.isEmpty() && !bg.isEmpty()) {
                Spectrum res;
                QString e;
                if (ratio(m_sampleSc, bg, m_ordinate, &res, &e)) {
                    res.title = m_result.title;
                    res.time = m_result.time;
                    res.meta = m_result.meta;
                    m_result = res;
                }
            }
        }
    }
    emit stateChanged();
    emit spectrumChanged();
    return ok({{"settings", s.toJson()}, {"calculation", state()["calculation"]}, {"ordinate", ord}});
}

bool Session::applyFt(const FtOptions& ft, const QString& ord, QString* error) {
    // one snapshot of what was kept
    QByteArray bgFile, sampleFile, resBgFile, fileBytes;
    double bl, bh, sl, sh, rl, rh;
    QString path;
    Spectrum bg, resBg, sample, result;
    quint64 measured;
    {
        QMutexLocker l(&m_mutex);
        bgFile = m_bgFile;
        sampleFile = m_sampleFile;
        resBgFile = m_resultBgFile;
        fileBytes = m_fileBytes;
        bl = m_bgLow, bh = m_bgHigh, sl = m_sampleLow, sh = m_sampleHigh, rl = m_resultBgLow, rh = m_resultBgHigh;
        path = m_filePath;
        bg = m_background;
        resBg = m_resultBg;
        sample = m_sampleSc;
        result = m_result;
        measured = m_measured;
    }
    // everything computed first, then kept together
    auto again = [&](const QByteArray& file, double lo, double hi, const Spectrum& old, Spectrum* out) {
        Spectrum re;
        if (!harry::singleChannelFromFile(file, lo, hi, ft, &re, error)) return false;
        *out = old;
        out->x = re.x;
        out->y = re.y;
        for (auto it = re.meta.begin(); it != re.meta.end(); ++it) out->meta[it.key()] = it.value();
        return true;
    };
    bool haveBg = false, haveResBg = false, haveSample = false, haveFile = false;
    if (!bgFile.isEmpty() && !bg.isEmpty()) {
        if (!again(bgFile, bl, bh, bg, &bg)) return false;
        haveBg = true;
    }
    if (!resBgFile.isEmpty() && !resBg.isEmpty()) {
        if (resBgFile == bgFile && rl == bl && rh == bh && haveBg) resBg = bg;
        else if (!again(resBgFile, rl, rh, resBg, &resBg)) return false;
        haveResBg = true;
    }
    if (!sampleFile.isEmpty() && !sample.isEmpty() && haveResBg) {   // the result: its sample against its own background
        if (!again(sampleFile, sl, sh, sample, &sample)) return false;
        Spectrum res;
        if (!ratio(sample, resBg, ord, &res, error)) return false;
        res.title = result.title;
        res.time = result.time;
        res.meta = result.meta;
        for (const char* k : {"fft_points", "apodization", "zero_filling", "sweep", "phase_correction"})
            if (sample.meta.contains(k)) res.meta[k] = sample.meta[k];
            else res.meta.remove(k);
        result = res;
        haveSample = true;
    }
    Spectrum file;
    if (!fileBytes.isEmpty()) {   // a spectrometer file computed from its interferogram again (as it was read)
        if (!specFileSpectrum(fileBytes, path, &file, error, &ft)) return false;
        readOrigin(path, &file);
        haveFile = true;
    }
    {
        QMutexLocker l(&m_mutex);
        if (m_measured != measured) {
            if (error) *error = "a measurement finished meanwhile: choose again";
            return false;
        }
        m_ft = ft;
        if (haveBg) m_background = bg;
        if (haveResBg) m_resultBg = resBg;
        if (haveSample) {
            m_sampleSc = sample;
            m_result = result;
        }
        if (haveFile) m_file = file;
    }
    emit spectrumChanged();
    return true;
}

QString Session::nextName(const QString& name) const {
    const QDir d(folder());
    int best = 0;
    const QRegularExpression re("^" + QRegularExpression::escape(name) + "_(\\d{3,})", QRegularExpression::CaseInsensitiveOption);
    for (const QString& f : d.entryList(QDir::Files)) {
        const auto m = re.match(f);
        if (m.hasMatch()) best = std::max(best, m.captured(1).toInt());
    }
    return QStringLiteral("%1_%2").arg(name).arg(best + 1, 3, 10, QChar('0'));
}

bool Session::save(const QString& kind, const QString& name, const QByteArray& specFile, const Spectrum& sc,
                   const Spectrum& result, QJsonObject* row, QString* error) {
    if (!QDir().mkpath(folder())) {
        if (error) *error = "can't create " + folder();
        return false;
    }
    const QString base = folder() + "/" + name;
    QFile raw(base + ".0");   // the bench's file as it came (interferogram; the vendor software opens it)
    if (raw.exists() || !raw.open(QIODevice::WriteOnly)) {
        if (error) *error = "can't write " + raw.fileName();
        return false;
    }
    raw.write(specFile);
    raw.close();
    ScanSettings st;   // the run's settings (kept with the spectrum), not the window's
    {
        QMutexLocker l(&m_mutex);
        st = sc.meta.contains("settings") ? ScanSettings::fromJson(sc.meta["settings"].toObject(), m_settings) : m_settings;
        if (m_driver) m_driver->fit(&st);
    }
    const Spectrum& data = result.isEmpty() ? sc : result;
    if (!writeCsv(data, base + ".csv", error) || !writeJcamp(data, base + ".jdx", error)) return false;
    if (!result.isEmpty() && !writeCsv(sc, base + "_single_channel.csv", error)) return false;
    const Baseline bl = baseline();
    if (!result.isEmpty() && bl.isActive()) {   // the raw result stays in .csv/.jdx; the corrected one next to it
        const Spectrum c = correctBaseline(result, bl);
        if (!writeCsv(c, base + "_baseline_corrected.csv", error)) return false;
    }
    const Processing pr = processing();
    if (!result.isEmpty() && pr.isActive()) {   // and the processed one (baseline, then processing), as shown
        const Spectrum c = process(correctBaseline(result, bl), pr);
        if (!writeCsv(c, base + "_processed.csv", error)) return false;
    }
    QJsonObject side{{"name", name}, {"kind", kind}, {"time", data.time.toString(Qt::ISODate)}, {"operator", m_operator},
                     {"instrument", m_identity}, {"settings", st.toJson()}, {"meta", sc.meta},
                     {"software", "LibreIR " LIBREIR_VERSION}};
    if (!result.isEmpty()) side["background"] = result.meta["background"].toString();
    for (const char* k : {"background_coverage", "too_thick", "cut_bands"})
        if (result.meta.contains(QLatin1String(k))) side[QLatin1String(k)] = result.meta[QLatin1String(k)];
    if (!result.isEmpty() && bl.isActive()) side["baseline"] = bl.toJson();
    if (!result.isEmpty() && pr.isActive()) side["processing"] = pr.toJson();
    QFile j(base + ".json");
    if (j.open(QIODevice::WriteOnly)) j.write(QJsonDocument(side).toJson());
    // the day log
    QFile log(folder() + "/log.csv");
    const bool fresh = !log.exists();
    if (log.open(QIODevice::Append)) {
        if (fresh) log.write("time,name,kind,file,operator,resolution,scans,aperture_mm,background\n");
        auto cell = [](QString v) {   // a comma or quote in a name or the operator: quoted, so the columns stay
            v.replace('\n', ' ').replace('\r', ' ');
            return v.contains(',') || v.contains('"') ? '"' + v.replace('"', "\"\"") + '"' : v;
        };
        log.write(QStringLiteral("%1,%2,%3,%4,%5,%6,%7,%8,%9\n")
                      .arg(data.time.toString(Qt::ISODate), cell(name), kind, cell(name + ".csv"), cell(m_operator))
                      .arg(st.resolution).arg(sc.meta["scans_asked"].toInt() > 0 ? QStringLiteral("%1 of %2").arg(sc.meta["scans"].toInt()).arg(sc.meta["scans_asked"].toInt())
                                                                      : QString::number(sc.meta["scans"].toInt(st.scans))).arg(st.apertureUm > 0 ? QString::number(st.apertureUm / 1000.0) : QString())
                      .arg(result.isEmpty() ? QString() : cell(result.meta["background"].toString())).toUtf8());
    }
    if (row) *row = side;
    return true;
}

// What was measured of what was asked for, in the spectrum's own data (and so in every file of it): "coverage" when it is
// less, "stopped" with the message when the run ended early, by Stop or by itself
static void noteCoverage(Spectrum* sc, const ScanSettings& s, bool stop, int done, double minutes) {
    QJsonObject& m = sc->meta;
    const bool ended = m["ended_early"].toBool();
    bool stopped = stop || m["stopped_early"].toBool() || m["stopped"].toBool();
    // a bench that does not say how many it did: as last reported; stopped before that, the scan that was running
    if (m["stopped"].toBool()) m["scans"] = std::max(done, 1);
    for (const char* k : {"stopped", "stopped_early", "ended_early"}) m.remove(QLatin1String(k));
    QString of;
    if (s.minutes > 0) {
        if (stopped && !m.contains("minutes_asked")) m["minutes"] = std::round(minutes * 100) / 100;
        const double real = m["minutes"].toDouble(s.minutes);
        if (real >= s.minutes || (!stopped && !ended)) return;
        m["minutes_asked"] = s.minutes;
        of = QStringLiteral("%1 of %2 min").arg(real, 0, 'f', real < 1 ? 2 : 1).arg(s.minutes);
    } else {
        const int n = m["scans"].toInt(s.scans);
        if (n >= s.scans) return;
        m["scans_asked"] = s.scans;
        of = QStringLiteral("%1 of %2 scans").arg(n).arg(s.scans);
        // some scans lost or left out of a run that went to its end: not stopped, but fewer
        if (!stopped && !ended && (m.contains("scans_missing") || m.contains("scans_left_out"))) {
            m["coverage"] = of;
            return;
        }
    }
    m["coverage"] = of;
    m["stopped_early"] = true;
    m["stopped"] = "Stopped after " + of + "." + (stopped ? "" : " The spectrometer ended the measurement.");
}

QJsonObject Session::cmdStoppedBackground(const QJsonObject& r) {
    if (!r["use"].isBool()) return err("use=true or use=false");
    if (m_busy) return err("busy with " + m_job);
    const bool use = r["use"].toBool();
    QString name;
    {
        QMutexLocker l(&m_mutex);
        if (m_stoppedBg.isEmpty()) return err("no stopped background");
        name = m_stoppedBg.title;
        if (use) {
            m_background = m_stoppedBg;
            m_bgFrom.clear();
            m_bgFile = m_stoppedBgFile;
            m_bgLow = m_stoppedBgLow;
            m_bgHigh = m_stoppedBgHigh;
            m_shownKind = "background";
            ++m_measured;
        }
        m_stoppedBg = Spectrum();
        m_stoppedBgFile.clear();
        if (!m_lastStopped.isEmpty()) m_lastStopped["in_use"] = use;
    }
    m_log.note("stopped background " + name + (use ? " used" : " not used"));
    emit spectrumChanged();
    emit stateChanged();
    return ok({{"name", name}, {"in_use", use}});
}

QJsonObject Session::cmdMeasure(const QJsonObject& r, bool isBackground) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    if (m_wrongBench) return err(kWrongBench);
    if (!isBackground) {
        QMutexLocker l(&m_mutex);
        if (m_background.isEmpty())
            return err(m_bgFrom.isEmpty() ? QStringLiteral("measure a background first (empty beam)")
                                          : "the background was measured on " + m_bgFrom + ": measure a new background");
        if (keptSettings(m_background.meta["settings"].toObject()).backgroundKey() !=
            m_settings.backgroundKey())
            return err("the settings changed since the background: measure a new background");
    }
    const QString base = safeName(r["name"].toString(isBackground ? QStringLiteral("background") : m_sampleName));
    if (!isBackground) m_sampleName = base;
    const QString name = nextName(base);
    ScanSettings s;
    FtOptions ft;
    {
        QMutexLocker l(&m_mutex);
        s = m_settings;
        ft = m_ft;   // the run's calculation, for its progress files and its result
    }
    const QString base0 = base;
    const bool useStopped = r["use_stopped"].toBool();
    m_ask = r["ask"].toBool();   // the window asks about a background stopped early; without a window it is not used
    {
        QMutexLocker l(&m_mutex);
        m_stoppedBg = Spectrum();
        m_stoppedBgFile.clear();
    }
    // the simulator puts its test film in for a sample and takes it out for the background, as an operator would
    // (unless the film was set by hand); here, before the job, so it cannot cross a change made by hand during it
    if (m_driver && m_driver->isSimulated() && !m_simFilmByHand) m_driver->setSimSample(!isBackground);
    startJob(isBackground ? "background" : "measure", [this, s, ft, name, base0, isBackground, useStopped](QString* e) {
        auto progress = [this](int done, int total, const BenchStatus& st) {
            {
                QMutexLocker l(&m_mutex);
                m_done = done;
                m_total = total;
                m_status = st;
                m_statusTime = nowEpoch();
            }
            QMetaObject::invokeMethod(this, [this] { emit stateChanged(); });
        };
        // repeated measurements (samples): REP counts down n..1, one request and one saved file each (as the vendor software)
        const int runs = isBackground ? 1 : s.repeat;
        if (!isBackground) {   // (it may have gone with its bench since the request)
            QMutexLocker l(&m_mutex);
            if (m_background.isEmpty()) {
                *e = "the background belongs to another bench: measure a new background";
                return false;
            }
        }
        QElapsedTimer repeatClock;
        repeatClock.start();
        for (int k = 0; k < runs; ++k) {
            const QString runName = k == 0 ? name : nextName(base0);
            {
                QMutexLocker l(&m_mutex);
                m_run = k + 1;
                m_runs = runs;
            }
            Bench::Run run;
            run.sample = !isBackground;
            run.repLeft = runs - k;
            run.abort = &m_abort;
            run.ft = ft;
            // repeats keep a fixed interval, start to start: the bench waits out the rest (DEL), as the vendor software does
            if (k > 0) run.del = int(std::max<qint64>(0, s.repeatDelay - repeatClock.elapsed() / 1000));
            repeatClock.restart();
            if (!isBackground && s.liveView)   // progress files: the result so far, against the background
                run.live = [this, runName](const Spectrum& sc, int n) {
                    QMutexLocker l(&m_mutex);
                    Spectrum res;
                    QString e2;
                    if (!ratio(sc, m_background, m_ordinate, &res, &e2)) return;
                    res.title = runName + QStringLiteral(" (live, %1 scans)").arg(n);
                    res.time = QDateTime::currentDateTime();
                    res.meta["live"] = true;
                    res.meta["scans"] = n;
                    m_sampleSc = sc;
                    m_sampleElsewhere = false;
                    m_result = res;
                    m_resultBg = m_background;
                    m_sampleFile.clear();   // a preview: not computed again (the finished run replaces it)
                    m_resultBgFile.clear();
                    m_shownKind = "sample";
                    QMetaObject::invokeMethod(this, [this] { emit spectrumChanged(); });
                };
            QByteArray file;
            Spectrum sc;
            QElapsedTimer runClock;
            runClock.start();
            {
                QMutexLocker l(&m_mutex);
                m_done = 0;
            }
            if (!m_driver->measure(s, run, progress, m_stop, &file, &sc, e)) {
                savePages(*m_driver, e);
                QMutexLocker l(&m_mutex);
                if (m_done > 0 && s.minutes <= 0 && *e != "stopped" && *e != "aborted")   // ended by itself: the same words, with the reason
                    *e = QStringLiteral("Stopped after %1 of %2 scans. ").arg(m_done).arg(s.scans) + e->left(1).toUpper() + e->mid(1);
                return false;
            }
            {
                QMutexLocker l(&m_mutex);
                noteCoverage(&sc, s, m_stop, m_done, runClock.elapsed() / 60000.0);
            }
            saveScans(*m_driver, &sc);
            // (Harry, Selene: the driver computed it with the run's zero filling and apodization; Sally: its own)
            const bool keepFile = m_driver->kind() != "sally";
            {   // the file's own serial number: the same in every file of this bench
                QMutexLocker l(&m_mutex);
                const QString sn = sc.meta["srn"].toString();
                if (m_fileSerial.isEmpty()) m_fileSerial = sn;
                if (!sn.isEmpty() && sn != m_fileSerial) {
                    *e = "the result comes from another bench (serial number " + sn + "): disconnect and connect again";
                    return false;
                }
            }
            sc.title = runName;
            sc.time = QDateTime::currentDateTime();
            sc.meta["settings"] = s.toJson();
            {
                QMutexLocker l(&m_mutex);   // measuring vented is allowed (a choice); the state is kept with the spectrum
                sc.meta["measured_on"] = m_benchLabel;
                if (m_status.vacuumSample >= 0) sc.meta["sample_compartment"] = vacuumText(m_status.vacuumSample);
            }
            Spectrum result, ownBg;
            QByteArray ownBgFile;
            if (!isBackground) {
                QMutexLocker l(&m_mutex);
                ownBg = m_background;
                ownBgFile = m_bgFile;
                if (!sameLength(&sc, &file, s.low, s.high, &ownBg, &ownBgFile, m_bgLow, m_bgHigh, ft, e) ||
                    !ratio(sc, ownBg, m_ordinate, &result, e)) return false;
                if (result.meta.contains("note")) sc.meta["note"] = result.meta["note"];
                result.title = runName;
                result.time = sc.time;
                const QJsonObject own = result.meta;
                result.meta = sc.meta;
                for (const char* k : {"background_coverage", "too_thick", "cut_bands"})
                    if (own.contains(QLatin1String(k))) result.meta[QLatin1String(k)] = own[QLatin1String(k)];
                result.meta["background"] = m_background.title;
            }
            QJsonObject row;
            if (!save(isBackground ? "background" : "sample", runName, file, sc, result, &row, e)) return false;
            QJsonObject ev{{"kind", "measurement"}, {"type", isBackground ? "background" : "sample"}, {"name", runName},
                                 {"file", folder() + "/" + runName + ".0"}, {"scans", sc.meta["scans"]},
                                 {"settings", s.toJson()}};
            if (!isBackground) {
                QMutexLocker l(&m_mutex);   // how old the background was (an old one is a warning in the session log)
                ev["background_age_min"] = std::round(m_background.time.secsTo(QDateTime::currentDateTime()) / 6.0) / 10;
            }
            QMetaObject::invokeMethod(this, [this, ev] { emit event(ev); });
            {
                QMutexLocker l(&m_mutex);
                // kept with their interferograms (to compute again with other calculation options), only now it succeeded
                ++m_measured;
                const bool early = sc.meta["stopped"].isString();
                if (early) m_lastStopped = QJsonObject{{"name", runName}, {"text", sc.meta["stopped"]}, {"in_use", !isBackground || useStopped}};
                if (isBackground && early && !useStopped) {   // its file is kept; the background before stays valid
                    m_stoppedBg = sc;
                    m_stoppedBgFile = keepFile ? file : QByteArray();
                    m_stoppedBgLow = s.low;
                    m_stoppedBgHigh = s.high;
                } else if (isBackground) {
                    m_background = sc;
                    m_bgFrom.clear();
                    m_bgFile = keepFile ? file : QByteArray();
                    m_bgLow = s.low;
                    m_bgHigh = s.high;
                    m_shownKind = "background";
                } else {
                    m_sampleSc = sc;
                    m_sampleElsewhere = false;
                    m_result = result;
                    m_sampleFile = keepFile ? file : QByteArray();
                    m_sampleLow = s.low;
                    m_sampleHigh = s.high;
                    m_resultBg = ownBg;
                    m_resultBgFile = ownBgFile;
                    m_resultBgLow = m_bgLow;
                    m_resultBgHigh = m_bgHigh;
                    m_shownKind = "sample";
                }
            }
            QMetaObject::invokeMethod(this, [this] { emit spectrumChanged(); });
            if (m_stop) break;   // Stop ends a series after the stopped run (kept)
        }
        return true;
    });
    return ok({{"job", isBackground ? "background" : "measure"}, {"started", true}, {"name", name}});
}

// A run or a connection that failed on a bench whose pages are kept: the pages into a folder of their own, so that they
// can be looked at later (they may name the instrument and its owner: they stay on this computer)
void Session::savePages(Bench& bench, QString* error) {
    const QMap<QString, QByteArray> pages = bench.pages();
    bench.forgetPages();
    if (pages.isEmpty() || !error || *error == "stopped" || *error == "aborted") return;
    const QString dir = folder() + "/bench-pages-" + QDateTime::currentDateTime().toString("HHmmss");
    if (!QDir().mkpath(dir)) return;
    bool raw;
    {
        QMutexLocker l(&m_mutex);
        raw = m_keepRaw;
    }
    for (auto it = pages.begin(); it != pages.end(); ++it) {
        if (!raw && alfie::isScan(it.value())) continue;
        QFile f(dir + "/" + it.key());
        if (f.open(QIODevice::WriteOnly)) f.write(it.value());
    }
    m_log.note("the spectrometer's pages saved in " + dir);
    *error += ". The spectrometer's pages are saved in " + QDir::toNativeSeparators(dir);
}

// The scans as the bench gave them, for a bench that gives them singly: into a folder of their own
void Session::saveScans(Bench& bench, Spectrum* sc) {
    const QMap<QString, QByteArray> scans = bench.takeScans();
    {
        QMutexLocker l(&m_mutex);
        if (!m_keepRaw || scans.isEmpty()) return;
    }
    const QString name = "raw-scans-" + QDateTime::currentDateTime().toString("HHmmss-zzz"), dir = folder() + "/" + name;
    bool good = QDir().mkpath(dir);
    for (auto it = scans.begin(); it != scans.end(); ++it) {
        QFile f(dir + "/" + it.key());
        good = f.open(QIODevice::WriteOnly) && f.write(it.value()) == it.value().size() && good;
    }
    if (good) sc->meta["raw_scans"] = name;
    else m_log.note("the raw scans could not all be saved in " + dir);
}

// The check with the built-in polystyrene film: always the bench's defaults (so that checks compare over time), the
// filter wheel open, then the film. The operator's own background and settings stay as they are.
QJsonObject Session::cmdFilmCheck() {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    if (m_wrongBench) return err(kWrongBench);
    if (!m_driver->hasFilmCheck()) return err("no built-in polystyrene film on this bench");
    if (m_driver->isSimulated() && !m_simFilmByHand) m_driver->setSimSample(false);
    startJob("film_check", [this](QString* e) {
        ScanSettings base = m_driver->defaults();
        base.low = 400;   // the whole film, whatever the usual method shows
        base.high = 4000;
        const FtOptions fine{8, QStringLiteral("boxcar")};   // positions and resolution (filmcheck.h)
        Spectrum sc[2], sharp[2];   // the empty beam, the film: as measured, and with close points
        QByteArray file[2];
        for (int k = 0; k < 2; ++k) {
            {
                QMutexLocker l(&m_mutex);
                m_run = k + 1;
                m_runs = 2;
                m_done = m_total = 0;
            }
            ScanSettings s = base;
            s.filter = k;   // OPF 0 open, 1 the polystyrene film
            Bench::Run run;
            run.sample = k == 1;
            run.abort = &m_abort;
            auto progress = [this](int done, int total, const BenchStatus& st) {
                {
                    QMutexLocker l(&m_mutex);
                    m_done = done;
                    m_total = total;
                    m_status = st;
                    m_statusTime = nowEpoch();
                }
                QMetaObject::invokeMethod(this, [this] { emit stateChanged(); });
            };
            if (!m_driver->measure(s, run, progress, m_stop, &file[k], &sc[k], e)) {
                savePages(*m_driver, e);
                return false;
            }
            saveScans(*m_driver, &sc[k]);
            if (m_stop) {   // fewer scans: no fair check
                *e = "stopped";
                return false;
            }
            if (sc[k].meta["scans"].toInt() != s.scans) {
                *e = QStringLiteral("the spectrometer averaged %1 scans, not %2: no fair check").arg(sc[k].meta["scans"].toInt()).arg(s.scans);
                return false;
            }
            if (!harry::singleChannelFromFile(file[k], s.low, s.high, fine, &sharp[k], e)) return false;
            sc[k].time = QDateTime::currentDateTime();
            sc[k].meta["settings"] = s.toJson();
            QMutexLocker l(&m_mutex);
            sc[k].meta["measured_on"] = m_benchLabel;
        }
        Spectrum result, close;
        const QByteArray whole[2] = {file[0], file[1]};
        for (int k = 0; k < 2; ++k) sharp[k].meta["half_length"] = sc[k].meta["half_length"];
        QByteArray fineFile[2] = {whole[0], whole[1]};
        if (!sameLength(&sc[1], &file[1], base.low, base.high, &sc[0], &file[0], base.low, base.high, FtOptions(), e) ||
            !sameLength(&sharp[1], &fineFile[1], base.low, base.high, &sharp[0], &fineFile[0], base.low, base.high, fine, e)) return false;
        if (!ratio(sc[1], sc[0], kAbs, &result, e) || !ratio(sharp[1], sharp[0], kAbs, &close, e)) return false;
        QJsonObject report = film::check(close, result).toJson();
        report["time"] = sc[1].time.toString(Qt::ISODate);
        report["laser_wavenumber"] = sc[1].meta["laser_wavenumber"];
        if (sc[1].meta.contains("laser_measured")) report["laser_measured"] = sc[1].meta["laser_measured"];
        if (!sc[0].meta.contains("laser_measured") || !sc[1].meta.contains("laser_measured")) {   // no pass on a nominal scale
            if (report["level"].toString() == "green") {
                report["level"] = "yellow";
                report["verdict"] = "Not complete: the laser was not measured";
            }
            QJsonArray advice = report["advice"].toArray();
            advice.prepend("The spectrometer did not give its measured laser wavenumber: the band positions rest on the nominal value. Run the check again.");
            report["advice"] = advice;
        }
        const QString bgName = nextName("polystyrene_background");
        sc[0].title = bgName;
        if (!save("background", bgName, file[0], sc[0], Spectrum(), nullptr, e)) return false;
        const QString name = nextName("polystyrene_check");
        QString ord;
        {
            QMutexLocker l(&m_mutex);
            ord = m_ordinate;
        }
        if (!ratio(sc[1], sc[0], ord, &result, e)) return false;
        sc[1].title = result.title = name;
        result.time = sc[1].time;
        sc[1].meta["film_check"] = report;
        result.meta = sc[1].meta;
        result.meta["background"] = bgName;
        if (!save("sample", name, file[1], sc[1], result, nullptr, e)) return false;
        report["file"] = folder() + "/" + name + "_table.csv";
        QFile table(report["file"].toString());
        if (!table.open(QIODevice::WriteOnly)) {
            *e = "can't write " + table.fileName();
            return false;
        }
        table.write(film::toCsv(report));
        {
            QMutexLocker l(&m_mutex);   // shown as a sample with its own background; the operator's background stays
            ++m_measured;
            m_filmCheck = report;
            m_sampleElsewhere = false;
            m_sampleSc = sc[1];
            m_result = result;
            m_sampleFile = file[1];
            m_resultBg = sc[0];
            m_resultBgFile = file[0];
            m_sampleLow = m_resultBgLow = base.low;
            m_sampleHigh = m_resultBgHigh = base.high;
            m_shownKind = "sample";
        }
        // one entry for the usage log: the film as a measurement, its verdict with it
        const QJsonObject ev{{"kind", "measurement"}, {"type", "sample"}, {"name", name}, {"file", folder() + "/" + name + ".0"},
                             {"scans", sc[1].meta["scans"]}, {"settings", sc[1].meta["settings"]},
                             {"film_check", report["verdict"]}};
        QMetaObject::invokeMethod(this, [this, ev] {
            emit event(ev);
            emit spectrumChanged();
        });
        return true;
    });
    return ok({{"job", "film_check"}, {"started", true}});
}

QJsonObject Session::cmdVacuum(const QJsonObject& r) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    const QString part = r["part"].toString(), action = r["action"].toString();
    if (m_wrongBench) return err(kWrongBench);
    if (!m_driver->hasVacuum()) return err("no vacuum on this bench");
    if (part == "bench" && !m_admin) return err("venting or evacuating the bench needs the administrator");
    int code = 0;
    if (part == "bench" && action == "evacuate") code = 1;
    if (part == "bench" && action == "vent") code = 2;
    if (part == "sample" && action == "evacuate") code = 4;
    if (part == "sample" && action == "vent") code = 5;
    if (!code) return err("part=sample|bench action=vent|evacuate");
    startJob("vacuum", [this, code](QString* e) {
        if (!m_driver->vacuum(code, e)) return false;
        pollStatus();
        return true;
    });
    emit event({{"kind", "vacuum"}, {"part", part}, {"action", action}});
    return ok({{"job", "vacuum"}, {"started", true}, {"code", code}});
}

// The administrator's command line: one command as the vendor software's command line sends it, the bench's answer
// kept (last 50) and every command written to the session log
void Session::clearDirect() {
    QMutexLocker l(&m_mutex);
    m_direct = {};
    ++m_directSeq;
}

QJsonObject Session::cmdDirect(const QJsonObject& r) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (!m_admin) return err("direct commands need the administrator");
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    if (m_wrongBench) return err(kWrongBench);
    if (!m_driver->hasDirectCommand()) return err("this bench takes no direct commands");
    const QString command = harry::directCommandText(r["command"].toString());   // as sent: NAME or NAME=value
    if (command.isEmpty()) return err("a command is one name with an optional value, e.g. MSR56=4");
    const int seq = m_directSeq;
    startJob("direct", [this, command, seq](QString* e) {
        {   // administrator mode ended (or another user) before the job ran: nothing is sent
            QMutexLocker l(&m_mutex);
            if (!m_admin || seq != m_directSeq) {
                if (e) *e = QStringLiteral("not sent: administrator mode ended");
                return false;
            }
        }
        QString answer, why;
        const bool good = m_driver->directCommand(command, &answer, &why);
        QJsonObject row{{"time", QDateTime::currentDateTime().toString(Qt::ISODate)}, {"command", command}};
        if (good) row["answer"] = answer; else row["error"] = why;
        {
            QMutexLocker l(&m_mutex);
            m_direct.append(row);
            while (m_direct.size() > 50) m_direct.removeFirst();
            ++m_directCount;
        }
        QJsonObject ev = row;
        ev["kind"] = "direct_command";
        QMetaObject::invokeMethod(this, [this, ev] { emit event(ev); });
        if (!good && e) *e = why;
        return good;
    });
    return ok({{"job", "direct"}, {"started", true}, {"command", command}});
}

// Selene's microscope: IR / visible and reflection / transmission, as the buttons on its base; the panel read gives the
// state the buttons set (8 bits; their meaning is not known yet: shown as read)
QJsonObject Session::cmdMicroscope(const QJsonObject& r) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    if (!m_driver->hasMicroscope()) return err("no microscope on this bench");
    const QString set = r["set"].toString(), read = r["read"].toString();
    const QString what = !set.isEmpty() ? set : read;
    if (!QStringList{"ir", "vis", "refl", "trans"}.contains(set) && !QStringList{"panel", "light"}.contains(read))
        return err("set=ir|vis|refl|trans or read=panel|light");
    startJob("microscope", [this, what, set](QString* e) {
        QString answer;
        if (!m_driver->microscope(what, &answer, e)) return false;
        QMutexLocker l(&m_mutex);
        if (set == "ir" || set == "vis") m_scope["view"] = set;
        if (set == "refl" || set == "trans") m_scope["mode"] = set;
        m_scope[what == "light" ? "light" : what == "panel" ? "panel" : "answer"] = answer;
        return true;
    });
    return ok({{"job", "microscope"}, {"started", true}, {"what", what}});
}

// The microscope stage: on its own serial port, so it is driven here (each command takes a few ms at 9600 baud),
// not as a bench job; moves return at once and the position read shows them arrive.
QJsonObject Session::stageState(bool read) {
    QJsonObject o{{"connected", bool(m_stage)}};
    if (!m_stage) return o;
    double x = 0, y = 0;
    QString e;
    if (read && !m_stage->where(&x, &y, &e)) {
        o["error"] = e;
    } else if (read) {
        o["x"] = x;
        o["y"] = y;
    }
    const mcl::Config& c = m_stage->config();
    o["simulated"] = m_stage->simulated();
    o["port"] = c.port;
    o["moving"] = m_stage->moving();
    o["joystick"] = m_stage->joystick();
    o["target"] = QJsonObject{{"x", m_stage->targetX()}, {"y", m_stage->targetY()}};
    o["travel"] = QJsonObject{{"x", QJsonArray{c.minX, c.maxX}}, {"y", QJsonArray{c.minY, c.maxY}}};
    o["um_per_step"] = c.umPerStep();
    return o;
}

bool Session::stageIsReal() {
    QMutexLocker l(&m_stageMutex);
    return m_stage && !m_stage->simulated();
}

QJsonObject Session::cmdStage(const QJsonObject& r) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    QMutexLocker l(&m_stageMutex);
    QString e;
    if (r.contains("disconnect")) {
        m_stage.reset();
        m_log.note("stage disconnected");
        emit stateChanged();
        return ok({{"stage", stageState(false)}});
    }
    if (r.contains("connect")) {
        mcl::Config cfg;
        const QString port = r["connect"].toString();
        if (r.contains("ini")) cfg = mcl::Stage::fromIni(r["ini"].toString(), cfg);
        cfg.port = port;
        const bool sim = port == "sim";
        if (port.isEmpty()) return err("connect=PORT (one of " + mcl::Stage::ports().join(", ") + ") or connect=sim");
        bool benchSim = sim, bench = false;
        {
            QMutexLocker ml(&m_mutex);
            if (m_busy && m_job == "connect")   // the bench being connected is not known yet: its kind would not be checked
                return err("a spectrometer is being connected: connect the stage when it is");
            bench = m_connected && m_driver;
            if (bench) benchSim = m_driver->isSimulated();
        }
        if (bench && benchSim != sim)   // real and simulated never mix
            return err(sim ? "a real spectrometer is connected: its own stage only (connect=PORT)"
                           : "the simulator is connected: its own stage only (connect=sim)");
        auto st = std::make_unique<mcl::Stage>(sim ? mcl::simulatorPort(m_simScale) : mcl::serialPort(port), cfg);
        st->setTraffic([this, sim](const QString& kind, const QByteArray& b, const QString& note) {
            if (kind == "note") m_log.note(note);
            else m_log.data(kind, b, sim);
        });
        m_log.note("stage: connecting on " + port);
        if (!st->open(&e)) {
            m_log.error("stage: " + e);
            return err(e);
        }
        m_stage = std::move(st);
        emit stateChanged();
        return ok({{"stage", stageState(true)}});
    }
    if (!m_stage) return err("no stage connected (stage connect=PORT|sim)");
    const bool move = r.contains("x") || r.contains("y") || r.contains("dx") || r.contains("dy");
    if (move) {
        if (m_busy && (m_job == "measure" || m_job == "background")) return err("busy with " + m_job);
        double x = 0, y = 0;
        if (!m_stage->where(&x, &y, &e)) return err(e);
        x = r.contains("x") ? r["x"].toDouble() : x + r["dx"].toDouble();
        y = r.contains("y") ? r["y"].toDouble() : y + r["dy"].toDouble();
        if (!m_stage->moveTo(x, y, &e)) return err(e);
        emit event({{"kind", "stage"}, {"x", x}, {"y", y}});
    } else if (r.contains("joystick")) {
        if (!m_stage->setJoystick(r["joystick"].toBool(), &e)) return err(e);
    }
    QJsonObject s = stageState(true);
    if (s.contains("error")) return err(s["error"].toString());
    if (move || r.contains("joystick")) emit stateChanged();
    return ok({{"stage", s}});
}

QJsonObject Session::cmdAbort(const QJsonObject& r) {
    if (!m_busy || (m_job != "measure" && m_job != "background" && m_job != "film_check")) return err("no measurement to abort");
    if (!r["confirm"].toBool())
        return err("abort needs confirm=true: it discards the run (stop keeps the scans so far)");
    m_abort = true;
    m_log.note("Abort (BRK=1) asked for by the operator");
    return ok({{"aborting", true}});
}

QJsonObject Session::cmdCheckSignal(const QJsonObject& r) {
    if (m_requireUser && m_userSlug.isEmpty()) return err("nobody is signed in");
    if (m_busy && m_job == "check_signal") return ok({{"job", "check_signal"}, {"started", false}});   // a second click
    if (m_busy) return err("busy with " + m_job);
    if (!isConnected()) return err("not connected");
    if (m_wrongBench) return err(kWrongBench);
    if (!m_driver->hasCheckSignal()) return err("this bench has no signal check");
    const int count = r["count"].toInt(0);
    const ScanSettings s = m_settings;
    {
        QMutexLocker l(&m_mutex);
        m_checkCount = 0;
        m_check = {};
        m_checkCourse.clear();
        if (m_shownKind != "check") m_shownBeforeCheck = m_shownKind;
        m_shownKind = "check";   // from the first moment: waiting for the first curve
    }
    // the simulated benches give a curve as often as the real ones
    if (m_driver->isSimulated() && !m_simFilmByHand) m_driver->setSimSample(false);
    const qint64 pace = m_driver->isSimulated() ? qint64((m_driver->kind() == "sally" ? 400 : 2500) * std::min(1.0, m_simScale)) : 0;
    startJob("check_signal", [this, s, count, pace](QString* e) {
        QElapsedTimer t;
        t.start();
        const bool good = m_driver->checkSignal(s, [this, pace, &t](const Spectrum& sc, double peak, int at) {
            while (t.elapsed() < pace && !m_stop) QThread::msleep(10);
            t.restart();
            {
                QMutexLocker l(&m_mutex);
                m_check = sc;
                m_check.time = QDateTime::currentDateTime();
                m_checkPeak = peak;
                m_checkPoint = at;
                ++m_checkCount;
                m_checkCourse.append({m_check.time, peak});
                while (m_checkCourse.first().first.secsTo(m_check.time) > 60) m_checkCourse.removeFirst();
            }
            QMetaObject::invokeMethod(this, [this] { emit spectrumChanged(); emit stateChanged(); });
        }, m_stop, count, e);
        QMutexLocker l(&m_mutex);
        if (m_checkCount == 0 && m_shownKind == "check") m_shownKind = m_shownBeforeCheck;   // no curve: as before
        return good;
    });
    emit spectrumChanged();
    return ok({{"job", "check_signal"}, {"started", true}, {"count", count}});
}

// the reply's text: the same words as the window's message line
static QString openedText(const OpenedSpectra& o, const QString& note, bool toCompare) {
    QString t = o.text();
    if (toCompare) t = (t.isEmpty() ? QString() : t + " ") + QStringLiteral("Overlaid in Compare.");
    if (!note.isEmpty()) t = (t.isEmpty() ? QString() : t + " ") + note;
    return t;
}

static QJsonObject openedJson(const OpenedSpectra& o) {
    QJsonArray names;
    for (const Spectrum& s : o.shown) names.append(displayName(s));
    return {{"spectra", names}, {"listed", QJsonArray::fromStringList(o.listed)}, {"notes", QJsonArray::fromStringList(o.notes)},
            {"message", o.message}};
}

QJsonObject Session::cmdOpen(const QJsonObject& r) {
    QString e;
    FtOptions ft;
    QString ord;
    {
        QMutexLocker l(&m_mutex);
        ft = m_ft;
        ord = m_ordinate;
    }
    const QString path = r["path"].toString();
    OpenedSpectra opened;   // in the chosen ordinate: the reply says what the window shows and saves
    if (!openSpectra(path, &opened, &e, &ft, ord)) return err(e);
    const Spectrum s = opened.shown.first();
    // a CSV with several spectra: all of them overlaid in Compare (single channels are not compared)
    const bool toCompare = opened.shown.size() > 1 && s.ordinate != kSingleChannel;
    QByteArray bytes;   // computed from its interferogram: kept as read, to compute again with other options
    if (s.meta["source"].toString().startsWith("computed by LibreIR")) {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly)) bytes = f.readAll();
    }
    const QString serial = s.meta["srn"].toString().remove(' ');
    QString note;
    {
        QMutexLocker l(&m_mutex);
        const QString on = s.meta["measured_on"].toString(), now = m_connected ? m_benchLabel : QString(),
                      serialNow = m_connected ? m_identity["serial"].toString().remove(' ') : QString();
        // (a file may know no more than that it was simulated)
        const bool same = on == now || (on == "the simulator" && now.startsWith(on));
        if (!on.isEmpty() && !same && (!now.isEmpty() || on.startsWith("the simulator")))
            note = "This spectrum was measured on " + on + (now.isEmpty() ? QString() : ", not on the connected bench") + ".";
        else if (on.isEmpty() && !serial.isEmpty() && !serialNow.isEmpty() && serial != serialNow)
            note = "This spectrum was measured on another bench (serial number " + serial + ").";
        m_file = s;
        m_filePath = path;
        m_fileBytes = bytes;
        m_shownKind = "file";
        if (toCompare) m_cmp += opened.shown;
    }
    const QString text = openedText(opened, note, toCompare);
    emit spectrumChanged();
    emit stateChanged();
    emit fileOpened(text, toCompare);
    QJsonObject reply = openedJson(opened);
    reply["spectrum"] = s.toJson(false);
    reply["compare"] = toCompare;
    reply["text"] = text;
    if (!note.isEmpty()) reply["note"] = note;
    return ok(reply);
}

QJsonObject Session::cmdSave(const QJsonObject& r) {
    const Spectrum s = shown();
    if (s.isEmpty()) return err("nothing to save");
    QString e;
    if (!saveSpectrumFile(s, r["path"].toString(), &e)) return err(e);
    return ok({{"path", r["path"].toString()}});
}

QJsonObject Session::cmdBaseline(const QJsonObject& r) {
    Baseline b = baseline();
    QString e;
    if (!Baseline::fromJson(r, &b, &e)) return err(e);
    if (r["clear"].toBool()) b.points.clear();
    if (r.contains("add")) {
        if (b.method == "none" || b.method == "rubberband") b.method = "points";
        b.points << r["add"].toDouble();
    }
    if (r.contains("remove")) {   // the point nearest to this
        int best = -1;
        for (int i = 0; i < b.points.size(); ++i)
            if (best < 0 || std::abs(b.points[i] - r["remove"].toDouble()) < std::abs(b.points[best] - r["remove"].toDouble())) best = i;
        if (best >= 0) b.points.removeAt(best);
    }
    std::sort(b.points.begin(), b.points.end());
    {
        QMutexLocker l(&m_mutex);
        m_baseline = b;
    }
    emit stateChanged();
    emit spectrumChanged();
    return ok({{"baseline", b.toJson()}});
}

QJsonArray Session::peaksJson(const QVector<Peak>& pk) {
    QJsonArray pl;
    for (const Peak& k : pk) pl.append(QJsonObject{{"x", std::round(k.x * 10) / 10}, {"y", k.y}, {"snr", std::round(k.snr * 10) / 10}});
    return pl;
}

// the compared spectra's peaks: the comments first, then one table; each row with its own spectrum and height label
// (their processing may differ: a derivative skipped on one), heights without the display offset
static QByteArray comparedPeaksCsv(const QVector<Spectrum>& c, const QVector<QVector<Peak>>& pk) {
    QByteArray b = "# LibreIR " LIBREIR_VERSION " peaks of the compared spectra\n";
    auto field = [](QString t) { return t.replace(',', ' ').replace('\n', ' ').toUtf8(); };
    for (int i = 0; i < c.size(); ++i)
        b += "# " + field(c[i].title.isEmpty() ? QStringLiteral("spectrum %1").arg(i + 1) : c[i].title) + ": " +
             c[i].meta["processing"].toString().toUtf8() + "\n";
    b += "spectrum,wavenumber_cm-1,height,height_label,snr\n";
    for (int i = 0; i < c.size(); ++i) {
        const QByteArray t = field(c[i].title.isEmpty() ? QStringLiteral("spectrum %1").arg(i + 1) : c[i].title),
                         l = field(c[i].meta.value("y_label").toString(c[i].ordinate));
        for (const Peak& p : pk.value(i))
            b += t + "," + QByteArray::number(p.x, 'f', 1) + "," + QByteArray::number(p.y, 'g', 6) + "," + l + "," +
                 QByteArray::number(p.snr, 'f', 1) + "\n";
    }
    return b;
}

QJsonObject Session::cmdProcess(const QJsonObject& r) {
    Processing p = r["clear"].toBool() ? Processing() : processing();
    if (r["clear"].toBool()) p.snr = processing().snr;   // the threshold is kept for the next time
    QString e;
    if (!Processing::fromJson(r, &p, &e)) return err(e);
    // the peak list to save is checked and written with the new settings before they are kept
    QByteArray peakFile;
    QJsonArray saved;
    const QString path = r["save_peaks"].toString();
    if (r.contains("save_peaks")) {
        if (path.isEmpty()) return err("save_peaks: a file name");
        if (!p.peaks) return err("save_peaks: turn peaks on (peaks=true)");
        const QString source = r["source"].toString("result");
        if (source == "compare") {
            QVector<QVector<Peak>> cpk;
            const QVector<Spectrum> c = compared(&cpk, &p, false);
            if (c.isEmpty()) return err("nothing to compare");
            bool any = false;
            for (const Spectrum& s : c) any = any || (s.meta.contains("peaks") && !s.meta["peaks"].toString().startsWith("not picked"));
            if (!any) return err("no peaks are picked on the compared spectra");
            peakFile = comparedPeaksCsv(c, cpk);
        } else if (source == "result") {
            Spectrum raw;
            Baseline b;
            {
                QMutexLocker l(&m_mutex);
                raw = shownRawLocked();
                b = m_baseline;
            }
            QVector<Peak> pk;
            bool picked = false;
            const Spectrum s = process(correctBaseline(raw, b), p, &pk, &picked);
            if (s.isEmpty()) return err("nothing shown");
            if (!picked) return err("no peaks are picked on this spectrum (" + s.meta.value("peaks").toString(s.ordinate) + ")");
            peakFile = "# LibreIR " LIBREIR_VERSION " peaks of " + s.title.toUtf8() + "\n# processing: " +
                       s.meta["processing"].toString().toUtf8() + "\n";
            peakFile += peaksCsv(pk, s.meta.value("y_label").toString(s.ordinate));
            saved = peaksJson(pk);
        } else return err("source: result or compare");
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(peakFile) != peakFile.size())
            return err("can't write " + path);
    }
    {
        QMutexLocker l(&m_mutex);
        m_processing = p;
    }
    emit stateChanged();
    emit spectrumChanged();
    QJsonObject o{{"processing", p.toJson()}};
    if (p.peaks) {
        QVector<Peak> pk;
        bool picked = false;
        shownProcessed(&pk, &picked);
        if (picked) o["peak_list"] = peaksJson(pk);
    }
    if (!path.isEmpty()) o["path"] = path;
    return ok(o);
}


QVector<Spectrum> Session::compared(QVector<QVector<Peak>>* peaks, const Processing* with, bool stacked) const {
    QVector<Spectrum> raw;
    QString ord;
    bool offset;
    double fixedStep;
    {
        QMutexLocker l(&m_mutex);
        raw = m_cmp;
        ord = m_ordinate;
        offset = m_cmpOffset;
        fixedStep = m_cmpStep;
    }
    const Baseline b = baseline();
    const Processing pr = with ? *with : processing();
    if (peaks) peaks->clear();
    QVector<Spectrum> out;
    double lo = INFINITY, hi = -INFINITY;
    for (const Spectrum& s : raw) {
        QVector<Peak> pk;
        Spectrum c = process(correctBaseline(toOrdinate(s, ord), b), pr, &pk);
        if (peaks) *peaks << pk;
        for (double y : c.y)
            if (std::isfinite(y)) { lo = std::min(lo, y); hi = std::max(hi, y); }
        out << c;
    }
    if (stacked) m_cmpStepUsed = 0;
    if (stacked && offset && out.size() > 1 && hi > lo) {   // stacked: the first at the bottom (A) or top (%T)
        const double step = fixedStep > 0 ? fixedStep : 0.6 * (hi - lo);
        m_cmpStepUsed = step;
        for (int i = 0; i < out.size(); ++i) {
            const double d = (ord == kPercentT ? -1 : 1) * step * i;
            for (double& y : out[i].y) y += d;
            if (peaks)
                for (Peak& k : (*peaks)[i]) k.y += d;
        }
    }
    return out;
}

QJsonObject Session::cmdCompare(const QJsonObject& r) {
    QJsonObject added;   // a file's spectra: their names and notes, as File > Open says them
    if (r.contains("add")) {
        Spectrum s;
        const QString what = r["add"].toString();
        if (what == "result") {
            s = shownRaw();
            if (s.isEmpty()) return err("nothing measured or opened yet");
            if (s.ordinate == kSingleChannel) return err(s.title + " is a single channel; compare takes absorbance or %T");
            QMutexLocker l(&m_mutex);
            m_cmp << s;
        } else {   // a file: each of its spectra (a CSV's columns), as File > Open shows them
            QString e;
            OpenedSpectra o;
            QString ord;
            {
                QMutexLocker l(&m_mutex);
                ord = m_ordinate;
            }
            if (!openSpectra(what, &o, &e, nullptr, ord)) return err(e);
            if (o.shown.first().ordinate == kSingleChannel) return err(displayName(o.shown.first()) + " is a single channel; compare takes absorbance or %T");
            {
                QMutexLocker l(&m_mutex);
                m_cmp += o.shown;
            }
            added = openedJson(o);
            added["text"] = o.text();
        }
    }
    if (r.contains("remove")) {
        const int i = r["remove"].toInt(-1);
        QMutexLocker l(&m_mutex);
        if (i < 0 || i >= m_cmp.size()) return err("compare remove: no spectrum " + QString::number(i));
        m_cmp.removeAt(i);
    }
    if (r["clear"].toBool()) {
        QMutexLocker l(&m_mutex);
        m_cmp.clear();
    }
    if (r.contains("offset")) m_cmpOffset = r["offset"].toBool();
    if (r.contains("step")) m_cmpStep = std::max(0.0, r["step"].toDouble());   // 0: automatic
    if (r.contains("angle")) m_cmpAngle = std::clamp(r["angle"].toInt(), 0, 60);
    if (r.contains("save")) {   // one CSV: a wavenumber and a value column per spectrum
        const QVector<Spectrum> c = compared();
        if (c.isEmpty()) return err("nothing to save");
        QByteArray b = "# LibreIR " LIBREIR_VERSION " comparison";
        b += m_cmpOffset ? " (offset applied)\n" : "\n";
        {   // what was done to each: once when the same for all, else one line per spectrum
            bool same = true;
            for (const Spectrum& x : c) same = same && x.meta["processing"] == c.first().meta["processing"];
            if (same && c.first().meta.contains("processing"))
                b += "# processing: " + c.first().meta["processing"].toString().toUtf8() + "\n";
            else if (!same)
                for (const Spectrum& x : c)
                    b += "# processing of " + displayName(x).replace('\n', ' ').replace('\r', ' ').toUtf8() + ": " + x.meta.value("processing").toString("none").toUtf8() + "\n";
        }
        int rows = 0;
        for (int k = 0; k < c.size(); ++k) {
            // "name cm-1,name A": repeats of one sample differ by their file; the unit after the name is what is read back
            const QString t = displayName(c[k]);
            b += (k ? "," : "") + (csvField(t + " cm-1") + "," + csvField(t + " " + c[k].meta.value("y_label").toString(c[k].ordinate))).toUtf8();
            rows = std::max(rows, c[k].size());
        }
        b += "\n";
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < c.size(); ++k) {
                if (k) b += ",";
                if (i < c[k].size())
                    b += QByteArray::number(c[k].x[i], 'f', 4) + "," +
                         (std::isfinite(c[k].y[i]) ? QByteArray::number(c[k].y[i], 'g', 8) : QByteArray());
                else b += ",";
            }
            b += "\n";
        }
        QFile f(r["save"].toString());
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(b) != b.size())
            return err("can't write " + r["save"].toString());
    }
    emit stateChanged();
    emit spectrumChanged();
    QJsonObject reply{{"compare", state()["compare"]}};
    if (!added.isEmpty()) reply["added"] = added;
    return ok(reply);
}

QJsonObject Session::cmdAdmin(const QJsonObject& r) {
    if (r["off"].toBool()) {
        m_admin = false;
        clearDirect();
        emit stateChanged();
        return ok({{"admin", false}});
    }
    if (!admin::hasPassword(m_root)) return err("no administrator password is set; set one in the program (Admin…)");
    if (!admin::checkPassword(m_root, r["password"].toString())) return err("wrong password");
    m_admin = true;
    emit stateChanged();
    return ok({{"admin", true}});
}

QJsonObject Session::cmdMethod(const QJsonObject& r, const QString& cmd) {
    auto toJson = [](const Method& m) {
        return QJsonObject{{"name", m.name}, {"note", m.note}, {"path", m.path}, {"lab", m.lab}, {"settings", m.settings}};
    };
    if (cmd == "methods") {
        QJsonArray a;
        for (const Method& m : listMethods(methodsDir(), false)) a.append(toJson(m));
        for (const Method& m : listMethods(labMethodsDir(), true)) a.append(toJson(m));
        return ok({{"methods", a}, {"folder", methodsDir()}, {"lab_folder", labMethodsDir()}});
    }
    const QString labDir = QFileInfo(labMethodsDir()).absoluteFilePath();
    auto inLab = [&](const QString& path) {
        const QString dir = QFileInfo(QFileInfo(path).absolutePath()).canonicalFilePath(),
                      lab = QFileInfo(labDir).canonicalFilePath();
        return (!dir.isEmpty() && dir == lab) || QDir::cleanPath(QFileInfo(path).absolutePath()) == QDir::cleanPath(labDir);
    };
    if (cmd == "method_save") {
        Method m;
        m.name = r["name"].toString().trimmed();
        m.note = r["note"].toString();
        m.savedBy = m_operator;
        {
            QMutexLocker l(&m_mutex);
            m.settings = m_settings.toJson();
            m.settings["zero_filling"] = m_ft.zeroFill;   // LibreIR's calculation: the user's to choose
            m.settings["apodization"] = m_ft.apodization;
            m.settings["phase"] = m_ft.phase;
        }
        const bool labSave = r["lab"].toBool() || (r.contains("path") && inLab(r["path"].toString()));
        if (!m_admin && !labSave)   // a user's own method: the user's settings only
            for (const QString& k : adminSettings()) m.settings.remove(k);
        if (m.name.isEmpty()) return err("method_save needs name=");
        QString path = r["path"].toString();
        if (path.isEmpty()) path = (r["lab"].toBool() ? labMethodsDir() : methodsDir()) + "/" + methodFileName(m.name);
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (inLab(path) && !m_admin) return err("lab methods are saved by the administrator");
        if (QFile::exists(path) && !r["replace"].toBool()) return err(QFileInfo(path).fileName() + " exists (replace=true to overwrite)");
        QString e;
        if (!saveMethod(path, m, &e)) return err(e);
        m.path = QFileInfo(path).absoluteFilePath();
        m.lab = inLab(path);
        {
            QMutexLocker l(&m_mutex);
            m_method = toJson(m);
            QJsonObject now = m_settings.toJson();   // the calculation included
            now["zero_filling"] = m_ft.zeroFill;
            now["apodization"] = m_ft.apodization;
            now["phase"] = m_ft.phase;
            m_method["settings"] = now;
        }
        emit event({{"kind", "method"}, {"action", "saved"}, {"name", m.name}, {"path", m.path}});
        emit stateChanged();
        return ok({{"method", toJson(m)}});
    }
    if (cmd == "method_import") {   // experiment files of the vendor software as lab methods
        if (!m_admin) return err("lab methods are saved by the administrator");
        Choices choices;
        {
            QMutexLocker l(&m_mutex);
            choices = m_choices;
        }
        QJsonArray done, notes;
        for (const QJsonValue& v : r["paths"].toArray()) {
            const QString file = v.toString();
            Method m;
            QStringList left;
            QString e;
            if (!readExperimentFile(file, choices, &m, &left, &e)) {
                notes.append(QFileInfo(file).fileName() + ": " + e);
                continue;
            }
            const QString path = labMethodsDir() + "/" + methodFileName(m.name);
            if (QFile::exists(path) && !r["replace"].toBool()) {
                notes.append(m.name + ": a lab method of that name exists (not replaced)");
                continue;
            }
            m.savedBy = m_operator;
            if (!saveMethod(path, m, &e)) {
                notes.append(m.name + ": " + e);
                continue;
            }
            done.append(m.name);
            if (!left.isEmpty()) notes.append(m.name + ": left out (not on this bench): " + left.join(", "));
        }
        emit event({{"kind", "method"}, {"action", "imported"}, {"count", done.size()}});
        emit stateChanged();
        return ok({{"imported", done}, {"notes", notes}});
    }
    // method_load
    QString path = r["path"].toString();
    if (path.isEmpty()) {
        const QString name = r["name"].toString();
        for (const QString& dir : {methodsDir(), labMethodsDir()})
            for (const Method& m : listMethods(dir, false))
                if (path.isEmpty() && (m.name.compare(name, Qt::CaseInsensitive) == 0 || QFileInfo(m.path).completeBaseName() == name))
                    path = m.path;
        if (path.isEmpty()) return err("no method " + name);
    }
    Method m;
    QString e;
    QStringList left;   // an experiment file's values this bench does not offer
    if (isExperimentFile(path)) {
        Choices choices;
        {
            QMutexLocker l(&m_mutex);
            choices = m_choices;
        }
        if (!readExperimentFile(path, choices, &m, &left, &e)) return err(e);
    } else if (!readMethod(path, &m, &e)) {
        return err(e);
    }
    m.lab = !isExperimentFile(path) && inLab(path);
    QJsonObject set = m.settings;
    set["cmd"] = "set";
    QStringList ignored;
    if (!m.lab && restricted())   // a user's own method: the administrator's settings stay as they are
        for (const QString& k : adminSettings())
            if (set.contains(k)) {
                set.remove(k);
                ignored << k;
            }
    const QJsonObject res = cmdSet(set, m.lab);
    if (!res["ok"].toBool()) return err(m.name + ": " + res["error"].toString());
    {
        QMutexLocker l(&m_mutex);
        m_method = toJson(m);
        QJsonObject applied = m_settings.toJson();   // as applied (anything missing from the file: as before)
        applied["zero_filling"] = m_ft.zeroFill;
        applied["apodization"] = m_ft.apodization;
        applied["phase"] = m_ft.phase;
        m_method["settings"] = applied;
    }
    emit event({{"kind", "method"}, {"action", "loaded"}, {"name", m.name}, {"path", m.path}});
    emit stateChanged();
    QJsonObject out{{"method", toJson(m)}, {"settings", res["settings"]}};
    QStringList notes;
    if (!ignored.isEmpty()) {
        out["ignored"] = QJsonArray::fromStringList(ignored);
        notes << "Settings set by the administrator were not changed: " + ignored.join(", ");
    }
    if (!left.isEmpty()) {
        out["left_out"] = QJsonArray::fromStringList(left);
        notes << "Not on this spectrometer, left as before: " + left.join(", ");
    }
    if (!notes.isEmpty()) out["note"] = notes.join(". ");
    return ok(out);
}

}  // namespace ir
