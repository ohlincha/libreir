#include "gui/mainwindow.h"
#include "gui/windowcommands.h"
#include "gui/checkview.h"
#include "gui/healthdialog.h"
#include "gui/instrumentmenu.h"

#include "core/harry.h"
#include "core/sally.h"
#include "core/sallywire.h"

#include "core/methods.h"
#include "core/spectrum.h"
#include "gui/adminwindow.h"
#include "gui/cameraview.h"
#include "core/selenetest.h"
#include "core/alfie.h"
#include "gui/filmdialog.h"
#include "gui/loginpage.h"
#include "gui/plotwidget.h"
#include "gui/theme.h"
#include "gui/widgets.h"

#include <QActionGroup>
#include <QClipboard>
#include <QRegularExpression>
#include <numeric>
#include <QInputDialog>
#include <QApplication>
#include <QCheckBox>
#include <QSignalBlocker>
#include <QFile>
#include <QTextBrowser>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QScopedValueRollback>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QCloseEvent>
#include <QShortcut>
#include <QStackedWidget>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <cmath>
#include <algorithm>
#include <functional>

using namespace ir;

// ---------------------------------------------------------------- small helpers

static QLabel* label(const QString& text, const char* role = nullptr) {
    auto* l = new QLabel(text);
    if (role) l->setProperty("role", role);
    return l;
}
static QLabel* section(const QString& text) { return label(text.toUpper(), "section"); }
// An administrator-only group (shown in admin mode only): a violet left border, headed by its title and an "Admin" tag.
static QFrame* adminFrame(const QString& title, QVBoxLayout** inner) {
    auto* f = new QFrame;
    f->setProperty("admin", true);
    auto* v = new QVBoxLayout(f);
    v->setContentsMargins(10, 2, 0, 2);
    v->setSpacing(6);
    auto* head = new QHBoxLayout;
    head->setSpacing(6);
    if (!title.isEmpty()) head->addWidget(section(title));
    head->addWidget(label("Admin", "adminTag"));
    head->addStretch(1);
    v->addLayout(head);
    *inner = v;
    return f;
}
static QPushButton* chip(const QString& text) {
    auto* b = new QPushButton(text);
    b->setProperty("chip", true);
    b->setCheckable(true);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
static QPushButton* ghost(const QString& text) {
    auto* b = new QPushButton(text);
    b->setProperty("ghost", true);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}
static QFrame* card() {
    auto* f = new QFrame;
    f->setProperty("card", true);
    return f;
}
static void repolish(QWidget* w) {
    w->style()->unpolish(w);
    w->style()->polish(w);
}
static QString esc(const QString& s) { return s.toHtmlEscaped(); }
// a job as the window says it: "measure" -> "measuring" (the pill) or "Measurement" (messages)
static QString jobWords(const QString& job, bool noun) {
    if (job == "measure") return noun ? "Measurement" : "measuring";
    if (job == "background") return noun ? "Background" : "background";
    if (job == "check_signal") return noun ? "Check signal" : "checking signal";
    if (job == "vacuum") return noun ? "Vacuum" : "vacuum";
    if (job == "microscope") return noun ? "Microscope" : "switching";
    if (job == "film_check") return noun ? "Polystyrene check" : "checking polystyrene";
    if (job == "connect") return noun ? "Connection" : "connecting";
    if (job == "health") return noun ? "Diagnostics" : "checking";
    return job;
}
static QString human(double s) {
    const int t = int(std::round(s));
    if (t < 90) return QStringLiteral("%1 s").arg(t);
    if (t < 3600) return QStringLiteral("%1 min %2 s").arg(t / 60).arg(t % 60);
    return QStringLiteral("%1 h %2 min").arg((t + 30) / 3600).arg((t + 30) / 60 % 60);
}
static QString ageWords(int min) { return min < 60 ? QStringLiteral("%1 min").arg(min) : QStringLiteral("%1 h %2 min").arg(min / 60).arg(min % 60); }

// ---------------------------------------------------------------- the window

MainWindow::MainWindow(const QString& serverName, const QString& settingsFile, const QString& dataRoot, QWidget* parent)
    : QMainWindow(parent), m_session(dataRoot), m_api(&m_session) {
    m_settings = settingsFile.isEmpty() ? new QSettings(this) : new QSettings(settingsFile, QSettings::IniFormat, this);
    setWindowTitle("LibreIR");
    QIcon icon(":/icon.png");
    icon.addFile(":/icon-small.png", QSize(64, 64));
    setWindowIcon(icon);
    if (dataRoot.isEmpty()) m_session.setDataRoot(m_settings->value("gui/data_root").toString());   // Settings > Data folder
    QString e;
    m_serverInfo = m_api.listen(serverName, &e) ? "Agent API: " + serverName : "Agent API off: " + e;

    const auto part = [](QWidget* w, const char* name) { w->setProperty("commandPage", name); return w; };   // for WindowCommands
    auto* root = new QWidget;
    root->setObjectName("root");
    auto* v = new QVBoxLayout(root);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(part(buildHeader(), "window"));
    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    QWidget* right = part(buildPanel(), "panel");
    body->addWidget(part(buildLeftPanel(), "left"));
    body->addWidget(part(buildCentre(), "spectrum"), 1);
    body->addWidget(right);
    v->addLayout(body, 1);
    // the comms bar: the last exchanges with the instrument, always in view (the whole log: Instrument > Traffic log)
    m_comms = new QPlainTextEdit;
    m_comms->setObjectName("commsBar");
    m_comms->setReadOnly(true);
    m_comms->setMaximumBlockCount(300);
    m_comms->setLineWrapMode(QPlainTextEdit::NoWrap);
    m_comms->setFocusPolicy(Qt::NoFocus);
    m_comms->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    {
        const QFont f = Theme::mono(12);
        m_comms->setFont(f);
        m_comms->setFixedHeight(QFontMetrics(f).lineSpacing() * 3 + 10);
    }
    m_comms->setPlaceholderText("No traffic with an instrument yet.");
    v->addWidget(m_comms);
    m_main = root;
    m_session.setSimTimeScale(0.05);   // the simulators run 20x faster than the benches (a background in seconds)
    m_login = new LoginPage;
    part(m_login, "signin");
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_login);
    m_stack->addWidget(m_main);
    setCentralWidget(m_stack);
    showPage(m_login);
    m_recorder = new UsageRecorder(&m_session, this);
    m_session.setRequireUser(true);
    connect(m_login, &LoginPage::signIn, this, &MainWindow::signIn);
    buildMenus();
    setLeftPanelHidden(m_settings->value("gui/left_panel_hidden", false).toBool());
    statusBar()->addWidget(m_saving);

    connect(&m_session, &Session::stateChanged, this, &MainWindow::refresh);
    connect(&m_session, &Session::spectrumChanged, this, &MainWindow::showSpectra);
    connect(&m_session, &Session::jobFinished, this, [this](const QString& job, bool ok, const QString& err) {
        if (!ok && job == "connect")
            QMessageBox::warning(this, "Connection failed", err.left(1).toUpper() + err.mid(1) +
                                 (instrumentName() != "Sally" ? "\n\nCheck the cable and this computer's fixed address "
                                                               "(Help > Network set-up)." : ""));
        else if (!ok && err == "aborted") message(jobWords(job, true) + " aborted; nothing was saved.", true);
        else if (!ok && err == "stopped" && (job == "measure" || job == "background")) message("Stopped before the first scan. Nothing saved.", true);
        else if (!ok && err.startsWith("Stopped after")) message(err + " Nothing saved.", true);
        else if (!ok && err != "stopped") message(jobWords(job, true) + " failed: " + err, true);
        else if (ok) message({});
        if (ok && job == "background") askStoppedBackground();
        showSpectra();   // the readout still showed the progress after an abort
    });
    connect(&m_session, &Session::event, this, [this](const QJsonObject& e) {
        if (e["kind"].toString() == "notice") message(e["text"].toString(), false);
    });
    auto* t = new QTimer(this);   // traffic log, ages
    connect(t, &QTimer::timeout, this, [this] {
        refresh();
        const auto entries = m_session.log()->since(m_logSeq, 2000);
        if (entries.isEmpty()) return;
        m_logSeq = entries.last().seq;
        QStringList lines, bar;
        for (const auto& en : entries) {
            if (en.kind != "note" && en.text.contains("stat.htm")) continue;   // the idle status polling
            const QString head = QDateTime::fromMSecsSinceEpoch(qint64(en.t * 1000)).toString("HH:mm:ss.zzz") + "  " +
                                 (en.kind == "out" ? "→ " : en.kind == "in" ? "← " : "· ");
            lines << head + en.text.left(300);
            // the comms bar: one short line each; a web page answer by its title only
            static const QRegularExpression title(QStringLiteral("<TITLE>+([^<]*)<"), QRegularExpression::CaseInsensitiveOption);
            const auto m = title.match(en.text);
            if (m.hasMatch() && (m.captured(1) == "OStat" || m.captured(1) == "Status Page")) continue;   // the status page, polled while idle
            bar << head + (m.hasMatch() ? QStringLiteral("page %1").arg(m.captured(1)) : en.text.left(160));
        }
        if (!bar.isEmpty()) m_comms->appendPlainText(bar.mid(std::max<qsizetype>(0, bar.size() - 300)).join(QLatin1Char(10)));
        if (!lines.isEmpty()) m_log->appendPlainText(lines.join(QLatin1Char(10)));
    });
    t->start(1000);
    // auto sign-out: any input in the program is activity, and so is a running job
    m_lastInput = QDateTime::currentDateTime();
    qApp->installEventFilter(this);
    m_idleTimer = new QTimer(this);
    connect(m_idleTimer, &QTimer::timeout, this, &MainWindow::idleTick);
    m_idleTimer->start(1000);
    m_warn = new QDialog(this);
    m_warn->setWindowTitle("Sign out");
    m_warn->setModal(true);
    {
        auto* wv = new QVBoxLayout(m_warn);
        wv->setContentsMargins(24, 20, 24, 20);
        wv->setSpacing(14);
        m_warnText = label("", "title");
        wv->addWidget(m_warnText);
        auto* stay = new QPushButton("Stay signed in");
        stay->setProperty("primary", true);
        stay->setCursor(Qt::PointingHandCursor);
        connect(stay, &QPushButton::clicked, m_warn, &QDialog::accept);
        wv->addWidget(stay);
        connect(m_warn, &QDialog::finished, this, [this] { m_lastInput = QDateTime::currentDateTime(); });
    }
    m_commands = new WindowCommands(this);
    m_api.setWindow([this](const QJsonObject& q, const std::function<void(const QJsonObject&)>& reply) {
        if (!WindowCommands::isGeneral(q["cmd"].toString())) return false;
        m_commands->run(q, reply);
        return true;
    });
    m_session.setGuard([this](const QJsonObject& q) { return outsideRefusal(q); });
    // a file opened here or from outside: the same words; several spectra overlaid on the Compare tab
    connect(&m_session, &Session::fileOpened, this, [this](const QString& text, bool toCompare) {
        message(text);
        m_tabs->setCurrentIndex(toCompare ? 2 : 0);
        showSpectra();
    });
    resize(1400, 860);
    refresh();
    showSpectra();
    updateForUser();
    m_login->reload(m_session.dataRoot(), instrumentName());
    // Which bench is at Harry's address (Harry and Alfie share it): one read of its first page, nothing else sent, nothing
    // connected; skipped while another LibreIR holds that bench. Found: the menu selects it, unless it was used meanwhile.
    // Nothing found: the spectrometer chosen last stays. (LIBREIR_STARTUP_PROBE: another address, or "off".)
    connect(&m_session, &ir::Session::probed, this, [this](const QString& bench) {
        if (bench.isEmpty() || m_session.isConnected() || m_session.isActive() || m_instBox->practice()) return;
        if (!m_instBox->found(bench)) return;
        m_settings->setValue("gui/instrument", bench);
        if (!m_signedIn) m_login->setInstrument(instrumentName());
        refresh();
    });
    // (asked once the window's start is done; never for --demo or the simulator, nor once the menu was used: nothing is sent then)
    const QString probeAt = qEnvironmentVariable("LIBREIR_STARTUP_PROBE", m_settings->value("gui/host", "10.10.0.1").toString());
    if (probeAt.compare("off", Qt::CaseInsensitive) != 0)
        QTimer::singleShot(0, this, [this, probeAt] {
            if (!m_demoPending && !m_instBox->practice() && !m_instBox->touched()) m_session.startProbe(probeAt);
        });
}

MainWindow::~MainWindow() {
    qApp->removeEventFilter(this);
    m_recorder->signOut("program closed");
    delete m_recorder;   // before the session it follows
    m_recorder = nullptr;
}

// A background stopped early is used only when the operator says so; Discard, Esc and closing leave the one before valid
void MainWindow::askStoppedBackground() {
    const QJsonObject s = m_session.state()["background"].toObject()["stopped"].toObject();
    if (s.isEmpty() || !s["ask"].toBool()) return;
    auto* box = new QMessageBox(QMessageBox::Question, "Background", s["text"].toString() + "\n\nUse this background?", QMessageBox::NoButton, this);
    box->setObjectName("stoppedBackground");
    box->setAttribute(Qt::WA_DeleteOnClose);
    QPushButton* discard = box->addButton("Discard", QMessageBox::RejectRole);
    QPushButton* use = box->addButton("Use", QMessageBox::AcceptRole);
    box->setDefaultButton(discard);
    box->setEscapeButton(discard);
    m_bgAsk = box;
    connect(box, &QMessageBox::finished, this, [this, box, use] {
        const bool used = box->clickedButton() == use;
        m_bgAsk = nullptr;
        if (!m_session.state()["background"].toObject()["stopped"].toObject().isEmpty())
            run({{"cmd", "stopped_background"}, {"use", used}});
    });
    box->open();
}

// A running job (not Check signal, which is stopped and nothing lost) is stopped by quitting: asked first.
QString MainWindow::quitQuestion() const {
    const QJsonObject st = m_session.state();
    const QString job = st["job"].toString();
    if (job.isEmpty() || job == "check_signal") return {};   // (from the same snapshot)
    const bool sim = st["simulated"].toBool() || m_instBox->practice();
    return QStringLiteral("%1 in progress%2. Stop it and quit?").arg(jobWords(job, true), sim ? QStringLiteral(" (simulator)") : QString());
}

void MainWindow::closeEvent(QCloseEvent* e) {
    if (m_closing) return e->ignore();   // a second click while the bench stops or the question is open
    if (const QString q = quitQuestion(); !q.isEmpty()) {
        const QScopedValueRollback<bool> asking(m_closing, true);
        if (QMessageBox::question(this, "Quit", q) != QMessageBox::Yes) return e->ignore();
    }
    if (m_session.state()["job"].toString() == "check_signal") {
        m_closing = true;
        m_session.handle({{"cmd", "disconnect"}});   // stops it first
        m_closing = false;
    }
    if (m_signedIn) {
        m_recorder->signOut("program closed");
        m_signedIn = false;
    }
    QMainWindow::closeEvent(e);
}

QWidget* MainWindow::buildHeader() {
    auto* h = new QFrame;
    h->setObjectName("header");
    auto* row = new QHBoxLayout(h);
    row->setContentsMargins(16, 6, 16, 6);
    row->setSpacing(18);
    auto* brand = new QWidget;
    auto* bl = new QHBoxLayout(brand);
    bl->setContentsMargins(0, 0, 0, 0);
    bl->setSpacing(10);
    bl->addWidget(new LogoMark);
    bl->addWidget(label("LibreIR", "brand"));
    row->addWidget(brand);
    // connect bar: the spectrometer, Connect/Disconnect, the connection state
    m_instBox = new InstrumentMenu({{"harry", "Harry"}, {"sally", "Sally"}, {"selene", "Selene"},
                                    {ir::alfie::kKey, ir::alfie::kName}, {InstrumentMenu::simulatorKey(), "Simulator"}});
    m_instBox->chosen = [this](const QString& to, const QString&) {
        return to == InstrumentMenu::simulatorKey() ? setPractice(true) : onInstrumentChosen(to);
    };
    m_session.setSallyFiles(m_settings->value("sally/files").toString());
    m_instBox->remember = [this](const QString& key) { m_settings->setValue(QStringLiteral("gui/instrument_menu"), key); };
    if (!m_instBox->restore(m_settings->value(QStringLiteral("gui/instrument_menu")).toString()))   // first start, or "files"
        m_instBox->restore(m_settings->value(QStringLiteral("gui/instrument")).toString().section(':', 0, 0));   // of an older version
    row->addWidget(m_instBox);
    m_connectBtn = new QPushButton("Connect");
    m_connectBtn->setObjectName("connectBtn");
    m_connectBtn->setProperty("command", "window.connect");   // (its caption changes to Disconnect)
    m_connectBtn->setCursor(Qt::PointingHandCursor);
    m_connectBtn->setMinimumWidth(110);
    connect(m_connectBtn, &QPushButton::clicked, this, &MainWindow::connectDialog);
    row->addWidget(m_connectBtn);
    auto* pill = new ClickFrame;   // the connection and the bench's health; click: Diagnostics
    pill->setObjectName("pill");
    pill->setCursor(Qt::PointingHandCursor);
    pill->setToolTip("Status: grey not connected, green OK, yellow warning, red fault. Click for diagnostics.");
    connect(pill, &ClickFrame::clicked, this, &MainWindow::healthDialog);
    auto* pl = new QHBoxLayout(pill);
    pl->setContentsMargins(12, 4, 14, 4);
    pl->setSpacing(8);
    m_dot = new Dot;
    m_pillName = new QLabel;
    m_pillName->setObjectName("pillName");
    m_pillModel = new QLabel;
    m_pillModel->setObjectName("pillModel");
    m_pillModel->setMinimumWidth(30);   // a long job name is cut, never widens the window (1536x864 at 125 %)
    pl->addWidget(m_dot);
    pl->addWidget(m_pillName);
    pl->addWidget(m_pillModel);
    row->addWidget(pill);
    m_simBanner = new QLabel("SIMULATOR");
    m_simBanner->setObjectName("simBanner");
    m_simBanner->setToolTip("Simulated spectra, not measurements.");
    m_simBanner->hide();
    row->addWidget(m_simBanner);
    auto* vac = new ClickFrame;
    vac->setObjectName("lampBox");
    vac->setCursor(Qt::PointingHandCursor);
    vac->setToolTip("Vacuum of the bench and the sample compartment; click to vent or evacuate.");
    auto* vl = new QHBoxLayout(vac);
    vl->setContentsMargins(6, 2, 6, 2);
    m_vacLabel = label("", "info");
    m_vacLabel->setMinimumWidth(60);   // cut when the header is full; the panel has the vacuum in full
    vl->addWidget(m_vacLabel);
    connect(vac, &ClickFrame::clicked, this, [this] {
        QMenu m(this);
        vacuumMenu(&m);
        m.exec(QCursor::pos());
    });
    row->addWidget(vac);
    m_bgLabel = label("", "info");
    // may be cut short on a small screen (1536x864 at 125 %): the panel shows the background too
    m_bgLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_bgLabel->setMinimumWidth(80);
    row->addWidget(m_bgLabel);
    m_bgLabel->hide();   // the panel shows the background (no room in the header at 1536x864, 125 %)
    row->addStretch(1);
    m_saving = label("", "info");
    m_saving->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_userChip = new QPushButton;
    m_userChip->setObjectName("userChip");
    m_userChip->setCursor(Qt::PointingHandCursor);
    m_userChip->setToolTip("Who is measuring; files are saved in this user's folder.");
    m_userMenu = new QMenu(m_userChip);
    connect(m_userChip, &QPushButton::clicked, this, [this] {
        m_userMenu->exec(m_userChip->mapToGlobal(QPoint(m_userChip->width() - m_userMenu->sizeHint().width(), m_userChip->height() + 4)));
    });
    row->addWidget(m_userChip);
    return h;
}

