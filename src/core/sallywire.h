#pragma once
// Sally through the link adapter, version 2 (firmware/link-adapter): LibreIR does the work of the PC's old interface
// card. The cable carries the bench's text dialogue and the raw detector values (protocols/sally.md, "On the wire" and
// "Whole session with the link sniffer"):
//
//   start-up   B3; 88 -> "1"; D8 -> D8; E0; B0 -> "TC VSN ..."; then the command CHK501=0
//   command    C8 text 0D; the bench's 00 once done (up to ~20 s for mechanical ones); A8;
//              then STA 0D status 0D [ANS 0D reply 0D]
//   scans      after RDY, SCL=n and TBW: E0 78 starts scanning (forward-backward modes: two scans per E0 78), E0
//              stops; each scan is SCL (half laser: one value per fringe) or 2 SCL (full laser) signed 16-bit values
//   the end    E0, LSO, SCL=2000
//
// Only commands and values the vendor software was seen to send. Settings and their codes come from the owner's
// set-up file, as for the board protocol (SallyBench, whose lists, codes and geometry this class reuses).
#include "core/sallybench.h"

#include <QElapsedTimer>
#include <QMap>
#include <QVector>
#include <deque>
#include <functional>
#include <memory>

class QSerialPort;

namespace ir {
namespace sally {

// The bytes on Sally's cable, as the link adapter (or the simulator) carries them.
class Wire {
public:
    virtual ~Wire() = default;
    virtual bool send(const QByteArray& bytes, QString* error) = 0;   // each byte acknowledged by the bench
    // n bytes from the bench; false if they do not all come (timeoutMs after the last byte); the bytes that did come
    // stay waiting
    virtual bool receive(int n, QByteArray* out, int timeoutMs, QString* error) = 0;
    virtual bool waiting(int* n, QString* error) = 0;   // bytes received and not yet taken
    virtual bool clear(QString* error) = 0;             // forget the bytes waiting
    virtual bool pinVolts(int pin, double* volts, QString* error) = 0;   // cable pin 8 or 9 (adapter only)
    virtual QString describe() const = 0;
    virtual bool isSimulated() const = 0;
};

// The link adapter's USB frames (firmware/link-adapter/main.c)
class AdapterWire : public Wire {
public:
    explicit AdapterWire(const QString& portName);
    ~AdapterWire() override;
    bool open(QString* error);   // the port, then the adapter's name and version
    bool send(const QByteArray& bytes, QString* error) override;
    bool receive(int n, QByteArray* out, int timeoutMs, QString* error) override;
    bool waiting(int* n, QString* error) override;
    bool clear(QString* error) override;
    bool pinVolts(int pin, double* volts, QString* error) override;
    QString describe() const override;
    bool isSimulated() const override { return false; }
    bool errorCounts(quint32 counts[4], QString* error);   // broken bytes, lost, stray and late acknowledgements
    static QStringList adapters();                         // USB serial ports

private:
    bool frame(char cmd, const QByteArray& payload, int timeoutMs, int replyLen, QByteArray* reply, int* status,
               QString* error);
    bool readExactly(int n, QByteArray* out, int timeoutMs);
    QString m_name, m_version;
    std::unique_ptr<QSerialPort> m_port;
};

// A simulated bench on the wire: the recorded dialogue, and interferograms with a centreburst (a sample's bands when
// the simulated sample is in). Times scaled by timeScale (1 = real time).
class WireSimulator : public Wire {
public:
    explicit WireSimulator(double timeScale = 1.0, double laser = 15798.0);
    bool send(const QByteArray& bytes, QString* error) override;
    bool receive(int n, QByteArray* out, int timeoutMs, QString* error) override;
    bool waiting(int* n, QString* error) override;
    bool clear(QString* error) override;
    bool pinVolts(int pin, double* volts, QString* error) override;
    QString describe() const override { return QStringLiteral("simulated bench"); }
    bool isSimulated() const override { return true; }
    void setSample(bool in) { m_sample = in; }
    void setStartBase(int base) { m_base = base; }   // the set-up file's (ABP + 1) / 2: where scans put the centreburst
    bool sampleIn() const { return m_sample; }
    QMap<QString, QString> settings() const { return m_params; }   // what the bench was told (tests)
    QStringList commands() const { return m_commands; }            // every command text, in order (tests)
    int scansStarted() const { return m_scansStarted; }

private:
    struct Chunk {
        QByteArray bytes;
        qint64 readyMs;   // the simulated time at which the whole chunk has arrived
    };
    qint64 now() const { return m_clock.elapsed(); }
    void queue(const QByteArray& b, double delayMs);
    void command(const QString& text);
    QByteArray scan(bool backward);
    void startScans();
    double m_scale;
    double m_laser;
    QElapsedTimer m_clock;
    std::deque<Chunk> m_chunks;
    QByteArray m_cmd;
    bool m_inCommand = false;
    QByteArray m_pendingReply;
    QMap<QString, QString> m_params;
    QStringList m_commands;
    bool m_sample = false;
    int m_base = 8097;
    int m_scansStarted = 0;
    quint32 m_noise = 12345;
    QMap<QString, QVector<float>> m_ifgCache;
};

}  // namespace sally

class SallyWireBench : public SallyBench {
public:
    SallyWireBench(std::unique_ptr<sally::Wire> wire, const sally::BoardFiles& files, TrafficLog* log);
    QString describe() const override { return m_wire->describe(); }
    bool isSimulated() const override { return m_wire->isSimulated(); }
    bool connectBench(QJsonObject* identity, QString* error) override;
    bool status(BenchStatus* st, QString* error) override;
    bool measure(const ScanSettings& s, const Run& run, const Progress& progress, const std::atomic_bool& stop,
                 QByteArray* specFile, Spectrum* singleChannel, QString* error) override;
    bool checkSignal(const ScanSettings& s, const Preview& preview, const std::atomic_bool& stop, int count,
                     QString* error) override;
    bool hasDirectCommand() const override { return false; }
    // Sally's own experiment (the lab's): double sided forward-backward, 4 cm-1, phase resolution 32, 8 scans,
    // 4000-400 cm-1, high limit 8000, fixed gain x8, low pass 16 kHz, gain switch with a 350-point window
    ScanSettings defaults() const override;
    bool validate(const ScanSettings& s, QString* why) const override;   // also: a fixed gain (no automatic gain yet)
    bool simSampleIn() const override;
    void setSimSample(bool in) override;
    QJsonObject healthReport() const override;
    bool checkHealth(QString* error) override;
    void setSimFault(const QString& f) override;   // simulator: the old board's fault texts, for the health display

