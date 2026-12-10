#pragma once
// The microscope's camera: a USB video camera (Qt Multimedia, when the program is built with it) or, with the
// simulator, a made-up sample that moves with the simulated stage. A crosshair marks the middle of the view.
// The live camera runs only while the view is shown.
#include <QImage>
#include <QJsonArray>
#include <QList>
#include <QPair>
#include <QWidget>

class QTimer;
class QMediaCaptureSession;
class QCamera;
class QVideoSink;

class CameraView : public QWidget {
    Q_OBJECT
public:
    explicit CameraView(QWidget* parent = nullptr);
    ~CameraView() override;
    // the cameras present: (id, description); "sim" is the simulated one
    static QList<QPair<QString, QString>> cameras();
    static bool liveSupported();
    // the Selene test: each camera's formats and one picture (after 2 s, for the exposure), saved as PNG in dir
    static QJsonArray probeAll(const QString& dir);
    void setSource(const QString& id);   // "" none, "sim", or a camera id
    QString source() const { return m_source; }
    void setStagePosition(double xUm, double yUm);   // the simulated picture follows it
    QImage image() const { return m_image; }
    void setPlaceholder(const QString& t) { m_placeholder = t; update(); }

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    void start();
    void stop();
    void renderSim();
    QString m_source, m_placeholder = QStringLiteral("No camera");   // none chosen: in Connect (administrator)
    QImage m_image;
    double m_x = 0, m_y = 0;
    QTimer* m_simTimer = nullptr;
    QMediaCaptureSession* m_capture = nullptr;
    QCamera* m_camera = nullptr;
    QVideoSink* m_sink = nullptr;
};