QWidget* MainWindow::buildCentre() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(10);
    m_message = label("", "warn");
    m_message->setWordWrap(true);
    m_message->setVisible(false);
    v->addWidget(m_message);
    m_progress = new QProgressBar;
    m_progress->setTextVisible(false);
    m_progress->setVisible(false);
    v->addWidget(m_progress);
    auto* c = card();
    auto* cv = new QVBoxLayout(c);
    cv->setContentsMargins(18, 12, 18, 10);
    cv->setSpacing(6);
    auto* head = new QHBoxLayout;
    m_title = label("No measurement yet", "title");
    m_title->setObjectName("plotTitle");
    m_readout = new QLabel;
    m_readout->setProperty("role", "mono");
    m_readout->setMinimumWidth(40);   // a long readout is cut, never widens the window past the screen
    m_readout->setTextFormat(Qt::RichText);
    head->addWidget(m_title);
    head->addStretch(1);
    head->addWidget(m_readout);
    head->addSpacing(8);
    // the Processing chip: on this row, above Baseline (the row below has no room for it at 1536x864, 125 %)
    m_procBtn = chip("Processing: none");
    m_procBtn->setProperty("small", true);
    m_procBtn->setObjectName("procChip");
    m_procBtn->setCheckable(false);
    m_procBtn->setToolTip("Smoothing, normalisation, derivative and peaks of what is shown, after the baseline; "
                          "the same for every spectrum in Compare. The raw data are kept. Normalisation and "
                          "derivatives apply to absorbance only.");
    buildProcessingMenu();
    head->addWidget(m_procBtn);
    cv->addLayout(head);
    m_noteLine = new QLabel;   // what is not as asked for: stopped early, too thick, scans lost
    m_noteLine->setObjectName("resultNote");
    m_noteLine->setProperty("role", "warn");
    m_noteLine->setWordWrap(true);
    m_noteLine->setTextFormat(Qt::PlainText);
    m_noteLine->hide();
    cv->addWidget(m_noteLine);
    auto* tr = new QHBoxLayout;
    m_tabs = new QTabBar;
    m_tabs->setObjectName("viewTabs");
    m_tabs->setExpanding(false);
    m_tabs->setDrawBase(false);
    m_tabs->setUsesScrollButtons(false);   // all tabs always readable
    m_tabs->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
    m_tabs->addTab("Result");
    m_tabs->addTab("Single channels");
    m_tabs->addTab("Compare");
    m_tabs->setTabToolTip(2, "Several spectra on one plot: results and files");
    m_tabs->setTabToolTip(0, "The sample against the background: absorbance or transmittance");
    m_tabs->setTabToolTip(1, "The single-channel spectra of the background and the sample");
    connect(m_tabs, &QTabBar::currentChanged, this, [this] { refresh(); showSpectra(); });
    tr->addWidget(m_tabs);
    tr->addStretch(1);
    m_ordA = chip("A");
    m_ordT = chip("%T");
    for (QPushButton* b : {m_ordA, m_ordT}) {
        b->setProperty("small", true);
        tr->addWidget(b);
    }
    m_ordA->setToolTip("Absorbance, -log10(sample / background)");
    m_ordT->setToolTip("Transmittance, 100 × sample / background");
    connect(m_ordA, &QPushButton::clicked, this, [this] { run({{"cmd", "set"}, {"ordinate", "A"}}); if (m_tabs->currentIndex() == 1) m_tabs->setCurrentIndex(0); });
    connect(m_ordT, &QPushButton::clicked, this, [this] { run({{"cmd", "set"}, {"ordinate", "%T"}}); if (m_tabs->currentIndex() == 1) m_tabs->setCurrentIndex(0); });
    tr->addSpacing(10);
    m_baselineBtn = chip("Baseline: none");
    m_baselineBtn->setProperty("small", true);
    m_baselineBtn->setCheckable(false);
    m_baselineBtn->setToolTip("Baseline correction of the result; the raw data are kept.");
    auto* bm = new QMenu(m_baselineBtn);
    auto* group = new QActionGroup(bm);
    m_blNone = bm->addAction("None");
    m_blRubber = bm->addAction("Rubberband (automatic)");
    m_blPoints = bm->addAction("Your own points (click on the plot)");
    for (QAction* a : {m_blNone, m_blRubber, m_blPoints}) {
        a->setCheckable(true);
        group->addAction(a);
    }
    m_blRubber->setToolTip("A convex hull under the spectrum.");
    bm->setToolTipsVisible(true);
    bm->addSeparator();
    m_blShow = bm->addAction("Show the raw spectrum and the baseline");
    m_blShow->setCheckable(true);
    QAction* clearPts = bm->addAction("Remove all points");
    connect(m_blNone, &QAction::triggered, this, [this] { m_showBaseline = false; run({{"cmd", "baseline"}, {"method", "none"}}); });
    connect(m_blRubber, &QAction::triggered, this, [this] { m_showBaseline = false; run({{"cmd", "baseline"}, {"method", "rubberband"}}); });
    connect(m_blPoints, &QAction::triggered, this, [this] { m_showBaseline = true; m_tabs->setCurrentIndex(0); run({{"cmd", "baseline"}, {"method", "points"}}); });
    connect(m_blShow, &QAction::toggled, this, [this](bool on) { m_showBaseline = on; refresh(); showSpectra(); });
    connect(clearPts, &QAction::triggered, this, [this] { run({{"cmd", "baseline"}, {"clear", true}}); });
    connect(m_baselineBtn, &QPushButton::clicked, this, [this, bm] {
        if (m_tabs->currentIndex() == 1) m_tabs->setCurrentIndex(0);
        bm->exec(m_baselineBtn->mapToGlobal(QPoint(0, m_baselineBtn->height())));
    });
    tr->addWidget(m_baselineBtn);
    m_blDone = chip("Done");
    m_blDone->setProperty("small", true);
    m_blDone->setCheckable(false);
    m_blDone->setToolTip("Show the corrected spectrum.");
    m_blDone->hide();
    connect(m_blDone, &QPushButton::clicked, this, [this] { m_showBaseline = false; refresh(); showSpectra(); });
    tr->addWidget(m_blDone);
    m_camSave = chip("Save picture");
    m_camSave->setCheckable(false);
    m_camSave->setProperty("small", true);
    m_camSave->setToolTip("Save the camera picture (PNG) with the sample name and the stage position");
    connect(m_camSave, &QPushButton::clicked, this, &MainWindow::saveCameraPicture);
    tr->addWidget(m_camSave);
    m_camSave->hide();
    cv->addLayout(tr);
    // Compare bar
    m_cmpBar = new QWidget;
    auto* cb = new QHBoxLayout(m_cmpBar);
    cb->setContentsMargins(0, 0, 0, 0);
    cb->setSpacing(6);
    auto* chips = new QWidget;   // wraps: many spectra must not widen the window
    m_cmpChips = new FlowLayout(chips, 6, 6);
    m_cmpChips->setContentsMargins(0, 0, 0, 0);
    cb->addWidget(chips, 1);
    auto* addRes = chip("+ Add the result");
    auto* addFiles = chip("+ Open files…");
    for (QPushButton* b : {addRes, addFiles}) {
        b->setCheckable(false);
        b->setProperty("small", true);
        b->setProperty("add", true);
        m_cmpChips->addWidget(b);
    }
    addRes->setToolTip("Add the spectrum on the Result tab");
    addFiles->setToolTip("Spectrometer, JCAMP-DX or CSV files; several at once");
    connect(addRes, &QPushButton::clicked, this, [this] { run({{"cmd", "compare"}, {"add", "result"}}); });
    connect(addFiles, &QPushButton::clicked, this, [this] {
        const QStringList fs = QFileDialog::getOpenFileNames(this, "Add spectra to compare", m_session.folder(), "Spectra (*)");
        QStringList said;   // what File > Open would say of each (columns left out or converted)
        for (const QString& f : fs) {
            const QJsonObject r = run({{"cmd", "compare"}, {"add", f}});
            if (const QString t = r["added"].toObject()["text"].toString(); !t.isEmpty()) said << t;
        }
        if (!said.isEmpty()) message(said.join(' '));
    });
    m_cmpOffset = chip("Offset");
    m_cmpOffset->setProperty("small", true);
    m_cmpOffset->setToolTip("Stack the spectra apart so they don't overlap");
    connect(m_cmpOffset, &QPushButton::toggled, this, [this](bool on) {
        if (on != m_session.compareOffset()) run({{"cmd", "compare"}, {"offset", on}});
    });
    cb->addWidget(m_cmpOffset);
    // the offset and angle as numbers (the same figure again later): shown while Offset is on
    m_cmpStep = new QDoubleSpinBox;
    m_cmpStep->setRange(0, 10000);
    m_cmpStep->setDecimals(3);
    m_cmpStep->setSpecialValueText("Auto");
    m_cmpStep->setPrefix("step ");
    m_cmpStep->setKeyboardTracking(false);
    m_cmpStep->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_cmpStep->setFixedWidth(110);
    m_cmpStep->setToolTip("The offset between neighbouring spectra, in the plot's units (A or %T); 0: automatic");
    connect(m_cmpStep, &QDoubleSpinBox::valueChanged, this, [this](double v) { run({{"cmd", "compare"}, {"step", v}}); });
    cb->addWidget(m_cmpStep);
    m_cmpAngle = new QSpinBox;
    m_cmpAngle->setRange(0, 60);
    m_cmpAngle->setSuffix("°");
    m_cmpAngle->setPrefix("angle ");
    m_cmpAngle->setKeyboardTracking(false);
    m_cmpAngle->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_cmpAngle->setFixedWidth(104);
    m_cmpAngle->setToolTip("Each spectrum also shifted sideways, as a waterfall (0°: straight up)");
    connect(m_cmpAngle, &QSpinBox::valueChanged, this, [this](int v) { run({{"cmd", "compare"}, {"angle", v}}); });
    cb->addWidget(m_cmpAngle);
    auto* saveAll = chip("Save all as CSV");
    saveAll->setCheckable(false);
    saveAll->setProperty("small", true);
    connect(saveAll, &QPushButton::clicked, this, [this] {
        const QString f = QFileDialog::getSaveFileName(this, "Save the comparison", m_session.folder() + "/comparison.csv", "CSV (*.csv)");
        if (!f.isEmpty()) run({{"cmd", "compare"}, {"save", f}});
    });
    cb->addWidget(saveAll);
    m_cmpBar->hide();
    cv->addWidget(m_cmpBar);
    m_plot = new PlotWidget;
    m_plot->setPlaceholder(notConnectedText());
    connect(m_plot, &PlotWidget::wavelengthClicked, this, [this](double x) {   // baseline points: add, or remove the one clicked
        const Baseline b = m_session.baseline();
        const Spectrum s = m_session.shownRaw();
        double span = 0;
        for (double v : s.x) span = std::max(span, std::abs(v - s.x.value(0)));
        for (double p : b.points)
            if (std::abs(p - x) < 0.012 * span) return void(run({{"cmd", "baseline"}, {"remove", p}}));
        run({{"cmd", "baseline"}, {"add", x}});
    });
    m_cameraView = new CameraView;
    m_viewStack = new QStackedWidget;
    m_viewStack->addWidget(m_plot);
    m_viewStack->addWidget(m_cameraView);
    m_checkView = new CheckView;
    m_viewStack->addWidget(m_checkView);
    cv->addWidget(m_viewStack, 1);
    v->addWidget(c, 1);
    return w;
}

