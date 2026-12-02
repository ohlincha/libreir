// LibreIR: the graphical program.
//   LibreIR [--server NAME] [--settings FILE] [--data-root DIR] [--theme dark|light|system] [--demo] [FILE]
// Environment: LIBREIR_SHOT=file.png[,seconds[,WxH[,advanced]]] saves a picture of the window (at that size; with the
// Advanced settings dialog as file-advanced.png) and quits (tests, documentation).
#include "gui/mainwindow.h"
#include "gui/theme.h"

#include <QApplication>
#include <QHelpEvent>
#include <QTextDocument>
#include <QToolTip>
#include <QCommandLineParser>
#include <QStyleFactory>
#include <QPushButton>
#include <QTimer>

// Every tooltip: wrapped to a readable width and shown for 30 s (Qt's default is one line, a few seconds).
class ToolTips : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject* o, QEvent* e) override {
        if (e->type() != QEvent::ToolTip) return false;
        auto* w = qobject_cast<QWidget*>(o);
        if (!w || w->toolTip().isEmpty()) return false;
        QString t = w->toolTip();
        if (!Qt::mightBeRichText(t)) t = t.toHtmlEscaped().replace('\n', "<br>");
        t = "<table width=380><tr><td>" + t + "</td></tr></table>";
        QToolTip::showText(static_cast<QHelpEvent*>(e)->globalPos(), t, w, {}, 30000);
        return true;
    }
};

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("LibreIR");
    QApplication::setOrganizationName("LibreIR");
    QApplication::setApplicationVersion(LIBREIR_VERSION);
    QCommandLineParser cl;
    cl.setApplicationDescription("Bruker FTIR spectrometers (VERTEX 80v). C. André Ohlin, Umeå University");
    cl.addHelpOption();
    cl.addVersionOption();
    QCommandLineOption server("server", "Local API name for agents (default libreir-<user>).", "name",
                              ir::defaultServerName());
    QCommandLineOption settings("settings", "Settings file (default: the program's settings.ini).", "file");
    QCommandLineOption dataRoot("data-root", "Where measurements are saved (default: the setting, ~/LibreIR).", "dir");
    QCommandLineOption theme("theme", "dark, light or system (default: as chosen in Settings → Appearance).", "name");
    QCommandLineOption demo("demo", "Connect to the simulator and measure a background and a sample.");
    for (const auto& o : {server, settings, dataRoot, theme, demo}) cl.addOption(o);
    cl.addPositionalArgument("file", "A spectrum to open (OPUS or CSV).");
    cl.process(app);

    QApplication::setStyle(QStyleFactory::create("Fusion"));
    app.installEventFilter(new ToolTips(&app));
    Theme::apply(&app, cl.isSet(theme) ? cl.value(theme) : QStringLiteral("dark"));
    MainWindow w(cl.value(server), cl.value(settings), cl.value(dataRoot));
    // applied again once the window exists: on X11 the font set before it (Inter) was replaced by the desktop's
    w.setTheme(cl.isSet(theme) ? cl.value(theme) : w.setting("gui/theme", "dark").toString(), false);
    w.show();
    if (!cl.positionalArguments().isEmpty())
        w.session()->handle({{"cmd", "open"}, {"path", cl.positionalArguments().first()}});
    if (cl.isSet(demo))
        QTimer::singleShot(100, &w, [&w] { w.runDemo(); });

    const QString shot = qEnvironmentVariable("LIBREIR_SHOT");
    if (!shot.isEmpty()) {
        const QStringList p = shot.split(',');
        const int ms = int((p.size() > 1 ? p[1].toDouble() : 3) * 1000);
        if (p.size() > 2 && p[2].contains('x'))   // a window size (logical pixels), e.g. 1229x630 for 1536x864 at 125 %
            w.resize(p[2].section('x', 0, 0).toInt(), p[2].section('x', 1, 1).toInt());
        if (p.size() > 3 && p[3] == "advanced") {   // also a picture of the Advanced settings dialog
            QTimer::singleShot(ms - 1500, &w, [&w] {
                for (QPushButton* b : w.findChildren<QPushButton*>())
                    if (b->text().startsWith("Advanced settings")) b->click();
            });
            QTimer::singleShot(ms - 800, &w, [p] {
                if (QWidget* d = QApplication::activeModalWidget()) {
                    d->grab().save(QString(p[0]).replace(".png", "-advanced.png"));
                    d->close();
                }
            });
        }
        QTimer::singleShot(ms, &w, [&w, p] {
            w.grab().save(p[0]);
            QApplication::quit();
        });
    }
    return app.exec();
}
