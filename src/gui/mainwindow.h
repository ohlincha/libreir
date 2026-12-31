#pragma once
// The LibreIR window, laid out like LibreUVVis: a one-line header (instrument and Connect, vacuum, background, user),
// a collapsible panel on the left (method, advanced settings, the bench for the administrator; F9), the plot in the
// middle, and on the right everything for one measurement (sample, Measure / Stop, Check signal, background, scan
// settings, sample compartment). Nothing in the window scrolls at 1536x864 (125 %). Every action goes through Session::handle() with the JSON an agent would send.
#include "core/api.h"
#include "core/session.h"
#include "core/usage.h"
#include "core/users.h"

#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QSettings>

class QCheckBox;
class QComboBox;
class InstrumentMenu;
class QDockWidget;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QMenu;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QTabBar;
class QStackedWidget;
class Dot;
class FilmDialog;
class HealthDialog;
class LoginPage;
class PlotWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    bool setPractice(bool on);   // the instrument menu: Simulator or the spectrometer chosen last; false: refused (a job runs)
    QString simulatorRefusal() const;   // why the instrument cannot change now; empty when it can
    QString quitQuestion() const;       // what quitting now would stop, as a question; empty: nothing
    QString seleneTestHost() const;     // Help > Selene test: the bench it tries first (the simulator's with the simulator)
    class WindowCommands* commands() const { return m_commands; }
    bool signedIn() const { return m_signedIn; }
    MainWindow(const QString& serverName, const QString& settingsFile = {}, const QString& dataRoot = {},
               QWidget* parent = nullptr);
    ir::Session* session() { return &m_session; }
    QVariant setting(const QString& key, const QVariant& def = {}) const { return m_settings->value(key, def); }
    void setTheme(const QString& name, bool save);
    void runDemo();   // the simulator: a background, then a sample (screenshots, trying the program)
    void setDemoPending();   // connect to the simulator now; run the demo when someone signs in
    // users: the sign-in page, then the window; the administrator sees more
    void signIn(const ir::User& user, bool admin);
    bool signInBySlug(const QString& slug);   // screenshots: "admin" or a user's folder name
    void signOut(const QString& how);         // "signed out", "auto sign-out", "program closed"
    void openAdmin(int tab = 0);
    void setLeftPanelHidden(bool hidden);
    ~MainWindow() override;

protected:
    bool eventFilter(QObject* o, QEvent* e) override;
    void closeEvent(QCloseEvent* e) override;

