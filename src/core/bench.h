#pragma once
// One bench as Session drives it. Harry (HTTP) and Sally (the interface board over its link) each implement it; the
// settings are the same ScanSettings, with each bench's own codes in the lists it offers (choices()).
#include "core/harry.h"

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
    virtual Choices choices() const = 0;                       // what to offer, per list
    virtual bool validate(const ScanSettings& s, QString* why) const = 0;
    virtual QStringList resolutions() const = 0;
    virtual ScanSettings defaults() const { return ScanSettings(); }
    virtual bool hasVacuum() const { return true; }        // vent/evacuate and their states
    virtual bool hasCheckSignal() const { return true; }
    virtual QList<double> phaseResolutions() const { return {16, 32}; }
    virtual QStringList unusedSettings() const {
        return {"sample_position", "background_position", "gain_switch", "gain_switch_width", "phase_correction"};
    }   // settings this bench does not take (not shown)
    // the simulated sample in the beam (simulators only)
    virtual bool simSampleIn() const { return false; }
    virtual void setSimSample(bool) {}
};

// Harry: the HTTP driver and its simulator
class HarryBench : public Bench {
public:
    HarryBench(const QString& host, double simTimeScale, TrafficLog* log);
    QString kind() const override { return QStringLiteral("harry"); }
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
    Choices choices() const override { return harry::offeredChoices(m_driver->choices()); }
    bool validate(const ScanSettings& s, QString* why) const override { return harry::validate(s, why); }
    QStringList resolutions() const override { return harry::resolutions(); }
    bool simSampleIn() const override { return m_sim && m_sim->sampleIn(); }
    void setSimSample(bool in) override { if (m_sim) m_sim->setSample(in); }

private:
    std::shared_ptr<HarrySimulator> m_sim;
    std::unique_ptr<HttpTransport> m_io;
    std::unique_ptr<HarryDriver> m_driver;
};

// A bench from a connect request's host: "sim" (simulated Harry), "sally-sim" (simulated Sally), else Harry's address
std::unique_ptr<Bench> makeBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& sallyFiles,
                                 QString* error);

}  // namespace ir