    // one text command; answer: the reply after ANS (empty if none); status: the bench's status after STA ("00" ok)
    bool command(const QString& text, QString* answer, QString* error, int waitMs = 60000);
    // what a measurement sends as named settings, in the vendor software's order (public for the tests)
    QVector<QPair<QString, QString>> setup(const ScanSettings& s, bool sample, int gainCode) const;
    QVector<QPair<QString, QString>> checkSetup(const ScanSettings& s) const;
    int valuesPerScan(const QMap<QString, QString>& sent) const;   // from SCL and XAS
    // the single channel from co-added forward and backward sweeps (backward empty: one sweep)
    static bool transform(const QVector<double>& forward, const QVector<double>& backward, double laser, bool fullLaser,
                          const ScanSettings& s, const FtOptions& ft, Spectrum* out, QString* error);

private:
    bool startUp(QString* error);
    bool tst(QString* error);   // TST until it answers TST0 twice in a row, as the vendor software
    bool sendSettings(const QVector<QPair<QString, QString>>& list, bool force, QString* error);
    bool readScan(int values, QVector<qint16>* out, int timeoutMs, QString* error);
    bool endScans(QString* error);   // E0, LSO, SCL=2000
    bool drain(int quietMs, QString* error);
    double valueRate(const QString& velocityCode) const;   // values per second at this velocity (full laser)
    std::unique_ptr<sally::Wire> m_wire;
    QMap<QString, QString> m_sent;   // the bench's settings as last sent
    QString m_benchVersion, m_check;
    QStringList m_answers;           // the last run's TST answers and command statuses that were not 00
    bool m_started = false;
    QString m_simFaultText;
};

}  // namespace ir