namespace {
// A symbol in the collapsed left panel (the theme's text colour): 0 a list (methods), 1 sliders (advanced settings),
// 2 a shield (the administrator's section).
class PanelIcon : public QPushButton {
public:
    explicit PanelIcon(int kind) : m_kind(kind) {}
protected:
    void paintEvent(QPaintEvent* e) override {
        QPushButton::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor c = palette().color(QPalette::WindowText);
        p.setPen(QPen(c, 1.6, Qt::SolidLine, Qt::RoundCap));
        const QPointF o(width() / 2.0, height() / 2.0);
        if (m_kind == 2) {   // the administrator: a shield
            p.setPen(QPen(Theme::current().adminAccent, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath sh;
            sh.moveTo(o.x(), o.y() - 8);
            sh.lineTo(o.x() + 7, o.y() - 5);
            sh.quadTo(o.x() + 7, o.y() + 5, o.x(), o.y() + 9);
            sh.quadTo(o.x() - 7, o.y() + 5, o.x() - 7, o.y() - 5);
            sh.closeSubpath();
            p.drawPath(sh);
            return;
        }
        const double r = 8;
        for (int i = -1; i <= 1; ++i) {
            const double y = o.y() + i * 5;
            p.drawLine(QPointF(o.x() - r, y), QPointF(o.x() + r, y));
            if (m_kind == 1) {
                p.setBrush(c);
                p.drawEllipse(QPointF(o.x() + (i == 0 ? 3 : -3) * (i + 2) / 2.0, y), 2.2, 2.2);
            }
        }
    }
private:
    int m_kind;
};
}   // namespace

// vent / evacuate buttons for the sample compartment or the bench
static void vacuumButtons(MainWindow* w, const std::function<QJsonObject(QJsonObject)>& run, const QString& part,
                          QPushButton** vent, QPushButton** evac) {
    *vent = ghost("Vent");
    *evac = ghost("Evacuate");
    QObject::connect(*vent, &QPushButton::clicked, w, [w, run, part] {
        const QString q = part == "bench" ? QStringLiteral("Vent the bench? Evacuating it again takes about 2 min.")
                                          : QStringLiteral("Vent the sample compartment?");
        if (QMessageBox::question(w, "Vent", q) == QMessageBox::Yes) run({{"cmd", "vacuum"}, {"part", part}, {"action", "vent"}});
    });
    QObject::connect(*evac, &QPushButton::clicked, w, [run, part] { run({{"cmd", "vacuum"}, {"part", part}, {"action", "evacuate"}}); });
}

// The permanent panel (right): the sample, the measurement buttons, the background, the scan settings, the sample
// compartment. Fits without scrolling at 1536x864 (125 %).
QWidget* MainWindow::buildPanel() {
    auto* w = new QFrame;
    w->setObjectName("sidePanel");
    w->setProperty("side", "right");
    w->setFixedWidth(330);
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(8);
    auto runner = [this](QJsonObject r) { return run(r); };

    v->addWidget(section("Sample"));
    auto* box = new QFrame;
    box->setObjectName("sampleBox");
    auto* sb = new QHBoxLayout(box);
    sb->setContentsMargins(12, 0, 12, 0);
    m_sample = new QLineEdit(m_session.sampleName());
    m_sample->setObjectName("sampleName");
    m_sample->setToolTip("Measurements are saved as this name plus a number (film_001, film_002, …).");
    m_sampleNo = new QLabel;
    m_sampleNo->setObjectName("sampleNumber");
    sb->addWidget(m_sample, 1);
    sb->addWidget(m_sampleNo);
    connect(m_sample, &QLineEdit::editingFinished, this, [this] { run({{"cmd", "sample"}, {"name", m_sample->text()}}); });
    v->addWidget(box);
    m_measure = new QPushButton("Measure");
    m_measure->setObjectName("measure");
    m_measure->setCursor(Qt::PointingHandCursor);
    connect(m_measure, &QPushButton::clicked, this, [this] {
        run({{"cmd", "sample"}, {"name", m_sample->text()}});
        const QString note = m_session.vacuumNote();
        if (run({{"cmd", "measure"}})["ok"].toBool() && !note.isEmpty()) message(note, true);
    });
    m_clear = new QPushButton("Clear");
    m_clear->setObjectName("clear");
    m_clear->setCursor(Qt::PointingHandCursor);
    m_clear->setToolTip("Empty the plot; saved measurements are kept.");
    connect(m_clear, &QPushButton::clicked, this, [this] {
        m_plot->setSpectra({}, {});
        m_title->setText("No measurement shown");
        m_readout->clear();
    });
    m_abort = new QPushButton("Abort…");
    m_abort->setObjectName("clear");
    m_abort->setCursor(Qt::PointingHandCursor);
    m_abort->setToolTip("Discard the measurement.");
    m_abort->hide();
    connect(m_abort, &QPushButton::clicked, this, &MainWindow::abortDialog);
    m_stop = new QPushButton("Stop");
    m_stop->setObjectName("stop");
    m_stop->setCursor(Qt::PointingHandCursor);
    m_stop->setToolTip("Stop the measurement now and keep the scans so far.");
    connect(m_stop, &QPushButton::clicked, this, [this] { run({{"cmd", "stop"}}); });
    auto* mrow = new QHBoxLayout;
    mrow->setSpacing(8);
    mrow->addWidget(m_measure, 2);
    mrow->addWidget(m_stop, 1);
    mrow->addWidget(m_clear, 1);
    mrow->addWidget(m_abort, 1);
    v->addLayout(mrow);
    m_check = ghost("Check signal");
    m_check->setToolTip("Live detector signal until Stop. Nothing is saved.");
    connect(m_check, &QPushButton::clicked, this, [this] {
        m_tabs->setCurrentIndex(0);
        run({{"cmd", "check_signal"}});
    });
    m_newBg = ghost("Measure background");
    m_newBg->setToolTip("Measure the empty beam (no sample).");
    connect(m_newBg, &QPushButton::clicked, this, [this] {
        run({{"cmd", "background"}, {"ask", true}});
    });
    auto* crow = new QHBoxLayout;
    crow->setSpacing(8);
    m_check->setObjectName("checkSignal");
    m_newBg->setObjectName("newBg");
    crow->addWidget(m_check, 0);
    crow->addWidget(m_newBg, 1);
    v->addLayout(crow);
    m_bgState = label("", "muted");
    m_bgState->setWordWrap(true);
    m_bgState->setTextFormat(Qt::RichText);
    v->addWidget(m_bgState);

    v->addSpacing(4);
    v->addWidget(section("Scan settings"));
    auto* f = new QFormLayout;
    f->setContentsMargins(0, 0, 0, 0);
    f->setHorizontalSpacing(10);
    f->setVerticalSpacing(6);
    m_res = new QComboBox;
    m_res->setObjectName("resolution");
    m_res->addItem("4 cm⁻¹", 4.0);
    m_res->addItem("2 cm⁻¹", 2.0);
    m_res->setToolTip("Spectral resolution.");
    m_scans = new QSpinBox;
    m_scans->setRange(1, 1000);
    m_scans->setValue(10);
    m_scans->setKeyboardTracking(false);
    m_scans->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_scans->setToolTip("Number of scans averaged.");
    m_minutes = new QDoubleSpinBox;
    m_minutes->setRange(0.1, 600);
    m_minutes->setDecimals(1);
    m_minutes->setValue(1);
    m_minutes->setKeyboardTracking(false);
    m_minutes->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_minutes->setToolTip("Measure for this long (minutes); as many scans as fit are averaged.");
    m_minutes->hide();
    m_unit = new QComboBox;
    m_unit->addItem("scans", "scans");
    m_unit->addItem("min", "minutes");
    m_unit->setToolTip("Count scans, or measure for a time (minutes)");
    auto* scansRow = new QHBoxLayout;
    scansRow->setSpacing(6);
    scansRow->addWidget(m_scans, 1);
    scansRow->addWidget(m_minutes, 1);
    scansRow->addWidget(m_unit);
    m_apt = new QComboBox;
    m_apt->addItem("8 mm", 8000);
    m_apt->addItem("4 mm", 4000);
    m_apt->setToolTip("Aperture diameter.");
    m_low = new QDoubleSpinBox;
    m_high = new QDoubleSpinBox;
    for (QDoubleSpinBox* s : {m_low, m_high}) {
        s->setRange(350, 7900);
        s->setDecimals(0);
        s->setKeyboardTracking(false);
        s->setButtonSymbols(QAbstractSpinBox::NoButtons);
        s->setToolTip("The range shown and saved.");
    }
    m_low->setValue(400);
    m_high->setValue(4000);
    auto* range = new QHBoxLayout;
    range->setSpacing(6);
    range->addWidget(m_high, 1);
    range->addWidget(label("→", "muted"));
    range->addWidget(m_low, 1);
    f->addRow(label("Resolution", "muted"), m_res);
    m_scansLabel = label("Scans", "muted");
    f->addRow(m_scansLabel, scansRow);
    m_aptLabel = label("Aperture", "muted");
    f->addRow(m_aptLabel, m_apt);
    f->addRow(label("Range, cm⁻¹", "muted"), range);
    m_estimate = label("", "muted");
    m_estimate->setWordWrap(true);
    f->addRow(new QLabel, m_estimate);
    v->addLayout(f);
    m_live = new QCheckBox("Live view");   // always at hand
    m_live->setToolTip("Show the sample's spectrum as the scans come in.");
    connect(m_live, &QCheckBox::clicked, this, [this](bool on) { run({{"cmd", "set"}, {"live_view", on}}); });
    v->addWidget(m_live);

    // the sample changer (only when the bench has one): where the sample and the background are measured
    m_changer = new QWidget;
    {
        auto* cv = new QVBoxLayout(m_changer);
        cv->setContentsMargins(0, 0, 0, 0);   // no heading of its own: the panel fits at 1536x864, 125 %
        cv->setSpacing(6);
        auto* cf = new QFormLayout;
        cf->setHorizontalSpacing(10);
        cf->setVerticalSpacing(6);
        m_spo = new QComboBox;
        m_rpo = new QComboBox;
        m_spo->setToolTip("The changer position measured as the sample.");
        m_rpo->setToolTip("The changer position measured as the background.");
        cf->addRow(label("Sample at", "muted"), m_spo);
        cf->addRow(label("Background at", "muted"), m_rpo);
        cv->addLayout(cf);
        connect(m_spo, QOverload<int>::of(&QComboBox::activated), this,
                [this] { run({{"cmd", "set"}, {"sample_position", m_spo->currentData().toString().toInt()}}); });
        connect(m_rpo, QOverload<int>::of(&QComboBox::activated), this,
                [this] { run({{"cmd", "set"}, {"background_position", m_rpo->currentData().toString().toInt()}}); });
    }
    m_changer->hide();
    v->addWidget(m_changer);

    v->addSpacing(4);
    m_vacSection = section("Sample compartment");
    v->addWidget(m_vacSection);
    m_vacSample = new QLabel;
    m_vacSample->setTextFormat(Qt::RichText);
    v->addWidget(m_vacSample);
    vacuumButtons(this, runner, "sample", &m_ventS, &m_evacS);
    m_ventS->setToolTip("Vent the sample compartment (about 25 s).");
    m_evacS->setToolTip("Evacuate the sample compartment after closing it (about 35 s).");
    auto* vrow = new QHBoxLayout;
    vrow->setSpacing(8);
    vrow->addWidget(m_ventS, 1);
    vrow->addWidget(m_evacS, 1);
    v->addLayout(vrow);

    connect(m_res, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::applySettings);
    connect(m_apt, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::applySettings);
    connect(m_unit, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::applySettings);
    for (QAbstractSpinBox* s : QList<QAbstractSpinBox*>{m_scans, m_minutes, m_low, m_high})
        connect(s, &QAbstractSpinBox::editingFinished, this, &MainWindow::applySettings);
    v->addStretch(1);
    for (QWidget* x : w->findChildren<QWidget*>())
        if (qobject_cast<QAbstractSpinBox*>(x) || qobject_cast<QComboBox*>(x) || qobject_cast<QLineEdit*>(x))
            x->setMinimumWidth(40);
    return w;
}

// The collapsible panel (left): method, advanced settings, the bench (administrator), the simulator's test film.
// Collapses to a thin strip (View ▸ Hide side panel, F9).
QWidget* MainWindow::buildLeftPanel() {
    auto* outer = new QWidget;
    auto* hl = new QHBoxLayout(outer);
    hl->setContentsMargins(0, 0, 0, 0);
    hl->setSpacing(0);
    auto* w = new QFrame;
    w->setObjectName("sidePanel");
    w->setProperty("side", "left");
    w->setFixedWidth(280);
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(14, 12, 14, 12);
    v->setSpacing(8);
    auto runner = [this](QJsonObject r) { return run(r); };
    auto* head = new QHBoxLayout;
    head->addWidget(section("Method"));
    head->addStretch(1);
    auto* hide = new QPushButton("«");
    hide->setProperty("panelToggle", true);
    hide->setCursor(Qt::PointingHandCursor);
    hide->setToolTip("Hide the side panel (F9)");
    head->addWidget(hide);
    v->addLayout(head);
    m_methodBox = new QComboBox;
    m_methodBox->setToolTip("All measurement settings under one name: your methods, then the lab's.");
    connect(m_methodBox, QOverload<int>::of(&QComboBox::activated), this, [this](int i) {
        const QString path = m_methodBox->itemData(i).toString();
        if (!path.isEmpty()) run({{"cmd", "method_load"}, {"path", path}});
        syncMethodBox();
    });
    v->addWidget(m_methodBox);
    auto* mrow2 = new QHBoxLayout;
    mrow2->setSpacing(6);
    auto* load = ghost("Load…");
    load->setToolTip("Load a method from a file");
    connect(load, &QPushButton::clicked, this, [this] {
        QDir().mkpath(m_session.methodsDir());
        const QString f = QFileDialog::getOpenFileName(this, "Load a method", m_session.methodsDir(),
                                                       "Methods and experiment files (*.json *.xpm *.XPM)");
        if (!f.isEmpty()) {
            const QJsonObject r = run({{"cmd", "method_load"}, {"path", f}});
            if (r["ok"].toBool() && r.contains("note")) message(r["note"].toString(), false);
        }
        syncMethodBox();
    });
    auto* saveAs = ghost("Save as…");
    saveAs->setToolTip("Save the current settings as a method");
    connect(saveAs, &QPushButton::clicked, this, &MainWindow::saveMethodDialog);
    mrow2->addWidget(load);
    mrow2->addWidget(saveAs);
    v->addLayout(mrow2);


    v->addSpacing(4);
    v->addWidget(section("Measurement"));
    m_advBtn = ghost("Advanced settings…");
    m_advBtn->setToolTip("Source, detector, filters, scanner velocity, gains, acquisition mode, delays, trigger and "
                         "repeated measurements.");
    connect(m_advBtn, &QPushButton::clicked, this, &MainWindow::advancedDialog);
    v->addWidget(m_advBtn);
    m_advSummary = label("", "muted");
    m_advSummary->setWordWrap(true);
    v->addWidget(m_advSummary);

    v->addSpacing(4);
    QVBoxLayout* bv = nullptr;
    m_benchBox = adminFrame("Bench", &bv);   // the administrator only (hidden for users)
    m_vacBench = new QLabel;
    m_vacBench->setTextFormat(Qt::RichText);
    bv->addWidget(m_vacBench);
    vacuumButtons(this, runner, "bench", &m_ventB, &m_evacB);
    m_ventB->setToolTip("Vent the optics bench (evacuating it again takes about 2 min).");
    auto* brow = new QHBoxLayout;
    brow->setSpacing(8);
    brow->addWidget(m_ventB, 1);
    brow->addWidget(m_evacB, 1);
    bv->addLayout(brow);
    auto* usageB = ghost("Usage log…");
    usageB->setToolTip("Who used the instrument, when, and each session's log");
    connect(usageB, &QPushButton::clicked, this, [this] { openAdmin(0); });
    auto* adminB = ghost("Admin settings…");
    adminB->setToolTip("Users, problems, signal trend, lab methods and settings");
    connect(adminB, &QPushButton::clicked, this, [this] { openAdmin(1); });
    bv->addWidget(usageB);
    bv->addWidget(adminB);
    v->addWidget(m_benchBox);

    // the microscope (Selene): where the beam goes, and the switches on the microscope's base
    m_scopeBox = new QWidget;
    auto* mv = new QVBoxLayout(m_scopeBox);
    mv->setContentsMargins(0, 4, 0, 0);
    mv->setSpacing(8);
    mv->addWidget(section("Microscope"));
    m_beamBox = new QComboBox;
    m_beamBox->addItem("Sample compartment", 0);
    m_beamBox->addItem("Microscope", 1);
    m_beamBox->setToolTip("Where the beam goes: the bench's sample compartment and detector, or the microscope and its "
                          "detector (cooled with liquid nitrogen). Each needs its own background.");
    connect(m_beamBox, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
        const int ch = m_beamBox->currentData().toInt();
        run({{"cmd", "set"}, {"channel", ch}, {"detector", ch == 1 ? 0x4060 : 0x4020}});
    });
    mv->addWidget(m_beamBox);
    auto pair = [&](const QString& a, const QString& ta, const QString& b, const QString& tb, QPushButton** pa,
                    QPushButton** pb, const QString& ca, const QString& cb) {
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        *pa = ghost(a);
        *pb = ghost(b);
        (*pa)->setToolTip(ta);
        (*pb)->setToolTip(tb);
        for (QPushButton* x : {*pa, *pb}) {
            x->setCheckable(true);
            row->addWidget(x, 1);
        }
        connect(*pa, &QPushButton::clicked, this, [this, ca] { run({{"cmd", "microscope"}, {"set", ca}}); });
        connect(*pb, &QPushButton::clicked, this, [this, cb] { run({{"cmd", "microscope"}, {"set", cb}}); });
        mv->addLayout(row);
    };
    pair("IR", "Infrared light to the sample (measuring)", "Visible", "Visible light and the camera (finding the spot)",
         &m_scopeIr, &m_scopeVis, "ir", "vis");
    pair("Reflection", "Light from above (reflection)", "Transmission", "Light from below (transmission)", &m_scopeRefl,
         &m_scopeTrans, "refl", "trans");
    // the stage
    m_stageNone = new QLabel("No stage");
    m_stageNone->setProperty("role", "muted");
    m_stageNone->setToolTip("The stage's serial port is chosen in Connect (administrator).");
    mv->addWidget(m_stageNone);
    m_stageBox = new QWidget;
    auto* sg = new QVBoxLayout(m_stageBox);
    sg->setContentsMargins(0, 0, 0, 0);
    sg->setSpacing(6);
    auto* prow = new QHBoxLayout;
    m_stagePos = new QLabel;
    m_stagePos->setProperty("role", "mono");
    m_stagePos->setToolTip("The stage's position (µm)");
    m_joyBtn = ghost("Joystick");
    m_joyBtn->setCheckable(true);
    m_joyBtn->setToolTip("Move the stage with its joystick; off: the stage stays where it is");
    connect(m_joyBtn, &QPushButton::clicked, this, [this](bool on) { run({{"cmd", "stage"}, {"joystick", on}}); });
    prow->addWidget(m_stagePos, 1);
    prow->addWidget(m_joyBtn);
    sg->addLayout(prow);
    auto* jrow = new QHBoxLayout;
    jrow->setSpacing(4);
    const QList<std::tuple<QString, QString, int, int>> arrows{
        {QString::fromUtf8("\u2190"), "Left (X smaller)", -1, 0}, {QString::fromUtf8("\u2192"), "Right (X larger)", 1, 0},
        {QString::fromUtf8("\u2191"), "Up (Y larger)", 0, 1}, {QString::fromUtf8("\u2193"), "Down (Y smaller)", 0, -1}};
    for (const auto& [text, tip, sx, sy] : arrows) {
        auto* b = ghost(text);
        b->setToolTip(tip + " by the step");
        b->setMinimumWidth(0);
        b->setStyleSheet("padding-left: 0; padding-right: 0;");
        connect(b, &QPushButton::clicked, this, [this, sx = sx, sy = sy] {
            const double d = m_stepBox->currentData().toDouble();
            run({{"cmd", "stage"}, {"dx", sx * d}, {"dy", sy * d}});
        });
        b->setAutoRepeat(true);
        b->setAutoRepeatDelay(500);
        b->setAutoRepeatInterval(400);
        m_jog << b;
        jrow->addWidget(b, 1);
    }
    m_stepBox = new QComboBox;
    for (int um : {1, 10, 100, 1000}) m_stepBox->addItem(um < 1000 ? QString("%1 µm").arg(um) : "1 mm", um);
    m_stepBox->setCurrentIndex(m_stepBox->findData(m_settings->value("stage/step", 100).toInt()));
    m_stepBox->setToolTip("Step of the arrows");
    connect(m_stepBox, QOverload<int>::of(&QComboBox::activated), this,
            [this](int) { m_settings->setValue("stage/step", m_stepBox->currentData().toInt()); });
    m_stepBox->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    jrow->addWidget(m_stepBox);
    sg->addLayout(jrow);
    auto* grow = new QHBoxLayout;
    grow->setSpacing(4);
    auto spin = [](const QString& prefix) {
        auto* b = new QDoubleSpinBox;
        b->setDecimals(0);
        b->setPrefix(prefix);
        b->setRange(0, 74000);
        b->setButtonSymbols(QAbstractSpinBox::NoButtons);
        b->setToolTip("Where to go (µm)");
        return b;
    };
    m_goX = spin("X ");
    m_goY = spin("Y ");
    m_goBtn = ghost("Go to");
    m_goBtn->setToolTip("Move the stage to X, Y (µm)");
    connect(m_goBtn, &QPushButton::clicked, this,
            [this] { run({{"cmd", "stage"}, {"x", m_goX->value()}, {"y", m_goY->value()}}); });
    grow->addWidget(m_goX, 1);
    grow->addWidget(m_goY, 1);
    grow->addWidget(m_goBtn);
    sg->addLayout(grow);
    mv->addWidget(m_stageBox);
    m_stageTimer = new QTimer(this);
    connect(m_stageTimer, &QTimer::timeout, this, &MainWindow::pollStage);
    v->addWidget(m_scopeBox);

    m_simBox = new QWidget;
    auto* sv = new QVBoxLayout(m_simBox);
    sv->setContentsMargins(0, 4, 0, 0);
    sv->setSpacing(8);
    sv->addWidget(section("Simulator"));
    {
        auto* mr = new QHBoxLayout;
        mr->addWidget(label("Simulates", "info"));
        m_simModel = new QComboBox;
        m_simModel->setObjectName("simModel");
        m_simModel->addItem("Harry", "sim");
        m_simModel->addItem("Sally", "sally-sim");
        m_simModel->addItem("Selene", "selene-sim");
        m_simModel->addItem(ir::alfie::kName, ir::alfie::kKey + "-sim");
        m_simModel->setCurrentIndex(std::max(0, m_simModel->findData(simulatorHost())));
        connect(m_simModel, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
            if (m_session.isActive()) return refresh();
            m_settings->setValue("gui/simulator", m_simModel->currentData().toString());
            if (!m_instBox->practice()) return;
            const QScopedValueRollback<bool> switching(m_switching, true);
            if (m_session.isConnected()) run({{"cmd", "disconnect"}});
            connectSimulator();
        });
        mr->addWidget(m_simModel, 1);
        sv->addLayout(mr);
        auto* fr = new QHBoxLayout;
        fr->addWidget(label("Bench reports", "info"));
        m_simFault = new QComboBox;
        m_simFault->addItem("No fault", "none");
        m_simFault->addItem("Warning", "warning");
        m_simFault->addItem("Fault", "error");
        m_simFault->setToolTip("What the simulated bench reports in its diagnostics (the status dot).");
        connect(m_simFault, QOverload<int>::of(&QComboBox::activated), this,
                [this](int) { run({{"cmd", "sim"}, {"fault", m_simFault->currentData().toString()}}); });
        fr->addWidget(m_simFault, 1);
        sv->addLayout(fr);
        auto* br = new QHBoxLayout;
        br->addWidget(label("Beam", "muted"));
        m_simBeam = new QComboBox;
        m_simBeam->setObjectName("simBeam");
        m_simBeam->addItem("Automatic", "auto");
        m_simBeam->addItem("Empty", "empty");
        m_simBeam->addItem("Sample in", "sample");
        m_simBeam->addItem("Thick sample", "thick");
        m_simBeam->addItem("Blocked", "blocked");
        m_simBeam->setToolTip("What stands in the simulated beam. Automatic: empty, the sample for Measure.");
        connect(m_simBeam, QOverload<int>::of(&QComboBox::activated), this,
                [this](int) { run({{"cmd", "sim"}, {"beam", m_simBeam->currentData().toString()}}); });
        br->addWidget(m_simBeam, 1);
        sv->addLayout(br);
    }
    v->addWidget(m_simBox);
    v->addStretch(1);
    for (QWidget* x : w->findChildren<QWidget*>())
        if (qobject_cast<QAbstractSpinBox*>(x) || qobject_cast<QComboBox*>(x) || qobject_cast<QLineEdit*>(x))
            x->setMinimumWidth(40);
    m_leftExpanded = w;
    hl->addWidget(w);

    auto* strip = new QFrame;   // collapsed
    strip->setObjectName("modeStrip");
    strip->setFixedWidth(34);
    auto* stv = new QVBoxLayout(strip);
    stv->setContentsMargins(2, 10, 2, 10);
    stv->setSpacing(4);
    auto* show = new QPushButton("»");
    show->setProperty("panelToggle", true);
    show->setCursor(Qt::PointingHandCursor);
    show->setToolTip("Show the side panel (F9)");
    stv->addWidget(show, 0, Qt::AlignHCenter);
    auto* methodIcon = new PanelIcon(0);
    methodIcon->setToolTip("Method");
    connect(methodIcon, &QPushButton::clicked, this, [this] { setLeftPanelHidden(false); });
    auto* advIcon = new PanelIcon(1);
    advIcon->setToolTip("Advanced settings…");
    connect(advIcon, &QPushButton::clicked, this, &MainWindow::advancedDialog);
    auto* adminIcon = new PanelIcon(2);
    adminIcon->setToolTip("Admin");
    connect(adminIcon, &QPushButton::clicked, this, [this] { setLeftPanelHidden(false); });
    m_adminIcon = adminIcon;
    for (QPushButton* b : {static_cast<QPushButton*>(methodIcon), static_cast<QPushButton*>(advIcon),
                           static_cast<QPushButton*>(adminIcon)}) {
        b->setProperty("modeIcon", true);
        b->setFixedSize(30, 32);
        b->setCursor(Qt::PointingHandCursor);
        stv->addWidget(b, 0, Qt::AlignHCenter);
    }
    stv->addStretch(1);
    m_leftStrip = strip;
    hl->addWidget(strip);
    strip->hide();
    connect(hide, &QPushButton::clicked, this, [this] { setLeftPanelHidden(true); });
    connect(show, &QPushButton::clicked, this, [this] { setLeftPanelHidden(false); });
    return outer;
}

void MainWindow::setLeftPanelHidden(bool hidden) {
    m_leftExpanded->setVisible(!hidden);
    m_leftStrip->setVisible(hidden);
    if (m_hideLeft) {
        const QSignalBlocker bl(m_hideLeft);
        m_hideLeft->setChecked(hidden);
    }
    m_settings->setValue("gui/left_panel_hidden", hidden);
}

