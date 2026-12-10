#pragma once
// The Selene test: one unattended run on Selene's PC that tries everything LibreIR does with the bench, the
// microscope, its stage and its camera, and saves one report file to send back (the operator starts it once; the
// run takes about 5 minutes). Only requests LibreIR already sends are used (the bench's allowlist, the stage's
// allowlist); stage moves only when allowed, by at most the step chosen, and back to where it started.
//
// Report: <out>/LibreIR-Selene-test-<date-time>.json (written after every step, so a crash keeps what was done)
// and a short .txt summary next to it. Camera pictures are in the report (JPEG, base64) and saved as PNG.
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <functional>

namespace ir {

class Session;

struct SeleneTestOptions {
    QString host = QStringLiteral("10.10.0.1");   // "selene-sim": the simulator (and the simulated stage)
    QString stagePort;                            // "" find it; "none" skip the stage
    bool stageMoves = false;                      // the stage may move (step, then back)
    double stepUm = 1000;
    bool cooled = false;                          // the microscope detector is cooled: measure with it too
    bool buttons = false;                         // someone presses the microscope's buttons when asked
    QString outDir;
};

class SeleneTest : public QObject {
    Q_OBJECT
public:
    explicit SeleneTest(const SeleneTestOptions& o, QObject* parent = nullptr);
    ~SeleneTest() override;
    // the camera part (the window has the camera): list the cameras and take one picture from each
    // returns [{name, id, formats:[...], picture: base64 JPEG, png: path, error}]
    std::function<QJsonArray(const QString& outDir)> camera;
    bool run();                 // the whole test; true if it got to the end (steps may have failed)
    void cancel() { m_cancel = true; }
    QString reportPath() const { return m_path; }
    QString summary() const;

signals:
    void line(const QString& text);             // progress, for the operator
    void prompt(const QString& text, int seconds);   // ask the operator to do something now (empty: done)

private:
    using Step = std::function<bool(QJsonObject* data, QString* detail)>;
    bool step(const QString& name, const Step& f);
    void save();
    void pause(int ms);
    QJsonObject cmd(const QJsonObject& r, bool wait = true);
    bool benchSteps();
    bool microscopeSteps();
    bool buttonSteps();
    bool measureStep(const QString& name, int channel, int detector);
    QString findStagePort(QJsonObject* data);
    bool stageSteps(const QString& port);
    bool waitStage(double x, double y, int timeoutMs, double* seconds);

    SeleneTestOptions m_o;
    Session* m_s = nullptr;
    QJsonObject m_report;
    QJsonArray m_steps;
    QString m_path;
    bool m_cancel = false, m_bench = false;
};

}  // namespace ir
