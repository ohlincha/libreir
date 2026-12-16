#pragma once
// Sally through the link adapter, version 2 (firmware/link-adapter): LibreIR does the work of the PC's old interface
// card. The cable carries the bench's text dialogue and the raw detector values (protocols/sally.md, "On the wire" and
// "Whole session with the link sniffer"):
//
//   start-up   B3; 88 -> "1"; D8 -> D8; E0; B0 -> "TC VSN ..."; then the command CHK501=0
//   command    C8 text 0D; the bench's 00 once done (up to ~20 s for mechanical ones); A8;
//              then STA 0D status 0D [ANS 0D reply 0D]
//   a run      TST until TST0 twice; the settings that changed; SNR (the changer); SCM if changed; GNS / SGP+SGW again
//              if they were sent; RDY; SCL if the bench has another; TBW
//   scans      E0 78 starts scanning (forward-backward: a forward and a backward scan per E0 78), E0 stops; each scan
//              is 2 SCL signed 16-bit values (full laser: two values per fringe)
//   the end    E0; after scans longer than 2000 fringes LSO and SCL=2000
//
// Only commands the vendor software was seen to send on the cable. Their values for the other acquisition modes, the
// half laser range and the automatic gain's search come from what it gave the interface card (protocols/sally.md),
// whose recorded cases match the cable's (SCM 3/4, XAS 2). Settings and their codes come from the owner's set-up
// file (SallyBench, whose lists, codes and geometry this class reuses).
#include "core/sallybench.h"

#include <QSet>
#include <QElapsedTimer>
#include <QMap>
#include <QVector>
#include <atomic>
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
    // n bytes from the bench, each within timeoutMs of the one before; false if they do not all come (timedOut set
    // then; else the link itself failed). The bytes taken before a failure are lost.
    virtual bool receive(int n, QByteArray* out, int timeoutMs, QString* error, bool* timedOut = nullptr) = 0;
    virtual bool waiting(int* n, QString* error) = 0;   // bytes received and not yet taken
    virtual bool clear(QString* error) = 0;             // forget the bytes waiting (and the adapter's error counts)
    virtual bool pinVolts(int pin, double* volts, QString* error) = 0;   // cable pin 8 or 9 (adapter only)
    virtual QString describe() const = 0;
    virtual bool isSimulated() const = 0;
    virtual void close() {}   // let go of the port (a new connection opens it again)
    // bytes broken or lost on the cable since the adapter started (it counts them; 0 if it cannot)
    virtual bool faults(quint64* n, QString*) {
        *n = 0;
        return true;
    }
};

// The link adapter's USB frames (firmware/link-adapter/main.c)
class AdapterWire : public Wire {
public:
    explicit AdapterWire(const QString& portName);
    ~AdapterWire() override;
    bool open(QString* error);   // the port, then the adapter's name and version
    bool send(const QByteArray& bytes, QString* error) override;
    bool receive(int n, QByteArray* out, int timeoutMs, QString* error, bool* timedOut = nullptr) override;
    bool waiting(int* n, QString* error) override;
    bool clear(QString* error) override;
    bool pinVolts(int pin, double* volts, QString* error) override;
    QString describe() const override;
    bool isSimulated() const override { return false; }
    void close() override;
    bool faults(quint64* n, QString* error) override;
    bool errorCounts(quint32 counts[4], QString* error);   // broken bytes, lost, stray and late acknowledgements
    static QStringList adapters();                         // USB serial ports

private:
    // one frame; hostWaitMs: how long the answer may take; replyLen: bytes after a status 0 (-1: 'V')
    bool frame(char cmd, const QByteArray& payload, int hostWaitMs, int replyLen, QByteArray* reply, int* status,
               QString* error);
    bool readExactly(int n, QByteArray* out, int timeoutMs);
    QString m_name, m_version;
    std::unique_ptr<QSerialPort> m_port;
    bool m_lost = false;   // an answer did not come whole: the USB stream is out of step until reopened
};

