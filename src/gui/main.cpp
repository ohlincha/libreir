// LibreIR: the graphical program.
//   LibreIR [--server NAME] [--settings FILE] [--data-root DIR] [--theme dark|light|system] [--demo] [FILE]
// Environment: LIBREIR_SHOT=file.png[,seconds[,WxH[,MODE]]] saves a picture of the window (at that size) and quits
// (tests, documentation). MODE: advanced (the Advanced settings dialog as file-advanced.png), admin[:tab] (the admin
// window, file-admin.png; tab 0 also the first session's log, file-session.png), newuser:NAME (file-newuser.png and
// the look-alike question, file-similar.png), warn (the auto sign-out warning, with LIBREIR_AUTO_SIGNOUT_S=65).
// selenetest (Help > Selene test on the simulator, file-test.png), camera (Selene's camera tab, with LIBREIR_DEMO_HOST=selene-sim), check[:run] (check signal, three previews; run: still running), collapsed (the side panel hidden), vented (the sample compartment vented, then Measure background: file-vented.png).
// health[:warning|error|command] (command: admin, one direct command; the simulator reports that fault; the Diagnostics dialog as file-health.png; the window shows the dot).
// film[:warning|error] (LIBREIR_DEMO_HOST=alfie-sim: the check with the built-in polystyrene, file-film-before.png and file-film.png).
// processing[:deriv|compare|T|menu] (smoothing and peaks; deriv: area-normalised 2nd derivative; compare: the Compare
// tab, two spectra min-max normalised and offset; T: in %T; menu: the Processing menu open, file-menu.png).
// LIBREIR_SHOT_USER=folder|admin signs in first.
#include "gui/mainwindow.h"
#include "gui/theme.h"