void MainWindow::buildMenus() {
    auto* file = menuBar()->addMenu("&File");
    m_userOnly << file->addAction("&Open a spectrum… (spectrometer, JCAMP-DX, CSV)", QKeySequence::Open, this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, "Open a spectrum", m_session.folder(), "Spectra (*)");
        if (!f.isEmpty()) {
            run({{"cmd", "open"}, {"path", f}});   // (the session says what was opened: fileOpened)
        }
    });
    m_userOnly << file->addAction("Save the shown spectrum &as…", QKeySequence::SaveAs, this, [this] {
        QString f = QFileDialog::getSaveFileName(this, "Save the spectrum", m_session.folder(), "CSV (*.csv);;JCAMP-DX (*.jdx *.dx)");
        if (f.isEmpty()) return;
        if (QFileInfo(f).suffix().isEmpty()) f += ".csv";
        if (run({{"cmd", "save"}, {"path", f}})["ok"].toBool()) message("Saved " + f);
    });
    m_userOnly << file->addAction("Open &my folder", this, [this] {
        QDir().mkpath(m_session.userFolder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_session.userFolder()));
    });
    m_userOnly << file->addSeparator();
    file->addAction("&Quit", QKeySequence::Quit, this, &QWidget::close);

    auto* meas = menuBar()->addMenu("&Measure");
    m_userMenus << meas;
    meas->addAction("&Measure", m_measure, &QPushButton::click);
    meas->addAction("Measure &background", m_newBg, &QPushButton::click);
    meas->addAction("&Stop", QKeySequence(Qt::Key_Escape), m_stop, &QPushButton::click);
    meas->addAction("&Abort (discard the run)…", this, &MainWindow::abortDialog);
    meas->addSeparator();
    m_checkAct = meas->addAction("&Check signal", m_check, &QPushButton::click);
    meas->addAction("Ad&vanced settings…", this, &MainWindow::advancedDialog);

    auto* inst = menuBar()->addMenu("&Instrument");
    m_userMenus << inst;
    inst->addAction("Dia&gnostics…", this, &MainWindow::healthDialog);
    m_filmAct = inst->addAction("Check with the built-in &polystyrene…", this, &MainWindow::filmDialog);
    m_filmAct->setObjectName("filmCheck");
    m_filmAct->setVisible(false);
    m_filesAct = inst->addAction("Sally's instrument &files…", this, [this] { instrumentFilesDialog(); });
    auto* vac = inst->addMenu("&Vacuum");
    connect(vac, &QMenu::aboutToShow, this, [this, vac] { vacuumMenu(vac); });
    m_vacAct = vac->menuAction();
    inst->addSeparator();
    m_logDock = new QDockWidget("Traffic log", this);
    m_logDock->setObjectName("log");
    m_log = new QPlainTextEdit;
    m_log->setObjectName("trafficLog");
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(5000);
    m_logDock->setWidget(m_log);
    addDockWidget(Qt::BottomDockWidgetArea, m_logDock);
    m_logDock->hide();
    QAction* tl = m_logDock->toggleViewAction();
    tl->setText("&Traffic log");
    inst->addAction(tl);

    auto* view = menuBar()->addMenu("&View");
    m_userMenus << view;
    m_hideLeft = view->addAction("&Hide side panel");
    m_hideLeft->setCheckable(true);
    m_hideLeft->setShortcut(Qt::Key_F9);
    connect(m_hideLeft, &QAction::toggled, this, [this](bool on) { setLeftPanelHidden(on); });

    m_adminMenu = menuBar()->addMenu("&Admin");   // the administrator only (hidden for users)
    {
        const QStringList tabs = {"&Usage log…", "U&sers…", "&Problems…", "Signal &trend…", "&Lab methods…", "S&ettings…"};
        for (int i = 0; i < tabs.size(); ++i) m_adminMenu->addAction(tabs[i], this, [this, i] { openAdmin(i); });
    }
    m_adminMenu->menuAction()->setVisible(false);

    auto* settings = menuBar()->addMenu("&Settings");
    auto* look = settings->addMenu("&Appearance");
    auto* looks = new QActionGroup(this);
    const QString cur = m_settings->value("gui/theme", "dark").toString();
    for (const auto& [id, text] : {std::pair<QString, QString>{"light", "&Light"}, {"dark", "&Dark"}, {"system", "Follow the &desktop"}}) {
        QAction* a = look->addAction(text, this, [this, id = id] { setTheme(id, true); });
        a->setCheckable(true);
        a->setChecked(id == cur);
        looks->addAction(a);
    }
    m_userMenus << settings;

    auto* help = menuBar()->addMenu("&Help");
    help->addAction("Instructions", QKeySequence::HelpContents, this, [this] { showHelp("instructions", "Instructions"); })
        ->setObjectName("instructionsHelp");
    help->addAction("Methods and references", this, [this] { showHelp("methods", "Methods and references"); })
        ->setObjectName("methodsHelp");
    help->addSeparator();
    help->addAction("Network set-up", this, &MainWindow::showNetworkHelp)->setObjectName("networkHelp");
    help->addAction("Selene test…", this, &MainWindow::seleneTestDialog);
    help->addAction("About LibreIR", this, [this] {
        QMessageBox box(this);                       // (QMessageBox::about does not wait on macOS)
        box.setWindowTitle("About LibreIR"), box.setProperty("title", "About LibreIR");
        box.setIconPixmap(windowIcon().pixmap(64));
        box.setText(
                           "<b>LibreIR " LIBREIR_VERSION "</b><br>Open software for FTIR spectrometers."
                           "<br><br>Author: <b>C. André Ohlin</b>, Umeå University<br>"
                           "<a href='https://github.com/ohlincha/libreir'>github.com/ohlincha/libreir</a><br><br>"
                           "MIT licence. Fonts: Inter and JetBrains Mono (SIL OFL).<br><br>"
                           "Tested with: Harry (connection, background, sample, vacuum), " + ir::alfie::kName + " (connection, background, sample, polystyrene check). Sally (link adapter), Selene: simulator only.<br><br>"
                           "Scripts and agents can control this session: <tt>LibreIRCLI --remote state</tt> (see AGENTS.md)."
                           "<br><br>" + m_serverInfo);
        box.exec();
    });
}

// Harry's bench has the fixed address 10.10.0.1 and gives out no addresses: the computer needs one of its own.
// The Selene test: one unattended run (bench, microscope, stage, camera) that saves a report to send back.
void MainWindow::seleneTestDialog() {
    QDialog d(this);
    d.setWindowTitle("Selene test");
    d.resize(640, 560);
    auto* v = new QVBoxLayout(&d);
    auto* intro = new QLabel("Tries the bench, the microscope, the stage and the camera, and saves a report. Takes about "
                             "5 minutes. Close any other program that controls the spectrometer.");
    intro->setWordWrap(true);
    v->addWidget(intro);
    auto* f = new QFormLayout;
    auto* host = new QLineEdit(seleneTestHost());
    host->setToolTip("Selene's network address (selene-sim: the simulator)");
    f->addRow("Selene at", host);
    auto* port = new QComboBox;
    port->addItem("Find it", QString());
    for (const QString& p : ir::mcl::Stage::ports()) port->addItem(p, p);
    port->addItem("No stage", "none");
    f->addRow("Stage on", port);
    auto* step = new QComboBox;
    for (int um : {100, 1000, 5000}) step->addItem(QStringLiteral("%1 µm").arg(um), um);
    step->setCurrentIndex(1);
    f->addRow("Stage step", step);
    auto* out = new QLineEdit(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation));
    f->addRow("Save in", out);
    v->addLayout(f);
    auto* moves = new QCheckBox("The stage may move (by the step and back; keep the objective clear)");
    auto* cooled = new QCheckBox("The microscope detector is cooled (also measure with it)");
    auto* buttons = new QCheckBox("Someone is at the microscope (press its buttons when asked)");
    for (QCheckBox* c : {moves, cooled, buttons}) v->addWidget(c);
    auto* ask = new QLabel;
    ask->setWordWrap(true);
    ask->setProperty("role", "warn");
    ask->setStyleSheet("font-size: 18px; font-weight: 600;");
    ask->hide();
    v->addWidget(ask);
    auto* log = new QPlainTextEdit;
    log->setReadOnly(true);
    v->addWidget(log, 1);
    auto* bb = new QDialogButtonBox;
    auto* start = bb->addButton("Start", QDialogButtonBox::AcceptRole);
    auto* openDir = bb->addButton("Open folder", QDialogButtonBox::ActionRole);
    auto* close = bb->addButton(QDialogButtonBox::Close);
    openDir->hide();
    v->addWidget(bb);
    ir::SeleneTest* running = nullptr;
    connect(close, &QPushButton::clicked, &d, [&] {
        if (running) running->cancel();
        else d.reject();
    });
    connect(openDir, &QPushButton::clicked, &d, [out] { QDesktopServices::openUrl(QUrl::fromLocalFile(out->text())); });
    connect(start, &QPushButton::clicked, &d, [&] {
        // The test talks to the spectrometer itself, past outsideRefusal(): the same rule holds here
        if (host->text().trimmed() != "selene-sim" && (m_commands->running() || m_signedInFromOutside || d.property("usedFromOutside").toBool())) {
            log->appendPlainText("From outside only with selene-sim. Start the test at the window to use a spectrometer.");
            message("From outside only with selene-sim. Start the test at the window to use a spectrometer.", true);
            return;
        }
        if (m_session.isConnected()) run({{"cmd", "disconnect"}});   // the test connects on its own
        ir::SeleneTestOptions o;
        o.host = host->text().trimmed();
        o.stagePort = port->currentData().toString();
        o.stageMoves = moves->isChecked();
        o.stepUm = step->currentData().toDouble();
        o.cooled = cooled->isChecked();
        o.buttons = buttons->isChecked();
        o.outDir = out->text();
        for (QWidget* w : QList<QWidget*>{host, port, step, out, moves, cooled, buttons, start}) w->setEnabled(false);
        close->setText("Stop");
        ir::SeleneTest t(o);
        running = &t;
        t.camera = [](const QString& dir) { return CameraView::probeAll(dir); };
        connect(&t, &ir::SeleneTest::line, log, [log](const QString& l) { log->appendPlainText(l); });
        auto* tick = new QTimer(&d);
        int left = 0;
        connect(tick, &QTimer::timeout, ask, [&, ask] {
            if (left > 0) ask->setText(ask->property("text0").toString() + QStringLiteral(" (%1 s)").arg(--left));
        });
        connect(&t, &ir::SeleneTest::prompt, ask, [&, ask, tick](const QString& text, int secs) {
            ask->setVisible(!text.isEmpty());
            ask->setProperty("text0", text);
            ask->setText(text);
            left = secs;
            if (secs > 0) tick->start(1000);
            else tick->stop();
            if (!text.isEmpty()) QApplication::beep();
        });
        t.run();
        running = nullptr;
        tick->stop();
        ask->hide();
        log->appendPlainText("\nReport: " + QDir::toNativeSeparators(t.reportPath()) + "\nPlease e-mail this file back.");
        close->setText("Close");
        openDir->show();
    });
    d.exec();
}

// The window's minimum is the page shown, not the largest of both: the hidden page (sized before it was ever laid out)
// held the window taller than the screen at 1536x864, 125 %
void MainWindow::showPage(QWidget* page) {
    const QSize before = size();
    for (int i = 0; i < m_stack->count(); ++i) {
        QWidget* p = m_stack->widget(i);
        p->setSizePolicy(p == page ? QSizePolicy::Preferred : QSizePolicy::Ignored,
                         p == page ? QSizePolicy::Preferred : QSizePolicy::Ignored);
    }
    m_stack->setCurrentWidget(page);
    m_stack->updateGeometry();
    if (!isVisible()) return;
    // a page laid out while hidden keeps a stale minimum until it is shown, and the window grows by it: once the shown
    // page has its own minimum, keep the window's size unless that needs more
    QTimer::singleShot(0, this, [this, before] {
        if (isMaximized() || isFullScreen()) return;
        for (QLayout* l : m_stack->currentWidget()->findChildren<QLayout*>()) l->invalidate();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
        layout()->invalidate();
        layout()->activate();   // the window's own minimum follows (it is what holds the window)
        resize(before.expandedTo(minimumSizeHint()));
    });
}

void MainWindow::healthDialog() {   // not modal: Stop and the rest of the window stay at hand while it is open
    if (!m_healthDlg) {
        m_healthDlg = new HealthDialog(&m_session, this);
        m_healthDlg->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_healthDlg->show();
    m_healthDlg->raise();
    m_healthDlg->activateWindow();
}

void MainWindow::filmDialog() {
    if (!m_filmDlg) {
        m_filmDlg = new FilmDialog(&m_session, this);
        m_filmDlg->setAttribute(Qt::WA_DeleteOnClose);
    }
    m_filmDlg->show();
    m_filmDlg->raise();
    m_filmDlg->activateWindow();
}

// Help ▸ Instructions / Methods and references: resources/help/<page>.html in a window of its own (one per page)
void MainWindow::showHelp(const QString& page, const QString& title) {
    if (QDialog* open = m_help.value(page)) {
        open->show();
        open->raise();
        open->activateWindow();
        return;
    }
    QFile f(QStringLiteral(":/help/%1.html").arg(page));
    if (!f.open(QIODevice::ReadOnly)) return;
    auto* d = new QDialog(this);
    d->setAttribute(Qt::WA_DeleteOnClose);
    d->setObjectName("help-" + page);
    d->setWindowTitle(title);
    m_help[page] = d;
    auto* l = new QVBoxLayout(d);
    auto* b = new QTextBrowser;
    b->setObjectName("helpText");
    b->setOpenExternalLinks(true);
    b->setHtml(QString::fromUtf8(f.readAll()).replace("@ALFIE@", ir::alfie::kName));
    l->addWidget(b, 1);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, d, &QDialog::reject);
    l->addWidget(bb);
    d->resize(760, std::min(780, int(height() * 0.95)));
    d->show();
}

