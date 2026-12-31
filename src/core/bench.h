#pragma once
// One bench as Session drives it. Harry (HTTP) and Sally (the interface board over its link) each implement it; the
// settings are the same ScanSettings, with each bench's own codes in the lists it offers (choices()).
#include "core/harry.h"
#include "core/alfie.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <atomic>
#include <memory>

namespace ir {

class TrafficLog;

class Bench {
public:
    virtual ~Bench() = default;
    using Run = HarryDriver::Run;
    using Progress = HarryDriver::Progress;
    using Preview = HarryDriver::Preview;

    virtual QString kind() const = 0;   // "harry", "sally"
    virtual QString describe() const = 0;
    virtual bool isSimulated() const = 0;
    virtual bool connectBench(QJsonObject* identity, QString* error) = 0;
    virtual bool status(BenchStatus* st, QString* error) = 0;
    virtual bool measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                         QByteArray* specFile, Spectrum* singleChannel, QString* error) = 0;
    virtual bool checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                             QString* error) = 0;
    virtual bool vacuum(int code, QString* error) = 0;
    // an IR microscope on the bench (Selene's Eos): switches and reads, see harry::microscopeRequest
    virtual bool hasMicroscope() const { return false; }
    virtual bool microscope(const QString& what, QString* answer, QString* error) {
        Q_UNUSED(what); Q_UNUSED(answer);
        if (error) *error = QStringLiteral("no microscope on this bench");
        return false;
    }
    // the administrator's command line: one bench command, its answer as text (benches that take text commands)
    virtual bool hasDirectCommand() const { return false; }
    virtual bool directCommand(const QString& command, QString* answer, QString* error) {
        Q_UNUSED(command); Q_UNUSED(answer);
        if (error) *error = QStringLiteral("this bench takes no direct commands");
        return false;
    }
    virtual Choices choices() const = 0;                       // what to offer, per list
    virtual bool validate(const ScanSettings& s, QString* why) const = 0;
    virtual QStringList resolutions() const = 0;
    virtual ScanSettings defaults() const { return ScanSettings(); }
    virtual bool hasVacuum() const { return true; }        // vent/evacuate and their states
    virtual bool hasCheckSignal() const { return true; }
    virtual QList<double> phaseResolutions() const { return {16, 32}; }
    virtual void fit(ScanSettings*) const {}   // settings the bench does not have, back to its defaults (before validate)
    // a polystyrene film in the bench's own filter wheel: the filter codes for the empty beam and the film
    virtual bool hasFilmCheck() const { return false; }
    // the bench's last pages, whole, for a report when something is not as expected (name -> bytes; empty: none kept)
    virtual QMap<QString, QByteArray> pages() const { return {}; }
    virtual void forgetPages() {}
    virtual void setMemory(const QString&) {}          // the file in which runs not brought to rest are remembered
    virtual QString takeNotice() { return {}; }        // for the operator, once
    virtual QMap<QString, QByteArray> takeScans() { return {}; }   // the last run's raw scans, for a bench that gives them singly
    virtual QStringList unusedSettings() const {
        return {"sample_position", "background_position", "gain_switch", "gain_switch_width", "phase_correction", "channel"};
    }   // settings this bench does not take (not shown)
    // the simulated sample in the beam (simulators only)
    virtual bool simSampleIn() const { return false; }
    virtual void setSimSample(bool) {}
    // health (core/health.h): what the bench last reported about its parts; checkHealth reads it again
    virtual QJsonObject healthReport() const { return {}; }
    virtual bool checkHealth(QString* error) { Q_UNUSED(error); return true; }
    // the simulator's fault: "none", "warning", "error" (simulators only)
    virtual void setSimFault(const QString&) {}
    virtual QString simFault() const { return QStringLiteral("none"); }
};