private:
    QWidget* buildHeader();
    QWidget* buildPanel();
    QWidget* buildLeftPanel();
    QWidget* buildCentre();
    void buildMenus();
    void showHelp(const QString& page, const QString& title);   // Help ▸ Instructions, Methods and references
    void showNetworkHelp();
    void showPage(QWidget* page);   // the sign-in page or the main page
    void healthDialog();   // Diagnostics: the bench's health, one tab per part
    void seleneTestDialog();
    void filmDialog();   // Instrument > Check with the built-in polystyrene
    QJsonObject run(QJsonObject request, bool showError = true);
    void message(const QString& text, bool error = false);
    void refresh();
    void showSpectra();
    void connectDialog();
    bool onInstrumentChosen(const QString& to);
    QString simulatorHost() const;
    void connectSimulator();
    QString notConnectedText() const;
    bool instrumentFilesDialog();
    QString instrumentName() const;   // the bench this PC was last set to
    void vacuumMenu(QMenu* m);
    void applySettings();
    void advancedDialog();
    void abortDialog();
    void updateForUser();      // menus and admin-only controls shown or hidden
    void refreshMethods();     // the Method list: the user's methods, then the lab's
    void syncMethodBox();
    void saveMethodDialog();
    void reportProblem();
    void idleTick();
    void autoSignOut();

    ir::Session m_session;
    ir::ApiServer m_api;
    friend class WindowCommands;
    class WindowCommands* m_commands = nullptr;   // the window driven from outside
    bool m_signedInFromOutside = false;           // nobody signed in at the window: no real spectrometer
    QString outsideRefusal(const QJsonObject& request);
    int m_errorCount = 0;                         // error messages so far (a refusal is the answer to a command from outside)
    QSettings* m_settings;
    QString m_serverInfo;
    qint64 m_logSeq = 0;
    // header
    Dot* m_dot = nullptr;
    QPointer<FilmDialog> m_filmDlg;       // the check with the built-in polystyrene, likewise
    QPointer<HealthDialog> m_healthDlg;   // Diagnostics, not modal (one at a time)
    QLabel *m_pillName = nullptr, *m_pillModel = nullptr, *m_vacLabel = nullptr, *m_bgLabel = nullptr, *m_saving = nullptr;
    QPushButton* m_userChip = nullptr;
    InstrumentMenu* m_instBox = nullptr;   // which spectrometer
    QAction *m_filesAct = nullptr;
    QAction *m_filmAct = nullptr, *m_checkAct = nullptr, *m_vacAct = nullptr;   // hidden on a bench without them
    QWidget* m_vacSection = nullptr;
    QPushButton* m_connectBtn = nullptr;
    bool m_switching = false;            // the menu's choice is being carried out
    bool m_closing = false;              // Check signal is being stopped before the window closes
    bool m_disconnectWhenIdle = false;   // Disconnect during a measurement
    QLabel* m_simBanner = nullptr;
    // left panel (collapsible)
    QWidget *m_leftExpanded = nullptr, *m_leftStrip = nullptr, *m_benchBox = nullptr, *m_simBox = nullptr;
    // Selene's microscope: the beam (sample compartment / microscope), IR / visible, reflection / transmission
    QWidget* m_scopeBox = nullptr;
    QComboBox* m_beamBox = nullptr;
    QPushButton *m_scopeIr = nullptr, *m_scopeVis = nullptr, *m_scopeRefl = nullptr, *m_scopeTrans = nullptr;
    // its stage: position, joystick, arrow moves by a step, go to X/Y (µm)
    QWidget* m_stageBox = nullptr;
    QLabel *m_stagePos = nullptr, *m_stageNone = nullptr;
    QPushButton *m_joyBtn = nullptr, *m_goBtn = nullptr;
    QList<QPushButton*> m_jog;
    QComboBox* m_stepBox = nullptr;
    QDoubleSpinBox *m_goX = nullptr, *m_goY = nullptr;
    QTimer* m_stageTimer = nullptr;
    bool m_stageTried = false;
    // the microscope's camera: a centre tab (Selene)
    class CameraView* m_cameraView = nullptr;
    class QStackedWidget* m_viewStack = nullptr;
    class CheckView* m_checkView = nullptr;
    QComboBox* m_simBeam = nullptr;
    QLabel* m_noteLine = nullptr;
    QDialog* m_bgAsk = nullptr;   // the question about a background stopped early
    void askStoppedBackground();
    QPushButton* m_camSave = nullptr;
    void fillCameras();
    void saveCameraPicture();   // once per bench connection, once someone is signed in
    void connectStage();
    void pollStage();
    class QAction* m_hideLeft = nullptr;
    QMenu* m_userMenu = nullptr;
    // users
    QStackedWidget* m_stack = nullptr;
    LoginPage* m_login = nullptr;
    QWidget* m_main = nullptr;
    ir::UsageRecorder* m_recorder = nullptr;
    QString m_resumeSlug;   // signed out automatically: this user takes up where they left (background included)
    bool m_signedIn = false, m_demoPending = false;
    ir::User m_user;
    QList<QAction*> m_userOnly;   // menu entries hidden on the sign-in page
    QList<QMenu*> m_userMenus;
    QMenu* m_adminMenu = nullptr;
    QWidget* m_adminIcon = nullptr;
    // auto sign-out
    QDateTime m_lastInput;
    QTimer* m_idleTimer = nullptr;
    class QDialog* m_warn = nullptr;
    QLabel* m_warnText = nullptr;
    // centre
    QLabel *m_title = nullptr, *m_readout = nullptr, *m_message = nullptr;
    QTabBar* m_tabs = nullptr;
    QPushButton *m_ordA = nullptr, *m_ordT = nullptr, *m_baselineBtn = nullptr, *m_blDone = nullptr;
    class QAction *m_blNone = nullptr, *m_blRubber = nullptr, *m_blPoints = nullptr, *m_blShow = nullptr;
    // Processing (after the baseline): smooth, normalise, derivative, peaks; one chip with a menu
    QPushButton* m_procBtn = nullptr;
    class QMenu *m_smoothMenu = nullptr, *m_normMenu = nullptr, *m_derivMenu = nullptr, *m_peaksMenu = nullptr;
    QList<class QAction*> m_smoothActs, m_orderActs, m_normActs, m_derivActs;
    class QAction *m_peaksShow = nullptr, *m_peaksSnr = nullptr, *m_peaksCopy = nullptr, *m_peaksSave = nullptr,
                  *m_procNone = nullptr;
    void buildProcessingMenu();
    bool askRegion(const QString& mode);   // the region for normalise region/offset; false if cancelled
    bool m_showBaseline = false;   // the raw spectrum with its baseline (to place points) instead of the corrected one
    PlotWidget* m_plot = nullptr;
    QWidget* m_cmpBar = nullptr;           // Compare tab: one chip per spectrum, add, offset, save
    class QLayout* m_cmpChips = nullptr;   // a FlowLayout: the chips wrap onto more lines
    QPushButton* m_cmpOffset = nullptr;
    class QDoubleSpinBox* m_cmpStep = nullptr;   // the offset between spectra (0: automatic)
    class QSpinBox* m_cmpAngle = nullptr;        // degrees sideways
    void rebuildCompareChips();
    QProgressBar* m_progress = nullptr;
    // panel
    QLineEdit* m_sample = nullptr;
    QLabel* m_sampleNo = nullptr;
    QLabel* m_scansLabel = nullptr;
    QLabel* m_aptLabel = nullptr;
    QComboBox *m_simFault = nullptr, *m_simModel = nullptr;
    QPushButton *m_measure = nullptr, *m_stop = nullptr, *m_newBg = nullptr, *m_check = nullptr, *m_advBtn = nullptr,
                *m_clear = nullptr, *m_abort = nullptr;
    QComboBox *m_res = nullptr, *m_apt = nullptr, *m_unit = nullptr;
    QComboBox *m_spo = nullptr, *m_rpo = nullptr;   // the sample changer's positions (sample, background)
    QWidget* m_changer = nullptr;
    QSpinBox* m_scans = nullptr;
    QDoubleSpinBox *m_low = nullptr, *m_high = nullptr, *m_minutes = nullptr;
    QCheckBox* m_live = nullptr;
    QLabel* m_advSummary = nullptr;
    QLabel *m_estimate = nullptr, *m_bgState = nullptr, *m_vacSample = nullptr, *m_vacBench = nullptr;
    QPushButton *m_ventS = nullptr, *m_evacS = nullptr, *m_ventB = nullptr, *m_evacB = nullptr;
    QComboBox* m_methodBox = nullptr;
    // log
    QPlainTextEdit* m_comms = nullptr;   // the comms bar at the bottom
    QPlainTextEdit* m_log = nullptr;
    QDockWidget* m_logDock = nullptr;
    QMap<QString, QPointer<QDialog>> m_help;        // open help windows by page
};