void MainWindow::showNetworkHelp() {
    static const char* text = R"(
<h3>Network set-up (Harry, Selene, @ALFIE@)</h3>
<p>Each bench has its own cable, and only one can be connected at a time: they all have the same address. The bench has the address <b>10.10.0.1</b> on its Ethernet port and gives out no addresses, so the computer's
Ethernet port needs a fixed address: <b>10.10.0.100</b>, mask <b>255.255.255.0</b>, no gateway and no DNS.
Connect the cable from the bench to the computer, then:</p>
<p><b>Windows 10 and 11</b></p>
<ol>
<li>Settings &rarr; Network &amp; internet &rarr; Ethernet (Windows 10: Settings &rarr; Network &amp; Internet &rarr;
Ethernet &rarr; the adapter's name).</li>
<li>Under <i>IP assignment</i> choose <b>Edit</b> (Windows 10: <i>IP settings &rarr; Edit</i>), then <b>Manual</b>.</li>
<li>Switch <b>IPv4</b> on. IP address <tt>10.10.0.100</tt>, Subnet mask <tt>255.255.255.0</tt> (or prefix length
<tt>24</tt>); leave Gateway and DNS empty.</li>
<li><b>Save</b>.</li>
</ol>
<p>Windows 7: Control Panel &rarr; Network and Sharing Center &rarr; Change adapter settings &rarr; the Ethernet
adapter &rarr; Properties &rarr; Internet Protocol Version 4 &rarr; <i>Use the following IP address</i>.</p>
<p><b>macOS</b></p>
<ol>
<li>System Settings &rarr; Network &rarr; the Ethernet port (for a USB adapter: its name) &rarr; <b>Details&hellip;</b>
(macOS 12 and older: System Preferences &rarr; Network &rarr; Ethernet).</li>
<li>TCP/IP: Configure IPv4 <b>Manually</b>; IP address <tt>10.10.0.100</tt>, Subnet mask <tt>255.255.255.0</tt>,
Router empty.</li>
<li><b>OK</b>, then <b>Apply</b> if asked.</li>
</ol>
<p><b>Linux</b></p>
<ul>
<li>Desktop (GNOME): Settings &rarr; Network &rarr; the wired connection's &#9881; &rarr; IPv4 &rarr; <b>Manual</b>;
Address <tt>10.10.0.100</tt>, Netmask <tt>255.255.255.0</tt>, Gateway empty; <b>Apply</b>, then switch the connection
off and on.</li>
<li>Terminal (NetworkManager; replace <tt>eth0</tt> with the port's name from <tt>nmcli device</tt>):<br>
<pre>sudo nmcli connection add type ethernet ifname eth0 con-name harry \
     ipv4.method manual ipv4.addresses 10.10.0.100/24 ipv6.method disabled
sudo nmcli connection up harry</pre></li>
</ul>
<p>Check with <tt>ping 10.10.0.1</tt> (bench switched on), then pick the instrument and press <b>Connect</b>.
At the start LibreIR selects Harry or Alfie by itself if one answers at the address (it reads the bench's first page only);
otherwise the instrument chosen last. Selene's pages look like Harry's: Selene chosen last stays selected.
A bench set to another address: the administrator enters it under <i>Instrument address</i> in the admin window;
give the computer an address in the same network.</p>
)";
    QDialog d(this);
    d.setWindowTitle("Network set-up");
    auto* lay = new QVBoxLayout(&d);
    auto* tb = new QTextBrowser;
    tb->setOpenExternalLinks(true);
    tb->setHtml(QString::fromUtf8(text).replace("@ALFIE@", ir::alfie::kName));
    lay->addWidget(tb);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    lay->addWidget(bb);
    d.resize(760, 740);
    d.exec();
}

void MainWindow::vacuumMenu(QMenu* m) {
    m->clear();
    if (!m_session.isConnected()) {
        m->addAction("Connect first")->setEnabled(false);
        return;
    }
    m->addAction("Vent the sample compartment", m_ventS, &QPushButton::click);
    m->addAction("Evacuate the sample compartment", m_evacS, &QPushButton::click);
    if (!m_session.isAdmin()) return;   // the bench: the administrator only
    m->addSeparator();
    m->addAction("Vent the bench", m_ventB, &QPushButton::click);
    m->addAction("Evacuate the bench", m_evacB, &QPushButton::click);
}

QString MainWindow::notConnectedText() const {
    return m_session.isActive() ? QStringLiteral("Connecting…") : QStringLiteral("Not connected. Press Connect, or open a file.");
}

QString MainWindow::instrumentName() const {
    QString inst = m_instBox->practice() ? m_simModel->currentData().toString() : m_instBox->key();   // (simulator: the one it plays)
    if (inst.endsWith("-sim")) inst.chop(4);   // (alfie-sim: Alfie)
    if (inst == ir::alfie::kKey) return ir::alfie::kName;
    return inst.startsWith("sally") ? QStringLiteral("Sally") : inst.startsWith("selene") ? QStringLiteral("Selene") : QStringLiteral("Harry");
}

// Sally's set-up file (lists, laser) comes with the instrument's original software: the owner points LibreIR at that
// folder once; nothing is copied or shipped.
bool MainWindow::instrumentFilesDialog() {
    if (!m_session.isAdmin() && m_session.restricted()) {
        QMessageBox::information(this, "Instrument files", "Instrument files locked. Ask the administrator.");
        return false;
    }
    QMessageBox intro(QMessageBox::Information, "Sally's instrument files",
                      "Sally needs one file from the instrument's original software on its PC: the bench set-up "
                      "(Ifs66vs.nta or Ifs66vs.nti), with its lists and laser. Choose the folder that holds it (the "
                      "original software's program folder, or a copy of the file).",
                      QMessageBox::Ok | QMessageBox::Cancel, this);
    intro.button(QMessageBox::Ok)->setText("Choose folder…");
    if (intro.exec() != QMessageBox::Ok) return false;
    const QString dir = QFileDialog::getExistingDirectory(this, "Folder with Sally's instrument files",
                                                          m_settings->value("sally/files", QDir::rootPath()).toString());
    if (dir.isEmpty()) return false;
    sally::BoardFiles f;
    QString why;
    if (!sally::readBoardFiles(dir, "Ifs66vs", &f, &why, 84, true)) {
        QMessageBox::warning(this, "Instrument files", why);
        return false;
    }
    m_settings->setValue("sally/files", dir);
    m_session.setSallyFiles(dir);
    QMessageBox::information(this, "Instrument files",
                             QStringLiteral("Found in %1:\n\nBench set-up: %2").arg(QDir::toNativeSeparators(dir), f.optionsName));
    return true;
}

// Another instrument just ends the connection there is (Connect connects). Refused while a job runs (refresh() disables the menu then).
bool MainWindow::onInstrumentChosen(const QString& to) {
    if (!simulatorRefusal().isEmpty()) return false;
    const QScopedValueRollback<bool> switching(m_switching, true);   // (the disconnect refreshes the window too)
    if (m_session.isConnected()) run({{"cmd", "disconnect"}});
    m_settings->setValue("gui/instrument", to);
    QTimer::singleShot(0, this, &MainWindow::refresh);   // when the menu has changed
    return true;
}

QString MainWindow::simulatorRefusal() const {
    if (m_session.isActive() || m_disconnectWhenIdle) return QStringLiteral("A job is running: stop it first.");
    return {};
}

// The instrument menu's Simulator: the simulator instead of the spectrometer, with the same steps. It connects at once.
// Off: back to the spectrometer chosen last, not connected.
bool MainWindow::setPractice(bool on) {
    if (on != m_instBox->practice()) {
        if (!simulatorRefusal().isEmpty()) {
            refresh();
            return false;
        }
        const QScopedValueRollback<bool> switching(m_switching, true);
        if (m_session.isConnected()) run({{"cmd", "disconnect"}});
        if (on) connectSimulator();
        else m_instBox->endPractice();
    }
    refresh();
    return true;
}

// With the simulator (chosen, or connected from elsewhere) the test never reaches for a real bench.
QString MainWindow::seleneTestHost() const {
    if (m_instBox->practice() || m_session.simulated()) return QStringLiteral("selene-sim");
    return m_settings->value("selene/host", "10.10.0.1").toString();
}

// which spectrometer the simulator plays (left panel, Simulator)
QString MainWindow::simulatorHost() const {
    const QString h = m_settings->value("gui/simulator").toString();
    return h == "sally-sim" || h == "selene-sim" || h == ir::alfie::kKey + "-sim" ? h : QStringLiteral("sim");
}

void MainWindow::connectSimulator() {
    const QString host = simulatorHost();
    m_instBox->startPractice();
    run({{"cmd", "connect"}, {"host", host}});
}

void MainWindow::connectDialog() {
    if (m_disconnectWhenIdle) return;
    if (m_session.isConnected()) {   // the same button disconnects; asked only while a measurement runs
        if (m_session.state()["job"].toString() == "check_signal") return void(run({{"cmd", "disconnect"}}));   // stops it first
        if (m_session.state()["busy"].toBool() &&
            QMessageBox::question(this, "Disconnect", "Disconnect? The measurement in progress stops.") != QMessageBox::Yes)
            return;
        if (m_session.isActive()) {   // disconnected once it has stopped (refresh)
            m_disconnectWhenIdle = true;
            run({{"cmd", "stop"}, {"ask", false}});   // no question: the background before stays
        } else {
            run({{"cmd", "disconnect"}});
        }
        return;
    }
    if (m_instBox->practice()) return connectSimulator();
    const QString inst = m_instBox->key();
    if (inst == "sally") {   // the board's files from the instrument's original software, then the link
        if (m_session.sallyFiles().isEmpty() && !instrumentFilesDialog()) return;
        run({{"cmd", "connect"}, {"host", "sally"}});
        return;
    }
    QDialog d(this);
    d.setWindowTitle("Connect");
    auto* v = new QVBoxLayout(&d);
    auto* f = new QFormLayout;
    const bool selene = inst == "selene", alfie = inst == ir::alfie::kKey;
    const QString hostKey = selene || alfie ? inst + "/host" : "gui/host";
    auto* host = new QLineEdit(m_settings->value(hostKey, "10.10.0.1").toString());
    host->setToolTip("The spectrometer's network address");
    host->setReadOnly(!m_session.isAdmin());   // set by the administrator
    f->addRow(alfie ? ir::alfie::kName + " at" : selene ? QString("Selene at") : QString("Harry at"), host);
    QComboBox *stagePort = nullptr, *camera = nullptr;
    if (selene) {
        stagePort = new QComboBox;
        stagePort->addItem("None", QString());
        for (const QString& p : ir::mcl::Stage::ports()) stagePort->addItem(p, p);
        const QString saved = m_settings->value("selene/stage").toString();
        if (!saved.isEmpty() && stagePort->findData(saved) < 0) stagePort->addItem(saved, saved);
        stagePort->setCurrentIndex(std::max(0, stagePort->findData(saved)));
        stagePort->setToolTip("The serial port of the microscope's stage");
        stagePort->setEnabled(m_session.isAdmin());
        f->addRow("Stage on", stagePort);
        camera = new QComboBox;
        camera->addItem("None", QString());
        for (const auto& [id, name] : CameraView::cameras()) camera->addItem(name, id);
        camera->setCurrentIndex(std::max(0, camera->findData(m_settings->value("selene/camera").toString())));
        camera->setToolTip("The microscope's camera (USB video)");
        camera->setEnabled(m_session.isAdmin());
        f->addRow("Camera", camera);
    }
    v->addLayout(f);
    auto* note = new QLabel("This computer must be on the spectrometer's network. Close any other program that controls the "
                          "spectrometer.");
    note->setWordWrap(true);
    note->setProperty("role", "muted");
    v->addWidget(note);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText("Connect");
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    if (d.exec() != QDialog::Accepted) return;
    if (m_session.isAdmin()) m_settings->setValue(hostKey, host->text());
    if (stagePort && m_session.isAdmin()) m_settings->setValue("selene/stage", stagePort->currentData().toString());
    if (camera && m_session.isAdmin()) m_settings->setValue("selene/camera", camera->currentData().toString());
    run({{"cmd", "connect"}, {"host", (selene || alfie ? inst + "@" : QString()) + host->text().trimmed()}});
}

// Selene's stage: the simulator with Selene's simulator, else the port the administrator chose (if any)
void MainWindow::connectStage() {
    const QJsonObject st = m_session.state();
    if (m_stageTried || !m_signedIn || !st["capabilities"].toObject()["microscope"].toBool() ||
        st["stage"].toObject()["connected"].toBool())
        return;
    m_stageTried = true;
    const QString port = st["simulated"].toBool() ? QStringLiteral("sim") : m_settings->value("selene/stage").toString();
    if (port.isEmpty()) return;
    const QJsonObject r = m_session.handle({{"cmd", "stage"}, {"connect", port}});
    if (!r["ok"].toBool()) message("Stage: " + r["error"].toString(), true);
    refresh();
}

void MainWindow::pollStage() {
    const QJsonObject r = m_session.handle({{"cmd", "stage"}});
    if (!r["ok"].toBool()) {
        m_stagePos->setText("Stage: no answer");
        return;
    }
    const QJsonObject s = r["stage"].toObject();
    m_cameraView->setStagePosition(s["x"].toDouble(), s["y"].toDouble());
    const QLocale c(QLocale::English);
    auto um = [&](double v) { return c.toString(qint64(std::llround(v))).replace(',', QChar(0x2009)); };
    m_stagePos->setText(QStringLiteral("X %1  Y %2 µm%3").arg(um(s["x"].toDouble()), um(s["y"].toDouble()),
                                                              s["moving"].toBool() ? QStringLiteral(" …") : QString()));
}

// The camera: the simulated one with the simulator, else the one chosen in Connect
void MainWindow::fillCameras() {
    m_cameraView->setSource(m_session.state()["simulated"].toBool() ? QStringLiteral("sim")
                                                                    : m_settings->value("selene/camera").toString());
}

void MainWindow::saveCameraPicture() {
    const QImage img = m_cameraView->image();
    if (img.isNull()) return;
    const QJsonObject stage = m_session.handle({{"cmd", "stage"}})["stage"].toObject();
    QString name = m_session.state()["sample_name"].toString("sample");
    if (stage.contains("x"))
        name += QStringLiteral("_x%1_y%2").arg(qint64(std::llround(stage["x"].toDouble()))).arg(qint64(std::llround(stage["y"].toDouble())));
    QDir().mkpath(m_session.folder());
    QString path = m_session.folder() + "/" + name + ".png";
    for (int i = 2; QFileInfo::exists(path); ++i) path = m_session.folder() + QStringLiteral("/%1_%2.png").arg(name).arg(i);
    if (img.save(path)) message("Saved " + QFileInfo(path).fileName());
    else message("Cannot save " + QDir::toNativeSeparators(path), true);
}

void MainWindow::applySettings() {
    const bool minutes = m_unit->currentData().toString() == "minutes";
    m_scans->setVisible(!minutes);
    m_minutes->setVisible(minutes);
    run({{"cmd", "set"}, {"resolution", m_res->currentData().toDouble()}, {"scans", m_scans->value()},
         {"minutes", minutes ? m_minutes->value() : 0.0}, {"aperture_um", m_apt->currentData().toInt()},
         {"low", m_low->value()}, {"high", m_high->value()}});
}

void MainWindow::abortDialog() {
    const QString job = m_session.state()["job"].toString();
    if (job != "measure" && job != "background" && job != "film_check") {
        message("No measurement is running.");
        return;
    }
    QMessageBox box(QMessageBox::Warning, "Abort",
                    "Abort the measurement? The scans collected so far are discarded.",
                    QMessageBox::NoButton, this);
    QPushButton* abort = box.addButton("Abort", QMessageBox::DestructiveRole);
    QPushButton* keep = box.addButton("Keep measuring", QMessageBox::RejectRole);
    box.setDefaultButton(keep);   // Enter must not abort
    box.setEscapeButton(keep);
    box.exec();
    if (box.clickedButton() == abort) run({{"cmd", "abort"}, {"confirm", true}});
}

// the choices of one parameter (the bench's lists, read on connect) into a combo box; keeps the current code
static void fillChoices(QComboBox* c, const QJsonArray& list, const QString& current, const QString& suffix = {}) {
    QStringList sig;
    for (const QJsonValue& v : list) sig << v.toObject()["code"].toString();
    if (c->property("sig").toString() != sig.join('|')) {
        QSignalBlocker b(c);
        c->clear();
        for (const QJsonValue& v : list) c->addItem(v.toObject()["name"].toString() + suffix, v.toObject()["code"].toString());
        c->setProperty("sig", sig.join('|'));
    }
    QSignalBlocker b(c);
    c->setCurrentIndex(std::max(0, c->findData(current)));
}

void MainWindow::advancedDialog() {
    const QJsonObject st = m_session.state();
    const QJsonObject s = st["settings"].toObject(), ch = st["capabilities"].toObject()["choices"].toObject();
    QDialog d(this);
    d.setWindowTitle("Advanced settings");
    auto* v = new QVBoxLayout(&d);
    v->setSpacing(10);
    auto* intro = label("Instrument settings used for each measurement.", "muted");
    intro->setWordWrap(true);
    v->addWidget(intro);
    QMap<QString, QWidget*> w;
    auto combo = [&](const QString& key, const QString& list, const QString& tip) {
        auto* c = new QComboBox;
        const QJsonValue cur = s[key];
        fillChoices(c, ch[list].toArray(), cur.isString() ? cur.toString() : QString::number(cur.toInt()));
        auto showTip = [c, tip] { c->setToolTip(c->currentText() + "\n\n" + tip); };   // the whole name if cut short
        showTip();
        connect(c, &QComboBox::currentIndexChanged, c, showTip);
        w[key] = c;
        return c;
    };
    auto spin = [&](const QString& key, double lo, double hi, int dec, const QString& suffix, const QString& tip) {
        auto* sp = new QDoubleSpinBox;
        sp->setRange(lo, hi);
        sp->setDecimals(dec);
        sp->setSuffix(suffix);
        sp->setValue(s[key].toDouble());
        sp->setToolTip(tip);
        w[key] = sp;
        return sp;
    };
    auto form = [] {
        auto* f = new QFormLayout;
        f->setHorizontalSpacing(10);
        f->setVerticalSpacing(6);
        return f;
    };
    const bool admin = m_session.isAdmin();   // the administrator's groups are hidden for users
    QList<QLabel*> benchSecs, rangeSecs;
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(22);
    grid->setVerticalSpacing(8);
    auto adminGroup = [&](const QString& title, QFormLayout* f) {
        QVBoxLayout* in = nullptr;
        QFrame* fr = adminFrame(title, &in);
        in->addLayout(f);
        return fr;
    };
    auto* mine = form();
    mine->addRow(section("Measurement"));
    mine->addRow("Detector", combo("detector", "DTC", "The detector; MCT detectors need liquid nitrogen"));
    mine->addRow("Delay before measuring", spin("delay_measure", 0, 600, 0, " s", "Wait before the measurement starts"));
    mine->addRow("Measure the sample", spin("repeat", 1, 100, 0, " ×", "Measure the sample this many times, each saved as its own file"));
    mine->addRow("Delay between repeats", spin("repeat_delay", 0, 3600, 0, " s", "Wait between repeated measurements"));
    // the spectrum's calculation from the interferogram (on this computer; the last background and sample, and an
    // opened spectrometer file, are computed again when these change)
    auto* calc = form();
    QLabel* calcSec = section("Calculation");
    calc->addRow(calcSec);
    auto* zff = new QComboBox;
    for (int z : {1, 2, 4, 8}) zff->addItem(z == 2 ? QStringLiteral("2 (default)") : QString::number(z), QString::number(z));
    const QJsonObject calcNow = st["calculation"].toObject();
    zff->setCurrentIndex(std::max(0, zff->findData(QString::number(calcNow["zero_filling"].toInt(2)))));
    zff->setToolTip("Zero filling factor: more points between the same resolution elements (a smoother curve, not more resolution)");
    w["zero_filling"] = zff;
    calc->addRow("Zero filling", zff);
    auto* apod = new QComboBox;
    for (const QString& a : FtOptions::apodizations())
        apod->addItem(FtOptions::apodizationName(a) + (a == "bh3" ? " (default)" : QString()), a);
    apod->setCurrentIndex(std::max(0, apod->findData(calcNow["apodization"].toString("bh3"))));
    apod->setToolTip("Apodization: boxcar gives the narrowest bands with side lobes; Blackman-Harris the cleanest band "
                     "shapes, a little broader");
    w["apodization"] = apod;
    calc->addRow("Apodization", apod);
    auto* phase = new QComboBox;
    phase->addItem("Magnitude (default)", "magnitude");
    phase->addItem("Mertz", "mertz");
    phase->setCurrentIndex(std::max(0, phase->findData(calcNow["phase"].toString("magnitude"))));
    phase->setToolTip("Phase correction of double-sided sweeps: the magnitude cannot flip a band; Mertz keeps bands near 0 %T "
                      "at zero instead of on a small positive floor. Single-sided sweeps always use Mertz.");
    w["phase"] = phase;
    calc->addRow("Phase correction", phase);
    if (admin) {
        auto* optics = form();
        optics->addRow("Source", combo("source", "SRC", "The IR source"));
        optics->addRow("Beamsplitter", combo("beamsplitter", "BMS", "The beamsplitter fitted in the spectrometer"));
        optics->addRow("Optical filter", combo("filter", "OPF", "The optical filter"));
        optics->addRow("Scanner velocity", combo("velocity", "VEL", "Mirror speed as the laser fringe frequency"));
        const double wantedMax = st["instrument"].toString() == ir::alfie::kKey ? 11000 : 15800;   // below its laser
        QLabel* rangeSec = section("Acquired range");
        optics->addRow(rangeSec);
        rangeSecs << rangeSec;
        optics->addRow("High limit", spin("wanted_high", 0, wantedMax, 0, " cm⁻¹", "High wavenumber limit of the acquired data"));
        optics->addRow("Low limit", spin("wanted_low", 0, wantedMax, 0, " cm⁻¹", "Low wavenumber limit of the acquired data"));
        auto* signal = form();
        signal->addRow("Gain, sample", combo("gain_sample", "GNS", "Signal gain for sample measurements"));
        signal->addRow("Gain, background", combo("gain_background", "GNS", "Signal gain for background measurements"));
        signal->addRow("Preamp, sample", combo("preamp_sample", "PGN", "Preamplifier gain for sample measurements"));
        signal->addRow("Preamp, background", combo("preamp_background", "PGN", "Preamplifier gain for background measurements and Check signal"));
        signal->addRow("High-pass filter", combo("high_pass", "HPF", "High-pass filter on the detector signal"));
        signal->addRow("Low-pass filter", combo("low_pass", "LPF", "Low-pass filter on the detector signal"));
        QLabel* benchSec = section("Bench");
        signal->addRow(benchSec);
        benchSecs << benchSec;
        signal->addRow("Wait for", combo("wait_ready", "RDX", "Wait until the spectrometer reports this as ready"));
        signal->addRow("External trigger", combo("trigger", "SON", "Start on an external trigger signal"));
        auto* acq = form();
        acq->addRow("Mode", combo("acquisition", "AQM", "Interferogram acquisition mode"));
        acq->addRow("Correlation", combo("correlation", "CMA", "Correlation mode (checks on each scan)"));
        auto* phr = new QComboBox;
        {   // the bench's phase resolutions, coarsest first
            QList<double> pr;
            for (const QJsonValue& x : m_session.state()["capabilities"].toObject()["phase_resolutions"].toArray()) pr << x.toDouble();
            std::sort(pr.begin(), pr.end(), std::greater<double>());
            for (double x : pr) phr->addItem(QString::number(x) + " cm⁻¹", QString::number(x));
        }
        phr->setCurrentIndex(std::max(0, phr->findData(QString::number(s["phase_resolution"].toDouble()))));
        phr->setToolTip("Phase resolution");
        w["phase_resolution"] = phr;
        acq->addRow("Phase resolution", phr);
        acq->addRow("Delay after device change", spin("delay_device", 0, 600, 0, " s", "Wait after a source, detector or other device change"));
        auto* col0 = new QVBoxLayout;   // the calculation under the optics (the dialog stays low enough for 1536x864)
        col0->setSpacing(14);
        col0->addWidget(adminGroup("Optics", optics));
        col0->addLayout(calc);
        col0->addStretch(1);
        grid->addLayout(col0, 0, 0);
        grid->addWidget(adminGroup("Signal", signal), 0, 1, Qt::AlignTop);
        auto* col = new QVBoxLayout;
        col->setSpacing(14);
        col->addWidget(adminGroup("Acquisition", acq));
        col->addLayout(mine);
        col->addStretch(1);
        grid->addLayout(col, 0, 2);
    } else {
        auto* col = new QVBoxLayout;
        col->setSpacing(14);
        col->addLayout(mine);
        col->addLayout(calc);
        grid->addLayout(col, 0, 0, Qt::AlignTop);
    }
    v->addLayout(grid);
    // fits 1536x864 at 125 %: wide fields where the names are long (detector, acquisition mode), the lists show them whole
    static const QSet<QString> optic = {"source", "beamsplitter", "filter", "detector", "velocity", "wanted_high", "wanted_low"},
                               sig = {"gain_sample", "gain_background", "preamp_sample", "preamp_background",
                                      "high_pass", "low_pass", "wait_ready", "trigger"};
    {   // what this bench does not take is not shown (Sally has fewer settings than Harry)
        QSet<QString> unused;
        for (const QJsonValue& u : m_session.state()["capabilities"].toObject()["unused"].toArray()) unused << u.toString();
        for (auto it = w.begin(); it != w.end(); ++it) {
            if (!unused.contains(it.key())) continue;
            it.value()->hide();
            for (QLabel* l : d.findChildren<QLabel*>())
                if (l->buddy() == it.value()) l->hide();
        }
        for (QLabel* l : benchSecs) l->setVisible(!unused.contains("wait_ready") || !unused.contains("trigger"));
        for (QLabel* l : rangeSecs) l->setVisible(!unused.contains("wanted_high"));
        if (st["instrument"].toString() == "sally") {   // Sally's spectra come from its own calculation
            calcSec->hide();
            for (QWidget* x : {w["zero_filling"], w["apodization"], w["phase"]}) {
                x->hide();
                for (QLabel* l : d.findChildren<QLabel*>())
                    if (l->buddy() == x) l->hide();
            }
        }
    }
    for (auto it = w.begin(); it != w.end(); ++it) {
        it.value()->setFixedWidth(optic.contains(it.key()) ? 250 : sig.contains(it.key()) ? 135 : 270);   // fits 1536x864 at 125 %
        if (auto* c = qobject_cast<QComboBox*>(it.value())) c->view()->setMinimumWidth(320);
    }
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    bb->button(QDialogButtonBox::RestoreDefaults)->setText("Defaults");
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(bb->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &d, [&] {
        const QJsonObject def = m_session.state()["capabilities"].toObject()["defaults"].toObject();
        for (auto it = w.begin(); it != w.end(); ++it) {
            const QJsonValue x = def[it.key()];
            if (auto* c = qobject_cast<QComboBox*>(it.value()))
                c->setCurrentIndex(std::max(0, c->findData(x.isString() ? x.toString() : QString::number(x.toDouble()))));
            else if (auto* sp = qobject_cast<QDoubleSpinBox*>(it.value())) sp->setValue(x.toDouble());
        }
        zff->setCurrentIndex(zff->findData("2"));
        apod->setCurrentIndex(apod->findData("bh3"));
        phase->setCurrentIndex(phase->findData("magnitude"));
    });
    v->addWidget(bb);
    if (d.exec() != QDialog::Accepted) return;
    QJsonObject r{{"cmd", "set"}};
    static const QSet<QString> text = {"velocity", "low_pass", "acquisition", "apodization", "phase"};
    for (auto it = w.begin(); it != w.end(); ++it) {
        if (auto* c = qobject_cast<QComboBox*>(it.value())) {
            const QString code = c->currentData().toString();
            r[it.key()] = text.contains(it.key()) ? QJsonValue(code) : QJsonValue(code.toDouble());
        } else if (auto* sp = qobject_cast<QDoubleSpinBox*>(it.value())) {
            r[it.key()] = sp->value();
        }
    }
    run(r);
}

QJsonObject MainWindow::run(QJsonObject request, bool showError) {
    const QJsonObject r = m_session.handle(request);
    if (!r["ok"].toBool() && showError) {
        QString e = r["error"].toString();
        if (e.startsWith("busy with "))
            e = "Wait until the " + jobWords(e.mid(10).section(':', 0, 0), true).toLower() + " has finished, or press Stop.";
        message(e.left(1).toUpper() + e.mid(1), true);
    }
    refresh();
    return r;
}

// Who was signed in from outside is not at the spectrometer: nothing is started, moved or vented there. Stop and Abort always work.
QString MainWindow::outsideRefusal(const QJsonObject& r) {
    const QString cmd = r["cmd"].toString().toLower();
    if (m_signedIn && !m_signedInFromOutside) return {};
    static const QStringList moves{"background", "measure", "check_signal", "vacuum", "film_check", "microscope", "direct"};
    const QString no = m_signedIn ? QStringLiteral("Signed in from outside: only the simulator. Sign in at the window to use a spectrometer.")
                                  : QStringLiteral("Nobody is signed in. Sign in at the window to use a spectrometer.");
    if (cmd == "connect") {
        const QString host = r["host"].toString();
        // (the exact names: a computer may be called "something-sim". LIBREIR_DEMO_HOST: the pictures, before anybody signs in.)
        if (QStringList{"sim", "sally-sim", "selene-sim", "alfie-sim"}.contains(host)) return {};
        return !m_signedIn && !host.isEmpty() && host == qEnvironmentVariable("LIBREIR_DEMO_HOST") ? QString() : no;
    }
    if (cmd == "stage") {   // (a real stage may be there with a simulated bench)
        if (r.contains("disconnect")) return {};
        const bool real = r.contains("connect") ? r["connect"].toString() != "sim" : m_session.stageIsReal();
        return real || (m_session.isConnected() && !m_session.simulated()) ? no : QString();
    }
    const bool selfTest = cmd == "health" && r["check"].toBool();
    return (moves.contains(cmd) || selfTest) && m_session.isConnected() && !m_session.simulated() ? no : QString();
}

void MainWindow::message(const QString& text, bool error) {
    if (error && !text.isEmpty()) ++m_errorCount;
    m_message->setText(text);
    m_message->setProperty("role", error ? "warn" : "muted");
    repolish(m_message);
    m_message->setVisible(!text.isEmpty());
}

void MainWindow::setTheme(const QString& name, bool save) {
    if (save) m_settings->setValue("gui/theme", name);
    Theme::apply(qobject_cast<QApplication*>(QCoreApplication::instance()), name);
    for (QWidget* w : findChildren<QWidget*>()) w->update();
    if (m_filmDlg) m_filmDlg->refresh(true);
    refresh();
    showSpectra();
}

void MainWindow::refresh() {
    const Theme& th = Theme::current();
    const QJsonObject st = m_session.state();
    const bool connected = st["connected"].toBool(), busy = st["busy"].toBool();
    const QJsonObject bench = st["status"].toObject(), id = st["identity"].toObject();
    const QString job = st["job"].toString();
    m_simBox->setVisible(connected && st["simulated"].toBool());
    {   // the microscope (Selene)
        const bool scope = connected && st["capabilities"].toObject()["microscope"].toBool();
        m_scopeBox->setVisible(scope);
        if (scope) {
            QSignalBlocker b(m_beamBox);
            m_beamBox->setCurrentIndex(std::max(0, m_beamBox->findData(st["settings"].toObject()["channel"].toInt())));
            m_beamBox->setEnabled(!busy);
            const QJsonObject ms = st["microscope"].toObject();
            const QString view = ms["view"].toString(), mode = ms["mode"].toString();
            m_scopeIr->setChecked(view == "ir");
            m_scopeVis->setChecked(view == "vis");
            m_scopeRefl->setChecked(mode == "refl");
            m_scopeTrans->setChecked(mode == "trans");
            for (QPushButton* x : {m_scopeIr, m_scopeVis, m_scopeRefl, m_scopeTrans}) x->setEnabled(!busy);
        }
        if (!connected) m_stageTried = false;
        if (!scope && m_tabs->count() == 4) {   // the Camera tab only with the microscope
            if (m_tabs->currentIndex() == 3) m_tabs->setCurrentIndex(0);
            m_tabs->removeTab(3);
        } else if (scope && m_tabs->count() == 3) {
            m_tabs->addTab("Camera");
            m_tabs->setTabToolTip(3, "The microscope's camera; the cross marks the middle of the view");
        }
        m_tabs->setMinimumWidth(m_tabs->sizeHint().width());   // the layout does not follow a tab added later
        const bool cam = scope && m_tabs->currentIndex() == 3;
        if (cam && m_viewStack->currentIndex() != 1) fillCameras();
        const bool check = m_tabs->currentIndex() == 0 && st["shown"].toString() == "check";
        m_viewStack->setCurrentIndex(cam ? 1 : check ? 2 : 0);
        for (QWidget* x : QList<QWidget*>{m_ordA, m_ordT, m_baselineBtn, m_procBtn}) x->setVisible(!cam && !check);
        m_camSave->setVisible(cam);
        m_camSave->setEnabled(!m_cameraView->image().isNull() || m_cameraView->source() == "sim");
        if (scope && m_signedIn && !m_stageTried && !busy) QTimer::singleShot(0, this, &MainWindow::connectStage);
        const QJsonObject sto = st["stage"].toObject();
        const bool stage = scope && sto["connected"].toBool();
        m_stageNone->setVisible(scope && !stage);
        m_stageBox->setVisible(stage);
        if (stage) {
            const bool measuring = busy && (job == "measure" || job == "background");
            const bool joy = sto["joystick"].toBool();
            m_joyBtn->setChecked(joy);
            m_joyBtn->setEnabled(!measuring);
            for (QWidget* x : QList<QWidget*>{m_goBtn, m_goX, m_goY, m_stepBox}) x->setEnabled(!measuring && !joy);
            for (QPushButton* x : m_jog) x->setEnabled(!measuring && !joy);
            const QJsonObject tr = sto["travel"].toObject();
            m_goX->setRange(tr["x"].toArray()[0].toDouble(), tr["x"].toArray()[1].toDouble());
            m_goY->setRange(tr["y"].toArray()[0].toDouble(), tr["y"].toArray()[1].toDouble());
            if (!m_stageTimer->isActive()) {
                m_stageTimer->start(500);
                pollStage();
            }
        } else {
            m_stageTimer->stop();
        }
    }
    {
        QSignalBlocker b2(m_simFault);
        m_simFault->setCurrentIndex(std::max(0, m_simFault->findData(st["health"].toObject()["sim_fault"].toString("none"))));
        m_simFault->setEnabled(!busy);
        m_simBeam->setCurrentIndex(std::max(0, m_simBeam->findData(st["sim_beam"].toString())));
        m_simModel->setEnabled(!busy);
    }
    // instrument and Connect
    const bool simulated = connected && st["simulated"].toBool();
    const bool connecting = busy && job == "connect";
    {   // the menu shows what is connected (also from the local API)
        const QString kind = st["instrument"].toString();
        const QString shown = kind == "sally" || kind == "selene" || kind == ir::alfie::kKey ? kind : QStringLiteral("harry");
        if (simulated) m_instBox->startPractice();
        else if (connected && (m_instBox->practice() || shown != m_instBox->key())) m_instBox->select(shown);
        if (simulated) {
            QSignalBlocker b(m_simModel);
            m_simModel->setCurrentIndex(std::max(0, m_simModel->findData(kind.isEmpty() || kind == "harry" ? QStringLiteral("sim") : kind + "-sim")));
        }
    }
    if (m_disconnectWhenIdle && !busy)
        QTimer::singleShot(0, this, [this] {
            if (!m_disconnectWhenIdle || m_session.isActive()) return;
            m_disconnectWhenIdle = false;
            if (m_session.isConnected()) run({{"cmd", "disconnect"}});
            else refresh();
        });
    m_instBox->setEnabled(!busy && !m_disconnectWhenIdle);
    m_instBox->setToolTip(m_instBox->practice() ? QStringLiteral("Simulator: simulated spectra (the panel at the left chooses the spectrometer)")
                                                : QStringLiteral("The spectrometer to connect to, or the simulator"));
    if (m_filesAct) m_filesAct->setVisible(!m_session.restricted());
    const QString what = !connected ? QString()
                         : busy ? jobWords(job, false)
                         : bench["state"].toString() == "IDL"
                             ? (st["health"].toObject()["level"].toString() == "red" ? QStringLiteral("fault") : QStringLiteral("ready"))
                             : bench["state"].toString().toLower();
    m_pillModel->setText(connected && !simulated && !id["serial"].toString().isEmpty() ? "SN " + id["serial"].toString() + " · " + what : what);
    m_pillModel->setVisible(!what.isEmpty());
    m_connectBtn->setText(connecting ? QStringLiteral("Connecting…") : connected ? QStringLiteral("Disconnect") : QStringLiteral("Connect"));
    m_connectBtn->setEnabled(!connecting && !m_disconnectWhenIdle);
    m_connectBtn->setToolTip(connected ? QStringLiteral("Disconnect from the spectrometer") : QStringLiteral("Connect to the selected spectrometer"));
    const QString health = st["health"].toObject()["level"].toString("grey");
    m_pillName->setText(!connected ? (connecting ? QStringLiteral("Connecting") : QStringLiteral("Not connected"))
                        : health == "yellow" ? QStringLiteral("Warning")
                        : health == "red"    ? QStringLiteral("Fault")
                                             : QStringLiteral("Connected"));
    if (m_connectBtn->property("connected").toBool() != connected) {
        m_connectBtn->setProperty("connected", connected);
        repolish(m_connectBtn);
    }
    m_simBanner->setVisible(m_instBox->practice());
    setWindowTitle(simulated ? QStringLiteral("LibreIR — SIMULATOR") : QStringLiteral("LibreIR"));
    m_dot->setColor(connected ? healthColor(health) : connecting ? th.accent : th.faint);
    // vacuum
    auto vac = [&](const QString& state, const QJsonValue& p) {
        const QString pr = p.isDouble() ? QStringLiteral(" (%1 hPa)").arg(p.toDouble(), 0, 'f', 0) : QString();
        const bool changing = state.endsWith("ing");
        return QStringLiteral("<b style='color:%1'>%2</b>%3").arg(changing ? th.accentHover.name() : th.text.name(), state, pr);
    };
    const QJsonObject caps = st["capabilities"].toObject();
    const bool hasVac = caps["vacuum"].toBool(true);   // Sally: not from LibreIR yet (hidden, not greyed out)
    m_vacLabel->parentWidget()->setVisible(connected && hasVac);
    for (QWidget* w : QList<QWidget*>{m_vacSection, m_vacSample, m_ventS, m_evacS}) w->setVisible(hasVac);
    m_check->setVisible(caps["check_signal"].toBool(true));
    if (m_checkAct) m_checkAct->setVisible(caps["check_signal"].toBool(true));
    if (m_vacAct) m_vacAct->setVisible(hasVac);
    m_unit->setEnabled(!caps["unused"].toArray().contains(QJsonValue("minutes")));   // Sally counts scans only
    m_vacLabel->setText("Sample: " + vac(bench["vacuum_sample"].toString(), QJsonValue()) +
                        " · Bench: " + vac(bench["vacuum_bench"].toString(), QJsonValue()));
    m_vacSample->setText(connected ? vac(bench["vacuum_sample"].toString(), bench["pressure_sample_hpa"]) : QStringLiteral("—"));
    m_vacBench->setText(connected ? vac(bench["vacuum_bench"].toString(), bench["pressure_bench_hpa"]) : QStringLiteral("—"));
    for (QPushButton* b : {m_ventS, m_evacS, m_ventB, m_evacB}) b->setEnabled(connected && !busy);
    m_benchBox->setVisible(m_session.isAdmin() && hasVac);   // hidden, not greyed out, for users
    // background
    const QJsonObject bg = st["background"].toObject();
    // emptied, not hidden: hidden, its stretch went to the pill and the operator box
    QString bgText = "none yet";
    if (bg["valid"].toBool()) {
        const double age = bg["age_min"].toDouble();
        bgText = esc(bg["name"].toString()) + ", " + (age < 1 ? QStringLiteral("just now") : ageWords(int(age)) + " ago");
        if (!bg["matches_settings"].toBool()) bgText += QStringLiteral(" <span style='color:%1'>· settings changed</span>").arg(th.accentHover.name());
    }
    if (const QString part = bg["coverage"].toString(); bg["valid"].toBool() && !part.isEmpty())
        bgText += QStringLiteral(" <span style='color:%1'>· %2</span>").arg(th.accentHover.name(), part);
    if (m_bgAsk && bg["stopped"].toObject().isEmpty()) m_bgAsk->reject();   // answered or gone meanwhile
    m_bgLabel->setText(connected ? "Background: <b>" + bgText + "</b>" : QString());
    const QString elsewhere = bg["other_bench"].toString();   // it stayed with the bench it was measured on
    m_bgState->setText(!elsewhere.isEmpty() ? QStringLiteral("<span style='color:%1'>The background was measured on %2: measure a new background.</span>")
                                                  .arg(th.accentHover.name(), esc(elsewhere))
                       : !bg["valid"].toBool() ? QStringLiteral("No background yet: measure the empty beam.")
                       : bg["matches_settings"].toBool() ? "Background: <b>" + bgText + "</b>"
                       : QStringLiteral("<span style='color:%1'>The settings changed: measure a new background.</span>").arg(th.accentHover.name()));
    // buttons
    const bool bgOk = bg["valid"].toBool() && bg["matches_settings"].toBool();
    m_measure->setEnabled(connected && !busy && bgOk);
    m_measure->setText(busy && job == "measure" ? QStringLiteral("Measuring…") : QStringLiteral("Measure"));
    m_measure->setToolTip(!connected ? (QStringLiteral("Connect first")) : !bgOk ? QStringLiteral("Measure a background first")
                                                                              : QStringLiteral("Measure the sample"));
    m_newBg->setEnabled(connected && !busy);
    m_stop->setEnabled(busy && (job == "measure" || job == "background" || job == "check_signal" || job == "film_check"));
    const bool measuring = busy && (job == "measure" || job == "background" || job == "film_check");
    if (m_filmAct) m_filmAct->setVisible(connected && caps["film_check"].toBool());
    m_abort->setVisible(measuring);   // in place of Clear while a measurement runs
    m_clear->setVisible(!measuring);
    m_check->setEnabled(connected && !busy);   // Stop is the one button that ends it
    m_advBtn->setEnabled(!busy);
    // settings and estimate (recorded: 8.41 s for 10 scans at 4 cm-1)
    const QJsonObject s = st["settings"].toObject();
    {   // the bench's resolutions (finest and usual first as the bench lists them)
        QStringList res;
        for (const QJsonValue& r : caps["resolutions"].toArray()) res << r.toString();
        QStringList now;
        for (int i = 0; i < m_res->count(); ++i) now << QString::number(m_res->itemData(i).toDouble());
        if (!res.isEmpty() && res != now) {
            QSignalBlocker b(m_res);
            m_res->clear();
            for (const QString& r : res) m_res->addItem(r + " cm⁻¹", r.toDouble());
        }
        // what this bench does not have is hidden, not greyed out
        const QJsonArray unused = caps["unused"].toArray();
        const bool apt = !unused.contains(QJsonValue("aperture_um"));
        m_apt->setVisible(apt);
        m_aptLabel->setVisible(apt);
        m_live->setVisible(!unused.contains(QJsonValue("live_view")));
    }
    if (!m_res->hasFocus()) m_res->setCurrentIndex(std::max(0, m_res->findData(s["resolution"].toDouble())));
    {
        QJsonArray apt = st["capabilities"].toObject()["choices"].toObject()["APT"].toArray();
        if (!m_apt->hasFocus()) {
            fillChoices(m_apt, apt, QString::number(s["aperture_um"].toInt()));
            for (int i = 0; i < m_apt->count(); ++i) m_apt->setItemData(i, m_apt->itemData(i).toString().toInt());
            QSignalBlocker b(m_apt);
            m_apt->setCurrentIndex(std::max(0, m_apt->findData(s["aperture_um"].toInt())));
        }
    }
    {   // the sample changer
        // only a connected bench with a changer (not connected, the capabilities are empty: no changer either)
        const QJsonArray pos = caps["choices"].toObject()["SNR"].toArray();
        const bool has = connected && !pos.isEmpty() && !caps["unused"].toArray().contains(QJsonValue("sample_position"));
        m_changer->setVisible(has);
        if (has) {
            if (!m_spo->hasFocus()) fillChoices(m_spo, pos, QString::number(s["sample_position"].toInt()));
            if (!m_rpo->hasFocus()) fillChoices(m_rpo, pos, QString::number(s["background_position"].toInt()));
        }
    }
    if (!m_scans->hasFocus()) m_scans->setValue(s["scans"].toInt(10));
    const bool byTime = s["minutes"].toDouble() > 0;
    if (!m_minutes->hasFocus() && byTime) m_minutes->setValue(s["minutes"].toDouble());
    {
        QSignalBlocker b(m_unit);
        m_unit->setCurrentIndex(byTime ? 1 : 0);
    }
    m_scans->setVisible(!byTime);
    m_minutes->setVisible(byTime);
    m_scansLabel->setText(byTime ? QStringLiteral("Time") : QStringLiteral("Scans"));
    {
        QSignalBlocker b(m_live);
        m_live->setChecked(s["live_view"].toBool());
    }
    {   // what differs from the vendor software's defaults on Harry, in words
        const QJsonObject def = st["capabilities"].toObject()["defaults"].toObject(),
                          choices = st["capabilities"].toObject()["choices"].toObject();
        struct K { const char* key; const char* list; const char* what; };
        static const K keys[] = {{"source", "SRC", "source"}, {"beamsplitter", "BMS", "beamsplitter"},
                                 {"filter", "OPF", "filter"}, {"detector", "DTC", "detector"}, {"velocity", "VEL", "velocity"},
                                 {"gain_sample", "GNS", "sample gain"}, {"gain_background", "GNS", "background gain"},
                                 {"preamp_sample", "PGN", "sample preamp"}, {"preamp_background", "PGN", "background preamp"},
                                 {"high_pass", "HPF", "high-pass"}, {"low_pass", "LPF", "low-pass"},
                                 {"acquisition", "AQM", "mode"}, {"correlation", "CMA", "correlation"},
                                 {"wait_ready", "RDX", "wait for"}, {"trigger", "SON", "trigger"}};
        QStringList diff;
        for (const K& k : keys) {
            if (s[k.key] == def[k.key]) continue;
            const QString code = s[k.key].isString() ? s[k.key].toString() : QString::number(s[k.key].toInt());
            QString name = code;
            for (const QJsonValue& c : choices[k.list].toArray())
                if (c.toObject()["code"].toString() == code) name = c.toObject()["name"].toString();
            diff << QStringLiteral("%1 %2").arg(k.what, name);
        }
        if (s["wanted_high"] != def["wanted_high"] || s["wanted_low"] != def["wanted_low"])
            diff << QStringLiteral("acquired range %1–%2 cm⁻¹").arg(s["wanted_low"].toDouble()).arg(s["wanted_high"].toDouble());
        if (s["phase_resolution"] != def["phase_resolution"]) diff << QStringLiteral("phase resolution %1").arg(s["phase_resolution"].toDouble());
        if (s["delay_device"].toInt() || s["delay_measure"].toInt())
            diff << QStringLiteral("delays %1 s / %2 s").arg(s["delay_device"].toInt()).arg(s["delay_measure"].toInt());
        if (s["repeat"].toInt() > 1)
            diff << QStringLiteral("%1 repeats, %2 s apart").arg(s["repeat"].toInt()).arg(s["repeat_delay"].toInt());
        m_advSummary->setText(diff.isEmpty() ? QStringLiteral("Advanced: defaults")
                                             : "Advanced: " + diff.join(", "));
    }
    if (!m_low->hasFocus()) m_low->setValue(s["low"].toDouble(400));
    if (!m_high->hasFocus()) m_high->setValue(s["high"].toDouble(4000));
    const double secs = ScanSettings::fromJson(s, ScanSettings()).estimateSeconds();
    m_estimate->setText(QStringLiteral("Measuring time: ") + (s["repeat"].toInt() > 1 ? QStringLiteral("%1 × ").arg(s["repeat"].toInt()) : QStringLiteral("about ")) + human(secs));
    m_ordA->setChecked(st["ordinate"].toString() == "A");
    m_ordT->setChecked(st["ordinate"].toString() == "%T");
    {
        QSignalBlocker ob(m_cmpOffset), sb(m_cmpStep), ab(m_cmpAngle);
        const QJsonObject cmp = st["compare"].toObject();
        m_cmpOffset->setChecked(cmp["offset"].toBool());
        if (!m_cmpStep->hasFocus()) m_cmpStep->setValue(cmp["step"].toDouble());
        if (!m_cmpAngle->hasFocus()) m_cmpAngle->setValue(cmp["angle"].toInt());
        m_cmpStep->setVisible(m_cmpOffset->isChecked());
        m_cmpAngle->setVisible(m_cmpOffset->isChecked());
    }
    {
        const QJsonObject bl = st["baseline"].toObject();
        const QString method = bl["method"].toString("none");
        const int n = int(bl["points"].toArray().size());
        m_blNone->setChecked(method == "none");
        m_blRubber->setChecked(method == "rubberband");
        m_blPoints->setChecked(method == "points");
        if (method == "none") m_showBaseline = false;
        QSignalBlocker sb(m_blShow);
        m_blShow->setChecked(m_showBaseline);
        m_blShow->setEnabled(method != "none");
        m_baselineBtn->setText(method == "rubberband" ? QStringLiteral("Baseline: rubberband")
                               : method == "points"   ? QStringLiteral("Baseline: %1 point%2").arg(n).arg(n == 1 ? "" : "s")
                                                      : QStringLiteral("Baseline: none"));
        m_baselineBtn->setProperty("active", method != "none");
        repolish(m_baselineBtn);
        const bool picking = method == "points" && m_showBaseline && m_tabs->currentIndex() == 0;
        m_plot->setPicking(picking);
        m_blDone->setVisible(m_showBaseline && method != "none" && m_tabs->currentIndex() != 3);
        if (picking)
            message(n == 0 ? "Click on the plot where the spectrum should be zero, at least two points."
                           : "Click to add a point; click a point to remove it.");
        else if (m_message->text().startsWith("Click ")) message({});   // only the hint above
    }
    {   // processing
        const QJsonObject pc = st["processing"].toObject();
        Processing p;
        QString e;
        Processing::fromJson(pc, &p, &e);
        QString ct = p.chip();   // the peaks with their number, on what this tab shows: "smooth · 12 peaks"
        int npk = -1;            // -1: none picked (a 1st derivative, a single channel ...)
        if (p.peaks && m_tabs->currentIndex() == 2) {
            QVector<QVector<Peak>> cpk;
            const QVector<Spectrum> c = m_session.compared(&cpk);
            for (int i = 0; i < c.size(); ++i)
                if (c[i].meta.contains("peaks") && !c[i].meta["peaks"].toString().startsWith("not")) npk = std::max(npk, 0) + int(cpk[i].size());
        } else if (p.peaks && pc.contains("peak_list")) npk = int(pc["peak_list"].toArray().size());
        if (npk >= 0) ct.replace(QRegularExpression("peaks$"), QStringLiteral("%1 peaks").arg(npk));
        m_procBtn->setText("Processing: " + ct);
        m_procBtn->setProperty("active", p.isActive());
        repolish(m_procBtn);
        for (QAction* a : m_smoothActs) a->setChecked(a->data().toInt() == p.smooth);
        for (QAction* a : m_orderActs) {
            a->setChecked(a->data().toInt() == p.order);
            a->setEnabled(p.smooth > 0 || p.derivative > 0);
        }
        for (QAction* a : m_normActs) a->setChecked(a->data().toString() == p.normalise);
        for (QAction* a : m_derivActs) a->setChecked(a->data().toInt() == p.derivative);
        m_smoothMenu->setTitle(p.smooth > 0 ? QStringLiteral("Smooth: %1 points").arg(p.smooth) : QStringLiteral("Smooth: off"));
        const QString nt = p.normalise == "area" ? "total area" : p.normalise == "max" ? "maximum" : p.normalise == "minmax" ? "min-max"
                           : p.normalise == "region" ? QStringLiteral("area %1–%2 cm⁻¹").arg(p.regionHi).arg(p.regionLo)
                           : p.normalise == "offset" ? QStringLiteral("offset %1–%2 cm⁻¹").arg(p.regionHi).arg(p.regionLo) : "none";
        m_normMenu->setTitle("Normalise: " + nt);
        m_derivMenu->setTitle(p.derivative == 1 ? "Derivative: 1st" : p.derivative == 2 ? "Derivative: 2nd" : "Derivative: none");
        m_peaksMenu->setTitle(p.peaks ? QStringLiteral("Peaks: S/N %1").arg(p.snr) : QStringLiteral("Peaks: off"));
        {
            QSignalBlocker pb(m_peaksShow);
            m_peaksShow->setChecked(p.peaks);
        }
        m_peaksSnr->setText(QStringLiteral("Threshold: S/N %1…").arg(p.snr));
        m_peaksCopy->setEnabled(p.peaks && npk > 0);
        m_peaksSave->setEnabled(p.peaks && npk > 0);
        m_procNone->setEnabled(p.isActive());
    }
    // progress
    const QJsonObject pr = st["progress"].toObject();
    m_progress->setVisible(busy && pr["total"].toInt() > 0);
    m_progress->setRange(0, std::max(1, pr["total"].toInt()));
    m_progress->setValue(pr["done"].toInt());
    if (busy && pr["total"].toInt() > 0)
        m_readout->setText(QStringLiteral("scan %1 of %2").arg(pr["done"].toInt()).arg(pr["total"].toInt()) +
                           (pr["runs"].toInt() > 1 ? QStringLiteral(" · repeat %1 of %2").arg(pr["run"].toInt()).arg(pr["runs"].toInt())
                                                   : QString()));
    m_sampleNo->setText("");
    if (!m_sample->hasFocus() && m_sample->text() != st["sample_name"].toString()) m_sample->setText(st["sample_name"].toString());
    syncMethodBox();
    if (m_tabs->currentIndex() != 2)
        m_plot->setPlaceholder(connected ? (bg["valid"].toBool() ? "Press Measure." : "Measure a background first (empty beam).")
                                     : notConnectedText());
    const QString folder = st["folder"].toString(), rootDir = st["data_root"].toString();
    m_saving->setText(QStringLiteral("Saving to <span style='font-family:\"%1\"; color:%2'>%3/</span>")
                          .arg(Theme::mono(13).family(), th.text.name(),
                               esc(folder.startsWith(rootDir) ? QFileInfo(rootDir).fileName() + folder.mid(rootDir.size()) : folder)));
}

void MainWindow::rebuildCompareChips() {
    QList<QWidget*> keep;   // the two add buttons stay after the chips
    while (QLayoutItem* it = m_cmpChips->takeAt(0)) {
        if (it->widget() && it->widget()->property("add").toBool()) keep << it->widget();
        else delete it->widget();
        delete it;
    }
    const Theme& th = Theme::current();
    const QJsonArray list = m_session.state()["compare"].toObject()["spectra"].toArray();
    for (int i = 0; i < list.size(); ++i) {
        const QString part = list[i].toObject()["coverage"].toString();   // measured with fewer scans than asked for
        const QString guessed = list[i].toObject()["scale_guessed"].toString();   // a %T scale read from its values (JCAMP-DX, CSV)
        auto* b = new QPushButton(QStringLiteral("●  %1%2%3   ✕").arg(list[i].toObject()["name"].toString(), guessed.isEmpty() ? QString() : "†",
                                                                      part.isEmpty() ? QString() : " (" + part + ")"));
        b->setProperty("chip", true);
        b->setProperty("small", true);
        b->setCursor(Qt::PointingHandCursor);
        b->setToolTip(guessed.isEmpty() ? QStringLiteral("Remove from the comparison; the file is kept")
                                        : QStringLiteral("† Scale guessed: the file does not say whether its transmittance is a fraction or percent; %1. "
                                                         "Click to remove from the comparison; the file is kept.").arg(guessed));
        b->setStyleSheet(QStringLiteral("QPushButton { color: %1; }").arg(th.series(i).name()));
        connect(b, &QPushButton::clicked, this, [this, i] { run({{"cmd", "compare"}, {"remove", i}}); });
        m_cmpChips->addWidget(b);
    }
    for (QWidget* k : keep) m_cmpChips->addWidget(k);
}

void MainWindow::showSpectra() {
    const Theme& th = Theme::current();
    m_cmpBar->setVisible(m_tabs->currentIndex() == 2);
    m_noteLine->hide();
    m_readout->setToolTip({});   // (Compare sets its own)
    if (m_tabs->currentIndex() == 2) {
        rebuildCompareChips();
        QVector<QVector<Peak>> cpk;
        const QVector<Spectrum> c = m_session.compared(&cpk);
        QVector<PlotWidget::PeakMark> marks;
        QVector<double> snrs;
        for (int i = 0; i < cpk.size(); ++i) {
            const bool below = c[i].ordinate == kPercentT || c[i].meta["y_label"].toString().startsWith("d²");
            for (const Peak& k : cpk[i]) {
                marks << PlotWidget::PeakMark{k.x, k.y, th.series(i), below, int(i)};
                snrs << k.snr;
            }
        }
        {   // the strongest are labelled first
            QVector<int> idx(marks.size());
            std::iota(idx.begin(), idx.end(), 0);
            std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return snrs[a] > snrs[b]; });
            QVector<PlotWidget::PeakMark> sorted;
            for (int i : idx) sorted << marks[i];
            marks = sorted;
        }
        m_plot->setPeaks(marks);
        m_plot->setShowLambdaMax(false);
        m_plot->setAnchors({}, {});
        m_plot->setMarkers({}, {});
        QVector<QColor> cols;
        for (int i = 1; i < c.size(); ++i) cols << th.series(i);
        m_plot->setMainColour(th.series(0));
        m_plot->setOverlay(c.size() > 1 ? c.mid(1) : QVector<Spectrum>{}, cols);
        m_plot->setSideways(m_session.compareOffset() ? m_session.compareStepUsed() : 0, m_session.compareAngle());
        m_plot->setSpectra(c.isEmpty() ? Spectrum() : c.first(), {});
        if (c.isEmpty()) m_plot->setPlaceholder("Nothing to compare. Add the result or open files.");
        m_title->setText(QStringLiteral("Compare · %1 spectr%2").arg(c.size()).arg(c.size() == 1 ? "um" : "a"));
        bool mixed = false;   // a step could not be applied to every spectrum: their scales differ
        for (const Spectrum& x : c) mixed = mixed || x.meta.value("y_label") != c.first().meta.value("y_label") || x.ordinate != c.first().ordinate;
        m_readout->setText(c.isEmpty() ? QString() : c.first().ordinate + (m_session.compareOffset() ? " · offset" : "") +
                                                         (mixed ? QStringLiteral(" · <span style='color:%1'>scales differ</span>").arg(th.warn.name()) : QString()));
        if (mixed)
            m_readout->setToolTip("The processing could not be applied to every spectrum in the same way (see the "
                                  "processing line of each in the saved CSV).");
        else m_readout->setToolTip({});
        return;
    }
    m_plot->setMainColour({});
    m_plot->setSideways(0, 0);
    m_plot->setOverlay({}, {});
    m_plot->setPeaks({});
    if (m_tabs->currentIndex() == 1) {   // the single channels, background faint behind the sample
        const Spectrum sc = m_session.sampleChannel();
        const Spectrum bg = m_session.sampleBackground();
        m_plot->setShowLambdaMax(false);
        m_plot->setSpectra(sc.isEmpty() ? bg : sc, sc.isEmpty() ? Spectrum() : bg);
        m_title->setText(sc.isEmpty() ? (bg.isEmpty() ? QStringLiteral("No single channels yet") : bg.title)
                                      : bg.isEmpty() ? sc.title : sc.title + "  ·  background " + bg.title);
        m_readout->setText(sc.isEmpty() ? QString() : QStringLiteral("<span style='color:%1'>—</span> sample  "
                                                                     "<span style='color:%2'>—</span> background")
                                                          .arg(th.accent.name(), th.faint.name()));
        return;
    }
    if (m_session.state()["shown"].toString() == "check") {
        const QJsonObject st = m_session.state(), c = st["check_signal"].toObject();
        m_readout->clear();
        if (c["previews"].toInt() == 0) {
            m_title->setText("Check signal · waiting for the first curve");
            m_checkView->clear();
            return;
        }
        m_title->setText(QStringLiteral("Check signal · curve %1 · %2").arg(c["previews"].toInt()).arg(c["time"].toString()));
        m_checkView->setCurve(m_session.checkCurve(), c["peak_amplitude"].toDouble(), c["peak_point"].toInt(), m_session.checkCourse());
        return;
    }
    const Baseline bl = m_session.baseline();
    const bool raw = m_showBaseline && bl.method != "none";
    QVector<Peak> pk;   // the curve and its peaks from one snapshot
    const Spectrum s = raw ? m_session.shownRaw() : m_session.shownProcessed(&pk);
    const Processing pr = m_session.processing();
    // the strongest band only for absorbance on its own scale (the peaks show the bands when they are on)
    m_plot->setShowLambdaMax(raw || (!pr.peaks && pr.derivative == 0 && (pr.normalise == "none" || pr.normalise == "offset")));
    m_plot->setSpectra(s, {});
    if (!raw && pr.peaks) {
        const bool below = s.ordinate == kPercentT || s.meta.value("y_label").toString().startsWith("d²");
        std::sort(pk.begin(), pk.end(), [](const Peak& a, const Peak& b) { return a.snr > b.snr; });
        QVector<PlotWidget::PeakMark> marks;
        for (const Peak& k : pk) marks << PlotWidget::PeakMark{k.x, k.y, th.second, below};
        m_plot->setPeaks(marks);
    }
    if (raw) {
        const Spectrum curve = m_session.shownBaseline();
        m_plot->setOverlay(curve.isEmpty() ? QVector<Spectrum>{} : QVector<Spectrum>{curve}, {th.second});
        QVector<QPointF> dots;
        if (bl.method == "points")
            for (double p : bl.points) dots << QPointF(p, valueAt(curve, p));
        m_plot->setAnchors(dots, th.second);
    } else {
        m_plot->setOverlay({}, {});
        m_plot->setAnchors({}, {});
    }
    if (s.isEmpty()) {
        m_title->setText("No measurement yet");
        m_readout->clear();
        return;
    }
    // a simulated spectrum says so wherever it is shown, also after the simulator was left
    m_title->setText(s.meta["measured_on"].toString().startsWith("the simulator") ? displayName(s) + QStringLiteral(" (simulated)") : displayName(s));
    // with processing on, the y axis and the Processing chip say what is shown; the readout keeps to the baseline
    // (no room for the scans and resolution next to a long chip at 1536x864, 125 %)
    QStringList ro;
    if (s.ordinate == kSingleChannel) ro << "single channel";
    else if (raw || !pr.isActive())
        ro << s.ordinate << QStringLiteral("%1 scans").arg(s.meta["scans"].toInt())
           << QStringLiteral("%1 cm⁻¹").arg(s.meta["resolution"].toDouble());
    if (raw) ro << "raw, baseline in amber";
    else if (s.meta.contains("baseline")) ro << "baseline corrected";
    if (!raw && s.ordinate == kPercentT && (pr.normalise != "none" || pr.derivative > 0)) ro << "normalise, derivative: A only";
    QString note = measurementNotes(s.meta);   // what is not as asked for
    if (const QString hint = phaseHint(raw ? s : m_session.shownRaw()); !hint.isEmpty())   // (from A or %T, not processed) note = note.isEmpty() ? hint : note + " " + hint;
    m_noteLine->setText(note);
    m_noteLine->setVisible(!note.isEmpty());
    m_plot->setCut(cutBands(s));
    m_readout->setText(ro.join(" · "));
}