// A simulated bench on the wire: the recorded dialogue (unknown commands refused), and interferograms with a
// centreburst (a sample's bands when the simulated sample is in), the gain and the gain switch applied. Times scaled
// by timeScale (1 = real time, 0 = at once).
class WireSimulator : public Wire {
public:
    explicit WireSimulator(double timeScale = 1.0, double laser = 15798.0);
    bool send(const QByteArray& bytes, QString* error) override;
    bool receive(int n, QByteArray* out, int timeoutMs, QString* error, bool* timedOut = nullptr) override;
    bool waiting(int* n, QString* error) override;
    bool clear(QString* error) override;
    bool pinVolts(int pin, double* volts, QString* error) override;
    QString describe() const override { return QStringLiteral("simulated bench"); }
    bool isSimulated() const override { return true; }
    void setSample(bool in) { m_sample = in; }
    bool sampleIn() const { return m_sample; }
    void setStartBase(int base) { m_base = base; }   // the set-up file's (ABP + 1) / 2: where scans put the centreburst
    void setStray(bool on) { m_stray = on; }         // a 0xff after each scan's end (as once recorded)
    void setFault14(const QString& key) { m_fault14 = key; }   // tests: this setting is answered "KEY 14" (bench fault)
    void setScanCut(int percent) { m_cut = percent; }   // tests: scans stop after this share of their values (0: none come; 100: whole)
    QMap<QString, QString> settings() const { return m_params; }   // what the bench was told (tests)
    QStringList commands() const { return m_commands; }            // every command text, in order (tests)
    QByteArray bytesSent() const { return m_sent; }                // every byte outside commands and their C8/A8 (tests)
    int scansStarted() const { return m_scansStarted; }

private:
    struct Chunk {
        QByteArray bytes;
        qint64 readyMs;   // the simulated time at which the whole chunk has arrived
    };
    QString m_fault14;
    qint64 now() const { return m_clock.elapsed(); }
    void queue(const QByteArray& b, double delayMs);
    void command(const QString& text);
    QByteArray scan(bool backward);
    void startScans();
    double m_scale;
    double m_laser;
    QElapsedTimer m_clock;
    std::deque<Chunk> m_chunks;
    QByteArray m_cmd, m_sent;
    bool m_inCommand = false, m_pendingE0 = false;
    QByteArray m_pendingReply;
    QMap<QString, QString> m_params;
    QStringList m_commands;
    std::atomic_bool m_sample{false};
    bool m_stray = false;
    int m_cut = 100;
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
    bool validate(const ScanSettings& s, QString* why) const override;
    bool simSampleIn() const override;
    void setSimSample(bool in) override;
    QJsonObject healthReport() const override;
    bool checkHealth(QString* error) override;
    void setSimFault(const QString& f) override;   // simulator: the old board's fault texts, for the health display

    // what a run sends as named settings (public for the tests): the whole set; prepare() sends what changed
    QVector<QPair<QString, QString>> setup(const ScanSettings& s, bool sample, int gainCode) const;
    QVector<QPair<QString, QString>> checkSetup(const ScanSettings& s) const;
    // the single channel from co-added forward and backward sweeps (backward empty: one sweep); zpd: the forward
    // sweep's nominal zero path difference (-1: its largest point); gain: the amplifier's factor, divided out
    static bool transform(const QVector<double>& forward, const QVector<double>& backward, double laser, int step,
                          int zpd, double gain, const ScanSettings& s, const FtOptions& ft, Spectrum* out, QString* error);
    // the gain switch: where a sweep's values jump by about the factor at the window's edges, the values outside
    // it are divided by the factor (the direction is checked on the data; returns the ratio found, 0 if none)
    // (the wings are amplified, as on FTIR benches; DC removed first; a step at either edge counts)
    static double undoGainSwitch(QVector<double>* sweep, int windowStart, int windowWidth, double factor);

private:
    bool command(const QString& text, QString* answer, QString* error, int waitMs = 60000);
    bool startUp(QString* error);
    bool tst(QString* error);   // TST until it answers TST0 twice in a row, as the vendor software
    bool gainSearch(const ScanSettings& s, bool sample, int* gainCode, QString* error);   // automatic gain
    bool prepare(const QVector<QPair<QString, QString>>& want, QString* error);
    bool put(const QString& key, const QString& value, QString* error);
    bool readScan(int values, QVector<qint16>* out, int timeoutMs, QString* error);
    bool endScans(bool longScans, QString* error);   // E0; LSO and SCL=2000 after scans longer than 2000 fringes
    bool drain(int quietMs, QString* error);
    void lost(const QString& why);   // the bench's state is not known any more: connect again
    // a plain message for the window (what happened, what to do); the technical detail to the traffic log
    bool failLog(QString* error, const QString& plain, const QString& detail);
    int switchFactor() const;
    // the gain switch on both sweeps the same way: as found, or as found before when this run cannot tell
    double applyGainSwitch(QVector<double>* f, QVector<double>* b, int start, int width, int values);
    int m_switchSeen = 0;   // 1: the bench was seen amplifying the wings, -1: seen not to, 0: not known yet
    std::unique_ptr<sally::Wire> m_wire;
    QMap<QString, QString> m_sent;   // the bench's settings as last confirmed
    bool m_unconfirmed = false;      // a setting not confirmed: sent again next time
    bool m_halted = false;           // the bench answered status 14: send nothing until reconnected after a power cycle
    static inline QSet<QString> m_greeted;   // links given the start-up exchange since this program started
    QString m_benchVersion, m_check;
    QStringList m_answers;           // guarded by m_healthMx: self-test answers and refused settings
    QString m_simFaultText;          // guarded by m_healthMx
    bool m_started = false;
};

}  // namespace ir