#include <algorithm>
#include <QGuiApplication>
#include <QScreen>
#include <QDir>
#include <QApplication>
#include <QDialog>
#include <QHelpEvent>
#include <QTextDocument>
#include <QToolTip>
#include <QCommandLineParser>
#include <QStyleFactory>
#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QTabBar>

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
    cl.setApplicationDescription("FTIR spectrometers. C. André Ohlin, Umeå University");
    cl.addHelpOption();
    cl.addVersionOption();
    QCommandLineOption server("server", "Local API name for agents (default libreir-<user>).", "name",
                              ir::defaultServerName());
    QCommandLineOption settings("settings", "Settings file (default: the program's settings.ini).", "file");
    QCommandLineOption dataRoot("data-root", "Where measurements are saved (default: the setting, ~/LibreIR).", "dir");
    QCommandLineOption theme("theme", "dark, light or system (default: as chosen in Settings → Appearance).", "name");
    QCommandLineOption demo("demo", "Connect to the simulator and measure a background and a sample.");
    for (const auto& o : {server, settings, dataRoot, theme, demo}) cl.addOption(o);
    cl.addPositionalArgument("file", "A spectrum to open (spectrometer file, JCAMP-DX or CSV).");
    cl.process(app);

    QApplication::setStyle(QStyleFactory::create("Fusion"));
    app.installEventFilter(new ToolTips(&app));
    Theme::apply(&app, cl.isSet(theme) ? cl.value(theme) : QStringLiteral("dark"));
    // a demo never uses the user's settings, data or API name: its own in temp unless given, signed in as Guest
    QString serverName = cl.value(server), settingsFile = cl.value(settings), root = cl.value(dataRoot);
    if (cl.isSet(demo)) {
        const QString tmp = QDir(QDir::tempPath()).filePath(QStringLiteral("LibreIR-demo"));
        if (settingsFile.isEmpty()) settingsFile = tmp + QStringLiteral("/settings.ini");
        if (root.isEmpty()) root = tmp + QStringLiteral("/data");
        if (!cl.isSet(server)) serverName = QStringLiteral("libreir-demo");   // (the option has a default)
        if (!qEnvironmentVariableIsSet("LIBREIR_SHOT_USER") && !qEnvironmentVariable("LIBREIR_SHOT").contains("newuser:"))
            qputenv("LIBREIR_SHOT_USER", "guest");
    }
    MainWindow w(serverName, settingsFile, root);
    // applied again once the window exists: on X11 the font set before it (Inter) was replaced by the desktop's
    w.setTheme(cl.isSet(theme) ? cl.value(theme) : w.setting("gui/theme", "dark").toString(), false);
    if (const QString scr = qEnvironmentVariable("LIBRE_SCREEN"); !scr.isEmpty())   // demonstrations: on this screen
        for (QScreen* sc : QGuiApplication::screens())
            if (sc->name() == scr) w.move(sc->availableGeometry().topLeft() + QPoint(40, 40));
    if (qEnvironmentVariableIsSet("LIBRE_MAXIMIZED")) {   // demonstrations: the whole screen
        w.showMaximized();
        // again once mapped: some window managers drop the first request
        QTimer::singleShot(400, &w, [&w] { w.setWindowState(w.windowState() | Qt::WindowMaximized); });
    } else w.show();
    if (!cl.positionalArguments().isEmpty())
        w.session()->handle({{"cmd", "open"}, {"path", cl.positionalArguments().first()}});
    if (cl.isSet(demo)) w.setDemoPending();   // the simulator; a background and a sample once someone signs in
    if (cl.isSet(demo) && qEnvironmentVariableIsSet("LIBREIR_SHOT_USER"))   // screenshots (demo only): sign in as this user (folder name, or admin)
        QTimer::singleShot(100, &w, [&w] {
            if (!w.signedIn() && !QApplication::activeModalWidget())   // (not over a quicker hand or an open dialog)
                w.signInBySlug(qEnvironmentVariable("LIBREIR_SHOT_USER"));
        });

    const QString shot = qEnvironmentVariable("LIBREIR_SHOT");
    if (!shot.isEmpty()) {
        const QStringList p = shot.split(',');
        const int ms = int((p.size() > 1 ? p[1].toDouble() : 3) * 1000);
        if (p.size() > 2 && p[2].contains('x'))   // a window size (logical pixels), e.g. 1229x630 for 1536x864 at 125 %
            w.resize(p[2].section('x', 0, 0).toInt(), p[2].section('x', 1, 1).toInt());
        auto clickText = [](const QString& text) {   // a button in the dialog on top (or the window)
            QWidget* top = QApplication::activeModalWidget();
            const QList<QPushButton*> bs = top ? top->findChildren<QPushButton*>() : QList<QPushButton*>();
            for (QPushButton* b : bs)
                if (b->text().startsWith(text) && b->isVisible()) return b->click(), true;
            for (QWidget* tl : QApplication::topLevelWidgets())
                for (QPushButton* b : tl->findChildren<QPushButton*>())
                    if (b->text().startsWith(text) && b->isVisible()) return b->click(), true;
            return false;
        };
        auto grabTop = [p](const QString& suffix) {
            if (QWidget* d = QApplication::activeModalWidget()) d->grab().save(QString(p[0]).replace(".png", suffix + ".png"));
        };
        const QString mode = p.size() > 3 ? p[3] : QString();
        if (mode.startsWith("admin")) {   // the admin window (admin[:tab]; tab 0 also opens the first session's log)
            const int tab = mode.section(':', 1, 1).toInt();
            QTimer::singleShot(ms - 2500, &w, [&w, tab] { w.openAdmin(tab); });
            if (tab == 0)
                QTimer::singleShot(ms - 1800, &w, [grabTop] {
                    grabTop("-admin");
                    QWidget* top = QApplication::activeModalWidget();
                    if (!top) return;   // (LIBREIR_SHOT_USER=admin)
                    for (QTableWidget* t : top->findChildren<QTableWidget*>())
                        if (t->isVisible() && t->rowCount()) return void(emit t->cellClicked(t->rowCount() > 1 ? 1 : 0, 0));
                });
            QTimer::singleShot(ms - 900, &w, [grabTop, tab] {
                grabTop(tab == 0 ? "-session" : "-admin");
                while (QWidget* d = QApplication::activeModalWidget()) d->close();
            });
        }
        if (mode == "selenetest") {   // Help > Selene test on the simulator, the stage moving; grabbed when finished
            QTimer::singleShot(500, &w, [&w] {
                for (QAction* a : w.findChildren<QAction*>())
                    if (a->text().startsWith("Selene test")) return a->trigger();
            });
            QTimer::singleShot(1500, &w, [clickText] {
                QWidget* d = QApplication::activeModalWidget();
                if (!d) return;
                for (QLineEdit* e : d->findChildren<QLineEdit*>())
                    if (e->text().contains("10.10.") || e->text() == "selene-sim") e->setText("selene-sim");
                for (QCheckBox* c : d->findChildren<QCheckBox*>())
                    if (c->text().startsWith("The stage")) c->setChecked(true);
                clickText("Start");
            });
            QTimer::singleShot(ms - 500, &w, [grabTop] { grabTop("-test"); });
        }
        if (mode == "camera") {   // Selene: the camera tab, the stage moved a little
            QTimer::singleShot(ms - 2500, &w, [&w] {
                w.session()->handle({{"cmd", "stage"}, {"x", 300}, {"y", 200}});
                if (auto* t = w.findChild<QTabBar*>("viewTabs")) t->setCurrentIndex(3);
            });
        }
        if (mode.startsWith("newuser:")) {   // New user… with this name: the "Is this you?" question
            const QString name = mode.section(':', 1);
            QTimer::singleShot(ms - 2500, &w, [&w, name, clickText] {
                if (auto* s = w.findChild<QLineEdit*>("userSearch")) s->setText(name);
                clickText("New user");
            });
            QTimer::singleShot(ms - 1900, &w, [clickText, grabTop] { grabTop("-newuser"); clickText("Create"); });
            QTimer::singleShot(ms - 900, &w, [grabTop] {
                grabTop("-similar");
                while (QWidget* d = QApplication::activeModalWidget()) d->close();
            });
        }
        if (mode.startsWith("health")) {   // the status dot in a colour, then the Diagnostics dialog
            const QString fault = mode.section(':', 1, 1);
            if (fault == "command")   // admin: one direct command, its answer in the dialog's command log
                QTimer::singleShot(std::max(0, ms - 1200), &w, [&w] {
                    if (w.session()->state()["simulated"].toBool())   // never to a real bench
                        w.session()->handle({{"cmd", "direct"}, {"command", "MSR56=4"}});
                });
            else if (!fault.isEmpty())
                QTimer::singleShot(ms - 3000, &w, [&w, fault] { w.session()->handle({{"cmd", "sim"}, {"fault", fault}}); });
            QTimer::singleShot(ms - 600, &w, [&w, p] {   // the dialog is not modal
                if (auto* d = w.findChild<QDialog*>("healthDialog")) {
                    d->grab().save(QString(p[0]).replace(".png", "-health.png"));
                    d->close();
                }
            });
            QTimer::singleShot(ms - 1500, &w, [&w] {
                for (QAction* a : w.findChildren<QAction*>())
                    if (a->text().startsWith("Dia&gnostics")) return a->trigger();
            });
        }
        if (mode.startsWith("film")) {   // Instrument > Check with the built-in polystyrene (film[:warning|error]), with LIBREIR_DEMO_HOST=alfie-sim
            const QString fault = mode.section(':', 1, 1);
            if (!fault.isEmpty())
                QTimer::singleShot(std::max(0, ms - 9000), &w, [&w, fault] { w.session()->handle({{"cmd", "sim"}, {"fault", fault}}); });
            QTimer::singleShot(std::max(0, ms - 8000), &w, [&w] {
                if (auto* a = w.findChild<QAction*>("filmCheck")) a->trigger();
            });
            QTimer::singleShot(std::max(0, ms - 7500), &w, [&w, p] {
                if (auto* d = w.findChild<QDialog*>("filmDialog")) {
                    d->grab().save(QString(p[0]).replace(".png", "-film-before.png"));
                    if (!w.session()->state()["simulated"].toBool()) return;   // never on a real bench
                    if (auto* b = d->findChild<QPushButton*>("filmStart")) b->click();
                }
            });
            QTimer::singleShot(ms - 600, &w, [&w, p] {
                if (auto* d = w.findChild<QDialog*>("filmDialog")) {
                    d->grab().save(QString(p[0]).replace(".png", "-film.png"));
                    d->close();
                }
            });
        }
        if (mode.startsWith("processing")) {
            const QString v = mode.section(':', 1, 1);
            QTimer::singleShot(ms - 3000, &w, [&w, v] {
                ir::Session* s = w.session();
                QJsonObject r{{"cmd", "process"}, {"smooth", 9}, {"peaks", true}, {"snr", 20}};
                if (v == "deriv") { r["derivative"] = 2; r["normalise"] = "area"; }
                if (v == "compare") r["normalise"] = "minmax";
                if (v == "T") s->handle({{"cmd", "set"}, {"ordinate", "%T"}});
                s->handle(r);
                if (v == "compare") {
                    s->handle({{"cmd", "compare"}, {"add", "result"}});
                    s->handle({{"cmd", "set"}, {"ordinate", "%T"}});   // a second spectrum: the same film via %T and back
                    s->handle({{"cmd", "compare"}, {"add", "result"}});
                    s->handle({{"cmd", "set"}, {"ordinate", "A"}});
                    s->handle({{"cmd", "compare"}, {"offset", true}});
                    if (qEnvironmentVariableIsSet("LIBREIR_CMP_ANGLE"))   // the waterfall: step and angle typed in
                        s->handle({{"cmd", "compare"}, {"step", qEnvironmentVariable("LIBREIR_CMP_STEP").toDouble()},
                                   {"angle", qEnvironmentVariableIntValue("LIBREIR_CMP_ANGLE")}});
                    for (QTabBar* t : w.findChildren<QTabBar*>())
                        if (t->count() > 2 && t->tabText(2) == "Compare") t->setCurrentIndex(2);
                }
            });
            if (v == "menu") {
                QTimer::singleShot(ms - 1500, &w, [&w] {
                    if (auto* c = w.findChild<QPushButton*>("procChip")) c->click();
                });
                QTimer::singleShot(ms - 800, &w, [p] {
                    if (QWidget* m = QApplication::activePopupWidget()) {
                        m->grab().save(QString(p[0]).replace(".png", "-menu.png"));
                        m->close();
                    }
                });
            }
        }
        if (mode == "check" || mode == "check:run" || mode == "check:wait")   // check signal, shown in the main picture: three previews, or still running
            QTimer::singleShot(ms - (mode == "check:wait" ? 1200 : mode == "check" ? 9000 : 22000), &w, [&w, mode] {
                w.session()->setSimTimeScale(1);   // curves as often as from a real bench
                if (w.session()->state()["simulated"].toBool())   // never on a real bench
                    w.session()->handle({{"cmd", "check_signal"}, {"count", mode == "check" ? 3 : 0}});
            });
        if (qEnvironmentVariableIsSet("LIBREIR_SHOW_BEAM"))   // while it runs: a sample, or nothing comes through
            QTimer::singleShot(ms - 8000, &w, [&w] {
                w.session()->handle({{"cmd", "sim"}, {"beam", qEnvironmentVariable("LIBREIR_SHOW_BEAM")}});
            });
        if (qEnvironmentVariableIsSet("LIBREIR_SHOW_SINGLE"))
            QTimer::singleShot(ms - 300, &w, [clickText] { clickText("Single channel");
            });
        if (mode == "stopbg" || mode == "stopsample")   // stopped after the first scans, by the window's own buttons
            QTimer::singleShot(ms - 9000, &w, [&w, mode, clickText] {
                w.session()->setSimTimeScale(0.2);
                w.session()->handle({{"cmd", "set"}, {"scans", 64}});
                clickText(mode == "stopbg" ? "Measure background" : "Measure");
                auto* t = new QTimer(&w);
                QObject::connect(t, &QTimer::timeout, &w, [&w, t, clickText] {
                    if (w.session()->state()["progress"].toObject()["done"].toInt() < 5) return;
                    t->stop();
                    clickText("Stop");
                });
                t->start(20);
            });
        if (mode == "stopbg") QTimer::singleShot(ms - 400, &w, [grabTop] { grabTop("-ask"); });
        if (mode == "thick")
            QTimer::singleShot(ms - 8000, &w, [&w] {
                w.session()->handle({{"cmd", "sim"}, {"beam", "thick"}});
                w.session()->handle({{"cmd", "measure"}});
            });
        if (mode == "resolutions") {
            QTimer::singleShot(ms - 1500, &w, [&w] { w.findChild<QComboBox*>("resolution")->showPopup(); });
            QTimer::singleShot(ms - 800, &w, [p] {
                if (QWidget* m = QApplication::activePopupWidget()) {
                    m->grab().save(QString(p[0]).replace(".png", "-list.png"));
                    m->close();
                }
            });
        }
        if (mode == "collapsed") QTimer::singleShot(300, &w, [&w] { w.setLeftPanelHidden(true); });
        if (mode == "vented") {   // the simulator's sample compartment vented, then Measure background
            QTimer::singleShot(ms - 4000, &w, [&w] { w.session()->handle({{"cmd", "vacuum"}, {"part", "sample"}, {"action", "vent"}}); });
            QTimer::singleShot(ms - 1500, &w, [clickText] { clickText("Measure background"); });
            QTimer::singleShot(ms - 800, &w, [grabTop] {
                grabTop("-vented");
                while (QWidget* d = QApplication::activeModalWidget()) d->close();
            });
        }
        if (mode == "warn")   // LIBREIR_AUTO_SIGNOUT_S short: the sign-out warning
            QTimer::singleShot(ms - 600, &w, [grabTop] { grabTop("-warn"); });
        if (mode == "usermenu") {   // the user menu, file-menu.png
            QTimer::singleShot(ms - 800, &w, [p] {
                if (QWidget* m = QApplication::activePopupWidget()) {
                    m->grab().save(QString(p[0]).replace(".png", "-menu.png"));
                    m->close();
                }
            });
            QTimer::singleShot(ms - 1500, &w, [&w] {
                if (auto* c = w.findChild<QPushButton*>("userChip")) c->click();
            });
        }
        if (mode == "methods") {   // the Method list open, file-methods.png
            QTimer::singleShot(ms - 1500, &w, [&w] {
                for (QComboBox* c : w.findChildren<QComboBox*>())
                    if (c->itemText(0) == "Current settings") c->showPopup();
            });
            QTimer::singleShot(ms - 800, &w, [p] {
                if (QWidget* m = QApplication::activePopupWidget()) {
                    m->grab().save(QString(p[0]).replace(".png", "-methods.png"));
                    m->close();
                }
            });
        }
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