void MainWindow::runDemo() {
    // about 15 s: connect, a background, then the sample with its scans arriving live: the dialogue at 1/20 of real
    // time, the scans themselves slower, at a pace one can follow
    m_session.setSimTimeScale(0.05);
    ir::sally::setSimScanPace(15);
    if (!m_session.isConnected()) {
        m_session.handle({{"cmd", "connect"}, {"host", qEnvironmentVariable("LIBREIR_DEMO_HOST", "sim")}});
        m_session.waitIdle(30000);
    }
    m_session.handle({{"cmd", "set"}, {"live_view", true}});   // each scan shown as it arrives
    m_live->setChecked(true);
    m_tabs->setCurrentIndex(1);   // the background: the beam's single channel, building up scan by scan
    m_session.handle({{"cmd", "background"}});
    m_session.waitIdle(60000);
    m_tabs->setCurrentIndex(0);   // the sample: its absorbance
    ir::setSimFilm(QStringLiteral("protein"));   // amide I and II: the bands every biochemist knows
    m_session.handle({{"cmd", "sample"}, {"name", "BSA film"}});
    m_sample->setText("BSA film");
    m_session.handle({{"cmd", "measure"}});
    m_session.waitIdle(60000);
    // the next measurements as the simulator makes them by default (polystyrene, scans at their own pace)
    ir::setSimFilm(QString());
    ir::sally::setSimScanPace(1);
    refresh();
    showSpectra();
}

