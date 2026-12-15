#pragma once
// Sally as a Bench: the board booted from the owner's files, then measurements in the vendor software's order
// (protocols/sally.md). Settings use LibreIR's units where the bench's lists allow (aperture in um, velocity in kHz,
// gain as a factor); the other lists keep the bench's own codes.
#include "core/bench.h"
#include "core/sally.h"

#include <QDateTime>
#include <QMutex>

namespace ir {

class SallyBench : public Bench {
public:
    QStringList operatorMessages() const { return m_messages; }   // the bench's messages during the last run
    SallyBench(std::unique_ptr<sally::Link> link, const sally::BoardFiles& files, TrafficLog* log);
    QString kind() const override { return QStringLiteral("sally"); }
    QString describe() const override { return m_link->describe(); }
    bool isSimulated() const override { return m_link->isSimulated(); }
    bool connectBench(QJsonObject* identity, QString* error) override;
    bool status(BenchStatus* st, QString* error) override;
    bool measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                 QByteArray* specFile, Spectrum* singleChannel, QString* error) override;
    bool checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                     QString* error) override;
    bool vacuum(int code, QString* error) override;
    Choices choices() const override { return m_choices; }
    bool validate(const ScanSettings& s, QString* why) const override;
    QStringList resolutions() const override;
    ScanSettings defaults() const override;
    bool hasVacuum() const override { return false; }   // not from LibreIR yet
    bool hasCheckSignal() const override { return true; }
    QStringList unusedSettings() const override;
    QList<double> phaseResolutions() const override;
    bool simSampleIn() const override;
    void setSimSample(bool in) override;
    // health: the fault texts since the connect or the start of the last run; checkHealth reads the messages (0xe1)
    QJsonObject healthReport() const override;
    bool checkHealth(QString* error) override { return readMessages(error); }
    void setSimFault(const QString& f) override;
    QString simFault() const override { return m_simFault; }

    // the blocks for one round, as the vendor software builds them (public for the tests)
    struct Round {
        QVector<sally::Param> params;
        QByteArray acquisition, processing;
        QByteArray display;   // check signal only: sent with tag 0x07 after the processing block
    };
    bool hasChanger() const;   // the set-up file has the sample changer
    Round checkRound(const ScanSettings& s) const;   // one check-signal cycle
    Round gainRound(const ScanSettings& s, bool sample) const;   // the automatic gain's one-scan search
    Round runRound(const ScanSettings& s, bool sample, int gainCode) const;
    struct Geometry {
        int points = 0, centre = 0, start = 0, ftSize = 0, phasePoints = 0, phaseFt = 0;
        int fringes = 0;        // acquisition +0x10: points per laser fringe counted (points / 2 with the full laser)
        int switchStart = 0, switchWidth = 0;   // the gain switch's window, in points (0 without a window)
    };
    // startBase: (ABP + 1) / 2 from the set-up file; step: laser fringes per two values (1: both zero crossings, a
    // wanted high limit above laser/2; 2: one value per fringe; 3: one per 1.5 fringes, a high limit up to laser/3)
    // above laser/2); switchWidth: the gain switch's window in points (0 = no gain switch)
    static Geometry geometry(double resolution, double phaseResolution, bool twoSided, double laser, int startBase = 7954,
                             int step = 2, int switchWidth = 0);
    bool fullLaser(const ScanSettings& s) const;   // the wanted high limit is above laser/2
    // the sampling step (geometry's step) for a wanted high limit: 1 above laser/2, 2 above laser/3, else 3 (XAS 2/4/6;
    // XAS 6 seen on the cable 12-15 with high limit 4000; finer steps were never seen, so never sent)
    int laserStep(const ScanSettings& s) const;
    static int interferogramPoints(double resolution, double laser);
    static int ftSize(int points);
    static int modeWord(const QString& mode);
    static QString gainMode(const QString& mode);
    static int autoGain(double peak, int listSize);   // -1: overloaded

protected:   // shared with SallyWireBench (sallywire.h): the lists and codes from the set-up file
    QString code(const QString& list, const QString& ours) const;   // LibreIR value -> bench code
    double laserFor(int channel) const { return m_laser.forChannel(channel); }
    bool round(const Round& r, bool gainSearch, bool sample, double* signal, QString* error);
    bool readCounters(qint32* first, QString* error);
    bool readMessages(QString* error);
    bool waitNotBusy(QString* error);   // 0xe1: kept for the run, noted in the traffic log
    QStringList m_messages;
    mutable QMutex m_healthMx;
    QStringList m_faults;         // the bench's fault texts as sent (health)
    QDateTime m_checked;
    bool m_newRun = false;        // a run started: its first report replaces the faults kept
    QString m_simFault = QStringLiteral("none");
    void clearFaults();
    std::unique_ptr<sally::Link> m_link;
    sally::Driver m_drv;
    sally::BoardFiles m_files;
    sally::LaserSetup m_laser;
    QMap<QString, sally::OptionList> m_lists;
    Choices m_choices;
    QMap<QString, QMap<QString, QString>> m_toBench;   // list -> LibreIR code -> bench code
    QString m_version;
    TrafficLog* m_log;
};

std::unique_ptr<Bench> makeSallyBench(const QString& host, double simTimeScale, TrafficLog* log, const QString& files,
                                      QString* error);

}  // namespace ir