// Harry, Selene and Alfie: the HTTP driver and its simulator
class HarryBench : public Bench {
public:
    HarryBench(const QString& host, double simTimeScale, TrafficLog* log, BenchModel model = BenchModel::Harry);
    QString kind() const override { return m_model == BenchModel::Alfie ? alfie::kKey : m_model == BenchModel::Selene ? QStringLiteral("selene") : QStringLiteral("harry"); }
    QString describe() const override { return m_io->describe(); }
    bool isSimulated() const override { return m_io->isSimulated(); }
    bool connectBench(QJsonObject* identity, QString* error) override { return m_driver->connectBench(identity, error); }
    bool status(BenchStatus* st, QString* error) override { return m_driver->status(st, error); }
    bool measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                 QByteArray* specFile, Spectrum* sc, QString* error) override {
        return m_driver->measure(s, run, progress, stop, specFile, sc, error);
    }
    bool checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                     QString* error) override {
        return m_driver->checkSignal(s, preview, stop, count, error);
    }
    bool vacuum(int code, QString* error) override { return m_driver->vacuum(code, error); }
    bool hasMicroscope() const override { return m_model == BenchModel::Selene; }
    bool microscope(const QString& what, QString* answer, QString* error) override {
        return m_driver->microscope(what, answer, error);
    }
    bool hasDirectCommand() const override { return m_model != BenchModel::Alfie; }   // not before its command form is seen there
    bool directCommand(const QString& command, QString* answer, QString* error) override {
        return m_driver->directCommand(command, answer, error);
    }
    Choices choices() const override { return harry::offeredChoices(m_driver->choices(), m_model); }
    bool validate(const ScanSettings& s, QString* why) const override { return harry::validate(s, why, m_model); }
    QStringList resolutions() const override { return harry::resolutions(m_model); }
    ScanSettings defaults() const override { return harry::defaults(m_model); }
    bool hasVacuum() const override { return m_model == BenchModel::Harry; }
    bool hasCheckSignal() const override { return m_model != BenchModel::Selene; }   // not seen there
    void fit(ScanSettings* s) const override { if (m_model == BenchModel::Alfie) alfie::fit(s); }
    bool hasFilmCheck() const override { return m_driver->hasFilm(); }
    QMap<QString, QByteArray> pages() const override { return m_driver->pages(); }
    void forgetPages() override { m_driver->forgetPages(); }
    void setMemory(const QString& file) override { if (!isSimulated()) m_driver->setMemory(file); }
    QString takeNotice() override { return m_driver->takeNotice(); }
    QMap<QString, QByteArray> takeScans() override { return m_driver->takeScans(); }
    QStringList unusedSettings() const override {
        if (m_model == BenchModel::Alfie) return alfie::unusedSettings();
        QStringList u{"sample_position", "background_position", "gain_switch", "gain_switch_width", "phase_correction"};
        if (m_model == BenchModel::Harry) u << "channel";
        else u << "detector";   // Selene: set with the beam (sample compartment or microscope), not on its own
        return u;
    }
    bool simSampleIn() const override { return m_sim && m_sim->sampleIn(); }
    void setSimSample(bool in) override { if (m_sim) m_sim->setSample(in); }
    QJsonObject healthReport() const override { return m_driver->healthReport(); }
    bool checkHealth(QString* error) override { return m_driver->checkHealth(error); }
    void setSimFault(const QString& f) override { if (m_sim) m_sim->setFault(f); }
    QString simFault() const override { return m_sim ? m_sim->fault() : QStringLiteral("none"); }

private:
    BenchModel m_model;
    std::shared_ptr<HarrySimulator> m_sim;
    std::unique_ptr<HttpTransport> m_io;
    std::unique_ptr<HarryDriver> m_driver;
};

// The connect to host runs a simulator (no network): "sim...", "...-sim" (the connect's and the start-up probe's one test)
bool isSimulatedHost(const QString& host);

// A bench from a connect request's host: "sim" (simulated Harry), "sally-sim" (simulated Sally), "selene-sim"
// (simulated Selene), "selene@<address>" (Selene), "alfie-sim", "alfie@<address>" likewise, else Harry's address
std::unique_ptr<Bench> makeBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& sallyFiles,
                                 QString* error);

}  // namespace ir