// ---------------------------------------------------------------- users

void MainWindow::setDemoPending() {
    m_demoPending = true;
    m_session.setSimTimeScale(0.05);
    ir::sally::setSimScanPace(15);
    m_session.handle({{"cmd", "connect"}, {"host", qEnvironmentVariable("LIBREIR_DEMO_HOST", "sim")}});
}

void MainWindow::signIn(const User& user, bool admin) {
    if (m_signedIn) signOut("signed out");
    if (m_signedIn) return;   // (signing out was refused: a measurement or a dialog)
    m_user = user;
    m_signedIn = true;
    m_signedInFromOutside = m_commands->running() || m_login->fromOutside();
    const QString slug = admin ? QStringLiteral("admin") : user.slug;
    const bool resumed = !m_resumeSlug.isEmpty() && m_resumeSlug == slug;
    if (!resumed && !m_resumeSlug.isEmpty()) {   // another user after an automatic sign-out: nothing of the last one's
        m_session.resetForNextUser();
        m_showBaseline = false;
        m_tabs->setCurrentIndex(0);
    }
    m_resumeSlug.clear();
    m_session.setUser(user.name, user.slug, admin);
    if (!resumed) m_session.loadDefaults();   // every session starts from the defaults, unless resumed
    QString e;
    if (!m_recorder->signIn(user.name, user.slug, user.group, admin, &e)) {   // not modal: remote control goes on
        auto* box = new QMessageBox(QMessageBox::Warning, "Usage log", e, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setWindowModality(Qt::NonModal);
        box->show();
    }
    m_lastInput = QDateTime::currentDateTime();
    showPage(m_main);
    message(resumed ? QStringLiteral("Signed in again: the settings and the background are as you left them.") : QString());
    updateForUser();
    refreshMethods();
    refresh();
    showSpectra();
    m_plot->setFocus();
    if (m_demoPending) {
        m_demoPending = false;
        QTimer::singleShot(50, this, [this] {
            if (m_session.isActive()) m_session.waitIdle(30000);   // still connecting
            runDemo();
        });
    }
}

bool MainWindow::signInBySlug(const QString& slug) {
    if (slug == "admin") {
        signIn(User{"Admin", {}, "admin", false, {}, {}}, true);
        return true;
    }
    UserStore s(m_session.dataRoot());
    s.load();
    const User* u = s.find(slug);
    if (!u) return false;
    signIn(*u, false);
    return true;
}

void MainWindow::signOut(const QString& how) {
    if (!m_signedIn) return;
    if (m_session.isActive()) {   // never in the middle of a measurement
        if (how == "signed out") message("Wait until the " + jobWords(m_session.state()["job"].toString(), true).toLower() +
                                         " has finished, or press Stop.", true);
        return;
    }
    if (QApplication::activeModalWidget() && QApplication::activeModalWidget() != m_warn) {   // a dialog is closing
        QTimer::singleShot(200, this, [this, how] { signOut(how); });
        return;
    }
    m_warn->hide();
    m_recorder->signOut(how);
    m_signedIn = false;
    const bool keep = how == "auto sign-out";   // the same user signing in again finds settings and background as left
    m_resumeSlug = keep ? m_user.slug : QString();   // the signed-in identity ("admin" for the administrator)
    m_session.clearUser();
    if (!keep) {
        m_session.resetForNextUser();
        m_session.loadDefaults();
        m_showBaseline = false;
        m_tabs->setCurrentIndex(0);
    }
    message({});
    showPage(m_login);
    m_login->reload(m_session.dataRoot(), instrumentName());
    updateForUser();
    refresh();
    showSpectra();
}

void MainWindow::updateForUser() {
    const bool admin = m_session.isAdmin();
    statusBar()->setVisible(m_signedIn);
    for (QAction* a : m_userOnly) a->setVisible(m_signedIn);
    for (QMenu* m : m_userMenus) m->menuAction()->setVisible(m_signedIn);
    m_userChip->setText("  " + (m_signedIn ? m_user.name : QStringLiteral("—")) + "  ▾");
    m_userChip->setIcon(personIcon(Theme::current().text));
    m_userMenu->clear();
    m_adminMenu->menuAction()->setVisible(m_signedIn && admin);
    m_adminIcon->setVisible(admin);
    m_advBtn->setToolTip(admin ? QStringLiteral("Source, detector, filters, scanner velocity, gains, acquisition mode, "
                                                "delays, trigger and repeated measurements.")
                               : QStringLiteral("Detector, delay before measuring and repeated measurements."));
    if (admin) {
        m_userMenu->addAction("Usage log…", this, [this] { openAdmin(0); });
        m_userMenu->addAction("Admin window…", this, [this] { openAdmin(1); });
        m_userMenu->addSeparator();
    }
    m_userMenu->addAction("My folder", this, [this] {
        QDir().mkpath(m_session.userFolder());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_session.userFolder()));
    });
    if (!admin) m_userMenu->addAction("Report a problem…", this, &MainWindow::reportProblem);
    m_userMenu->addSeparator();
    m_userMenu->addAction("Sign out", this, [this] { signOut("signed out"); });
}

