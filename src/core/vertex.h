#pragma once
// Bruker VERTEX 80v over Ethernet: plain HTTP/1.0 to the bench's own web server ("MicroWeb/1.0", 10.10.0.1:80),
// as OPUS does it (protocols/bruker-vertex-80v.md; recorded 2026-12-01 with a mirrored switch port).
//
//   connect:  opuslinks.htm, cfg.htm?UTC=..&TIZ=..&DAL=0&IAM=.., msg.htm, opt_comp.htm, diag.htm,
//             cmd.htm?WRK=8&UNI=ITC%3d1
//   status:   stat.htm (an HTML table: MSTCO state SET/SCN/IDL..., SCAN, SRSC rest scans, DAFI result file,
//             pressures and vacuum states), polled every ~2.3 s by OPUS
//   measure:  cmd.htm?WRK=1&... (the bench answers "Call stat.htm"), poll stat.htm until idle, then GET the result
//             file named in DAFI (w<N>.0: an OPUS file with the interferogram); the spectrum is computed on the PC
//   stop:     cmd.htm?WRK=8&BRK=2 (OPUS's Stop). Never BRK=1 (OPUS's Abort): it crashed OPUS.
//   vacuum:   cmd.htm?WRK=8&UNI=VAC%3d<n>: 1 evacuate bench, 2 vent bench, 4 evacuate sample room, 5 vent it
//
// Every request goes through vertex::checkRequest (forms OPUS was seen to send) right before it is sent.
#include "core/opus.h"
#include "core/spectrum.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QMap>
#include <atomic>
#include <functional>
#include <memory>

namespace ir {

class TrafficLog;

// ---- transport: one GET, one answer (the bench closes the connection: HTTP/1.0)
class HttpTransport {
public:
    virtual ~HttpTransport() = default;
    virtual bool get(const QString& pathAndQuery, QByteArray* body, QString* contentType, int timeoutMs, QString* error) = 0;
    virtual QString describe() const = 0;
    virtual bool isSimulated() const { return false; }
    void setLog(TrafficLog* log) { m_log = log; }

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

// ---- the scan settings LibreIR may send (values within those OPUS was seen to send, or marked as not yet seen)
struct ScanSettings {
    double resolution = 4;   // cm-1 (RES): 4 and 2 seen
    int scans = 10;          // NSS: 10 and 20 seen; also 1 (preview)
    int apertureUm = 8000;   // APT in um: 8000 (8 mm) and 4000 (4 mm) seen
    double low = 400, high = 4000;   // the range LibreIR computes (cm-1); OPUS's default 400-4000
    QJsonObject toJson() const;
    static ScanSettings fromJson(const QJsonObject& o, const ScanSettings& base);
};

namespace vertex {
bool checkRequest(const QString& pathAndQuery, QString* why);
QString measureRequest(const ScanSettings& s);   // the WRK=1 request, parameters in OPUS's order
QMap<QString, QString> parseStatus(const QByteArray& html);   // stat.htm: ID -> value
QString instrumentName(const QByteArray& opuslinks);          // "VERTEX 80V SN_356"
QJsonObject parseDiagnostics(const QByteArray& html);   // /diag.htm: function -> OK / not OK
QStringList resolutions();                                    // offered: 4, 2 (seen)
QList<int> apertures();                                       // offered: 8000, 4000 um (seen)
}  // namespace vertex

struct BenchStatus {
    QString state;               // MSTCO: IDL idle, SET setting up, SCN scanning, SFW, BSY ...
    int scan = 0, restScans = 0;
    double restTime = 0;
    QString resultFile, intermediateFile;   // DAFI, IMDAFI
    int error = 0;               // NERR (a counter)
    double pressureBench = NAN, pressureSample = NAN;   // hPa (PRESIC, PRESSM)
    int vacuumBench = -1, vacuumSample = -1;            // STPRESIC/STPRESSM: 1 vented, 2 evacuated, +0x100 changing
    int flaps = -1;              // STFLAPS: 1 open (bench and sample room joined), 0 closed
    QJsonObject toJson() const;
};
QString vacuumText(int code);    // "vented", "evacuated", "venting…", "evacuating…"

class VertexDriver {
public:
    explicit VertexDriver(HttpTransport* io) : m_io(io) {}
    bool connectBench(QJsonObject* identity, QString* error);
    bool status(BenchStatus* st, QString* error);
    using Progress = std::function<void(int done, int total, const BenchStatus&)>;
    // One measurement (background or sample: the bench does the same; OPUS keeps them apart). Returns the result
    // file's bytes (an OPUS file) and the single channel computed from it.
    bool measure(const ScanSettings& s, const Progress& progress, const std::atomic_bool& stop, QByteArray* opusFile,
                 Spectrum* singleChannel, QString* error);
    bool stopScan(QString* error);
    bool vacuum(int code, QString* error);   // 1, 2, 4, 5 (see above)

private:
    bool req(const QString& pq, QByteArray* body, QString* error, int timeoutMs = 8000, QString* type = nullptr);
    HttpTransport* m_io;
};

// ---- the simulator: a bench that answers like the recorded one, with synthetic interferograms
class VertexSimulator {
public:
    VertexSimulator();
    QByteArray handle(const QString& pathAndQuery, QString* contentType, int* status);
    void setTimeScale(double s) { m_scale = s > 0 ? s : 1e-6; }
    void setSample(bool in) { m_sample = in; }
    bool sampleIn() const { return m_sample; }
    // emulating for OPUS: its sample runs ask for progress files (DDM=1), its backgrounds do not; the film follows that
    void setSampleFollowsDdm(bool on) { m_sampleFollowsDdm = on; }

private:
    double now() const { return m_clock.elapsed() / 1000.0 / m_scale; }
    QByteArray statPage();
    QByteArray resultFile(int n);
    void keepFile(int n, const ScanSettings& s, int kind);
    void advanceVacuum();
    QElapsedTimer m_clock;
    double m_scale = 1;
    bool m_sample = false;
    bool m_sampleFollowsDdm = false;
    // measurement
    bool m_measuring = false;
    bool m_preview = false;    // WRK=3 (OPUS's live preview): the result is a<N>.0
    bool m_progress = false;   // DDM=1: progress files d<N>.0 about every 2 scans
    double m_measStart = 0, m_measDur = 0;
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
};

class SimHttpTransport : public HttpTransport {
public:
    explicit SimHttpTransport(std::shared_ptr<VertexSimulator> sim) : m_sim(std::move(sim)) {}
    bool get(const QString& pathAndQuery, QByteArray* body, QString* contentType, int timeoutMs, QString* error) override;
    QString describe() const override { return QStringLiteral("simulated VERTEX 80V"); }
    bool isSimulated() const override { return true; }
    VertexSimulator* simulator() { return m_sim.get(); }

private:
    std::shared_ptr<VertexSimulator> m_sim;
};

}  // namespace ir