void MainWindow::openAdmin(int tab) {
    if (!m_session.isAdmin()) return;
    AdminWindow::Hooks hooks;
    hooks.setDataRoot = [this](const QString& d) {
        m_settings->setValue("gui/data_root", d);
        m_session.setDataRoot(d);
        refreshMethods();
        refresh();
    };
    hooks.methodsChanged = [this] { refreshMethods(); };
    hooks.currentLog = m_recorder->row().log;
    AdminWindow w(&m_session, m_settings, hooks, this);
    w.showTab(tab);
    w.exec();
    refreshMethods();
}

void MainWindow::reportProblem() {
    QDialog d(this);
    d.setWindowTitle("Report a problem");
    auto* v = new QVBoxLayout(&d);
    auto* t = label("Describe the problem. The note is shown to the next user and to the administrator.", "muted");
    t->setWordWrap(true);
    v->addWidget(t);
    auto* text = new QPlainTextEdit;
    text->setPlaceholderText("For example: low signal with the ATR crystal");
    text->setMinimumSize(420, 120);
    v->addWidget(text);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    bb->button(QDialogButtonBox::Ok)->setText("Report");
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    if (d.exec() != QDialog::Accepted || text->toPlainText().trimmed().isEmpty()) return;
    m_recorder->problem(text->toPlainText());
    message("Problem noted in the usage log.");
}

void MainWindow::refreshMethods() {
    QSignalBlocker b(m_methodBox);
    m_methodBox->clear();
    m_methodBox->addItem("Current settings", QString());
    const QVector<Method> mine = listMethods(m_session.methodsDir(), false), lab = listMethods(m_session.labMethodsDir(), true);
    for (const Method& m : mine) {
        m_methodBox->addItem(m.name, m.path);
        m_methodBox->setItemData(m_methodBox->count() - 1, m.note.isEmpty() ? m.name : m.note, Qt::ToolTipRole);
    }
    if (!lab.isEmpty()) m_methodBox->insertSeparator(m_methodBox->count());
    for (const Method& m : lab) {
        m_methodBox->addItem(m.name + " · lab", m.path);
        m_methodBox->setItemData(m_methodBox->count() - 1, m.note.isEmpty() ? m.name : m.note, Qt::ToolTipRole);
    }
    syncMethodBox();
}

void MainWindow::syncMethodBox() {   // the method loaded, while the settings are still its own
    if (!m_methodBox || m_methodBox->view()->isVisible()) return;
    const QJsonObject m = m_session.state()["method"].toObject();
    int i = 0;
    if (m["matches_settings"].toBool()) {
        i = m_methodBox->findData(m["path"].toString());
        if (i < 0) {   // loaded from elsewhere
            m_methodBox->addItem(m["name"].toString(), m["path"].toString());
            i = m_methodBox->count() - 1;
        }
    }
    if (m_methodBox->currentIndex() != i) {
        QSignalBlocker b(m_methodBox);
        m_methodBox->setCurrentIndex(i);
    }
}

void MainWindow::saveMethodDialog() {
    QDialog d(this);
    d.setWindowTitle("Save the method");
    auto* v = new QVBoxLayout(&d);
    auto* f = new QFormLayout;
    const QJsonObject cur = m_session.state()["method"].toObject();
    auto* name = new QLineEdit(cur["lab"].toBool() ? QString() : cur["name"].toString());
    name->setMinimumWidth(320);
    auto* note = new QLineEdit;
    note->setPlaceholderText("What it is for (optional)");
    QString dir = m_session.methodsDir();
    auto* where = label(QDir::toNativeSeparators(dir), "muted");
    auto* choose = ghost("Choose…");
    auto* wr = new QHBoxLayout;
    wr->addWidget(where, 1);
    wr->addWidget(choose);
    f->addRow("Name", name);
    f->addRow("Note", note);
    f->addRow("Folder", wr);
    v->addLayout(f);
    connect(choose, &QPushButton::clicked, &d, [&] {
        const QString x = QFileDialog::getExistingDirectory(&d, "Folder for the method", dir);
        if (!x.isEmpty()) {
            dir = x;
            where->setText(QDir::toNativeSeparators(dir));
        }
    });
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    if (d.exec() != QDialog::Accepted || name->text().trimmed().isEmpty()) return;
    const QString path = dir + "/" + methodFileName(name->text());
    if (QFile::exists(path) &&
        QMessageBox::question(this, "Save the method", "Replace the method " + name->text().trimmed() + "? Its saved settings are overwritten.") != QMessageBox::Yes)
        return;
    if (run({{"cmd", "method_save"}, {"name", name->text()}, {"note", note->text()}, {"path", path}, {"replace", true}})["ok"].toBool())
        message("Method saved: " + QDir::toNativeSeparators(path));
    refreshMethods();
}

bool MainWindow::eventFilter(QObject* o, QEvent* e) {
    switch (e->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::KeyPress:
    case QEvent::Wheel:
    case QEvent::MouseMove:
        if (m_commands && m_commands->isOwn(e)) break;   // nobody is there
        if (m_warn && m_recorder && !m_warn->isVisible()) {   // the warning is answered with its button
            const QDateTime now = QDateTime::currentDateTime();
            if (m_lastInput.msecsTo(now) > 1000) {
                m_lastInput = now;
                m_recorder->activity();
            }
        }
        break;
    default:
        break;
    }
    return QMainWindow::eventFilter(o, e);
}

void MainWindow::idleTick() {
    if (!m_signedIn) return;
    const QDateTime now = QDateTime::currentDateTime();
    int limit = m_settings->value("admin/auto_signout_min", 15).toInt() * 60;
    if (qEnvironmentVariableIsSet("LIBREIR_AUTO_SIGNOUT_S")) limit = qEnvironmentVariableIntValue("LIBREIR_AUTO_SIGNOUT_S");
    if (m_session.isActive()) {   // a measurement, a background, Check signal, vacuum: activity
        m_lastInput = now;
        m_recorder->activity();
    }
    if (limit <= 0 || m_session.isActive()) {
        if (m_warn->isVisible()) m_warn->hide();
        return;
    }
    const qint64 idle = m_lastInput.secsTo(now);
    if (idle >= limit) {
        autoSignOut();
    } else if (idle >= limit - 60) {
        m_warnText->setText(QStringLiteral("Signing out in %1 s").arg(limit - idle));
        if (!m_warn->isVisible()) m_warn->show();
    } else if (m_warn->isVisible()) {
        m_warn->hide();
    }
}

void MainWindow::autoSignOut() {
    m_warn->hide();
    if (QWidget* p = QApplication::activePopupWidget()) p->close();
    for (int k = 0; k < 10; ++k) {   // dialogs left open are cancelled
        QWidget* w = QApplication::activeModalWidget();
        if (!w) break;
        if (auto* d = qobject_cast<QDialog*>(w)) d->reject();
        else w->close();
    }
    QTimer::singleShot(0, this, [this] { signOut("auto sign-out"); });
}

// ---------------------------------------------------------------- processing

void MainWindow::buildProcessingMenu() {
    auto* m = new QMenu(m_procBtn);
    m->setToolTipsVisible(true);
    auto send = [this](const QJsonObject& o) {
        QJsonObject r = o;
        r["cmd"] = "process";
        run(r);
    };
    auto group = [](QMenu* sub, QList<QAction*>* list, const QList<QPair<QString, QVariant>>& items) {
        auto* g = new QActionGroup(sub);
        for (const auto& it : items) {
            QAction* a = sub->addAction(it.first);
            a->setCheckable(true);
            a->setData(it.second);
            g->addAction(a);
            *list << a;
        }
    };
    m_smoothMenu = m->addMenu("Smooth");
    m_smoothMenu->setToolTipsVisible(true);
    group(m_smoothMenu, &m_smoothActs, {{"Off", 0}, {"5 points (light)", 5}, {"9 points", 9}, {"15 points", 15}, {"25 points (strong)", 25}});
    m_smoothActs.first()->actionGroup()->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);   // other sizes (API)
    m_smoothMenu->addSection("Polynomial order");
    // orders 2 and 3 smooth alike (a symmetric window), so 2 and 4 are offered
    group(m_smoothMenu, &m_orderActs, {{"Order 2", 2}, {"Order 4 (keeps narrow bands)", 4}});
    m_orderActs.first()->actionGroup()->setExclusionPolicy(QActionGroup::ExclusionPolicy::ExclusiveOptional);
    for (QAction* a : m_smoothActs) connect(a, &QAction::triggered, this, [send, a] { send({{"smooth", a->data().toInt()}}); });
    for (QAction* a : m_orderActs) connect(a, &QAction::triggered, this, [send, a] { send({{"order", a->data().toInt()}}); });
    m_smoothMenu->setToolTip("Savitzky-Golay smoothing over this many points");

    m_normMenu = m->addMenu("Normalise");
    group(m_normMenu, &m_normActs, {{"None", "none"}, {"Total area = 1", "area"}, {"Maximum = 1", "max"},
                                    {"Minimum 0, maximum 1", "minmax"}, {"Area in a region = 1…", "region"},
                                    {"Zero in a region (offset)…", "offset"}});
    for (QAction* a : m_normActs)
        connect(a, &QAction::triggered, this, [this, send, a] {
            const QString mode = a->data().toString();
            if (mode == "region" || mode == "offset") {
                if (!askRegion(mode)) refresh();   // cancelled: the menu shows the setting again
                return;
            }
            send({{"normalise", mode}});
        });
    m_normActs[4]->setToolTip("The area between two wavenumbers is 1, e.g. under a reference band");
    m_normActs[5]->setToolTip("The mean between two wavenumbers (a region without bands) is 0");
    m_normMenu->setToolTipsVisible(true);

    m_derivMenu = m->addMenu("Derivative");
    group(m_derivMenu, &m_derivActs, {{"None", 0}, {"1st derivative", 1}, {"2nd derivative", 2}});
    for (QAction* a : m_derivActs) connect(a, &QAction::triggered, this, [send, a] { send({{"derivative", a->data().toInt()}}); });

    m_peaksMenu = m->addMenu("Peaks");
    m_peaksShow = m_peaksMenu->addAction("Mark peaks");
    m_peaksShow->setCheckable(true);
    connect(m_peaksShow, &QAction::toggled, this, [send](bool on) { send({{"peaks", on}}); });
    m_peaksSnr = m_peaksMenu->addAction("Threshold: S/N 10…");
    connect(m_peaksSnr, &QAction::triggered, this, [this, send] {
        bool okIn = false;
        const double v = QInputDialog::getDouble(this, "Peaks", "Signal-to-noise threshold", m_session.processing().snr, 1, 1000, 0, &okIn);
        if (okIn) send({{"snr", v}, {"peaks", true}});
    });
    m_peaksMenu->addSeparator();
    m_peaksCopy = m_peaksMenu->addAction("Copy peak list");
    connect(m_peaksCopy, &QAction::triggered, this, [this] {   // of what this tab shows (Compare: every spectrum)
        QString t;
        if (m_tabs->currentIndex() == 2) {
            QVector<QVector<Peak>> cpk;
            const QVector<Spectrum> c = m_session.compared(&cpk, nullptr, false);   // heights without the stacking offset
            t = "spectrum\tcm-1\tvalue\tunit\tS/N\n";
            for (int i = 0; i < c.size(); ++i)
                for (const Peak& k : cpk[i])
                    t += QStringLiteral("%1\t%2\t%3\t%4\t%5\n").arg(c[i].title).arg(k.x, 0, 'f', 1).arg(k.y, 0, 'g', 5)
                             .arg(c[i].meta.value("y_label").toString(c[i].ordinate)).arg(k.snr, 0, 'f', 1);
        } else {
            QVector<Peak> pk;
            const Spectrum s = m_session.shownProcessed(&pk);
            t = "cm-1\t" + s.meta.value("y_label").toString(s.ordinate) + "\tS/N\n";
            for (const Peak& k : pk)
                t += QStringLiteral("%1\t%2\t%3\n").arg(k.x, 0, 'f', 1).arg(k.y, 0, 'g', 5).arg(k.snr, 0, 'f', 1);
        }
        QGuiApplication::clipboard()->setText(t);
        message("Peak list copied.");
    });
    m_peaksSave = m_peaksMenu->addAction("Save peak list…");
    connect(m_peaksSave, &QAction::triggered, this, [this, send] {
        const bool cmp = m_tabs->currentIndex() == 2;
        const Spectrum s = m_session.shown();
        const QString f = QFileDialog::getSaveFileName(this, "Save the peak list",
                                                       m_session.folder() + "/" + (cmp ? QStringLiteral("comparison") : s.title.isEmpty() ? QStringLiteral("spectrum") : s.title) +
                                                           "_peaks.csv",
                                                       "CSV (*.csv)");
        if (!f.isEmpty()) send({{"save_peaks", f}, {"source", cmp ? "compare" : "result"}});
    });
    m->addSeparator();
    m_procNone = m->addAction("None (all off)");
    connect(m_procNone, &QAction::triggered, this, [send] { send({{"clear", true}}); });
    connect(m_procBtn, &QPushButton::clicked, this, [this, m] {
        if (m_tabs->currentIndex() == 1) m_tabs->setCurrentIndex(0);
        refresh();   // the peak count of this tab
        m->exec(m_procBtn->mapToGlobal(QPoint(0, m_procBtn->height())));
    });
}

bool MainWindow::askRegion(const QString& mode) {
    const Processing p = m_session.processing();
    QDialog d(this);
    d.setWindowTitle(mode == "region" ? "Area in a region = 1" : "Zero in a region");
    auto* f = new QFormLayout(&d);
    auto spin = [](double v) {
        auto* s = new QDoubleSpinBox;
        s->setRange(10, 15000);
        s->setDecimals(0);
        s->setSuffix(" cm⁻¹");
        s->setValue(v);
        return s;
    };
    const bool had = p.regionHi > p.regionLo;
    QDoubleSpinBox* from = spin(had ? p.regionHi : mode == "region" ? 1800 : 2200);
    QDoubleSpinBox* to = spin(had ? p.regionLo : mode == "region" ? 1500 : 2000);
    f->addRow("From", from);
    f->addRow("To", to);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto check = [=] { bb->button(QDialogButtonBox::Ok)->setEnabled(from->value() != to->value()); };
    connect(from, &QDoubleSpinBox::valueChanged, &d, check);
    connect(to, &QDoubleSpinBox::valueChanged, &d, check);
    f->addRow(bb);
    if (d.exec() != QDialog::Accepted) return false;
    run({{"cmd", "process"}, {"normalise", mode}, {"region", QJsonArray{to->value(), from->value()}}});
    return true;
}
