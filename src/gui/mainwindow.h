#pragma once
// The LibreIR window, laid out like LibreUVVis: a one-line header (instrument, vacuum, background, operator), the
// plot in the middle, and on the right everything for one measurement (sample, Measure / Clear / Stop, scan
// settings, background, vacuum). Every action goes through Session::handle() with the JSON an agent would send.
#include "core/api.h"
#include "core/session.h"

#include <QMainWindow>
#include <QSettings>

class QCheckBox;
class QComboBox;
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
class Dot;
class PlotWidget;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(const QString& serverName, const QString& settingsFile = {}, const QString& dataRoot = {},
               QWidget* parent = nullptr);
    ir::Session* session() { return &m_session; }
    QVariant setting(const QString& key, const QVariant& def = {}) const { return m_settings->value(key, def); }
    void setTheme(const QString& name, bool save);
    void runDemo();   // the simulator: a background, then a sample (screenshots, trying the program)

private:
    QWidget* buildHeader();
    QWidget* buildPanel();
    QWidget* buildCentre();
    void buildMenus();
    QJsonObject run(QJsonObject request, bool showError = true);
    void message(const QString& text, bool error = false);
    void refresh();
    void showSpectra();
    void connectDialog();
    void vacuumMenu(QMenu* m);
    void applySettings();
    void advancedDialog();
    void abortDialog();

    ir::Session m_session;
    ir::ApiServer m_api;
    QSettings* m_settings;
    QString m_serverInfo;
    qint64 m_logSeq = 0;
    // header
    Dot* m_dot = nullptr;
    QLabel *m_pillName = nullptr, *m_pillModel = nullptr, *m_vacLabel = nullptr, *m_bgLabel = nullptr, *m_saving = nullptr;
    QComboBox* m_operator = nullptr;
    // centre
    QLabel *m_title = nullptr, *m_readout = nullptr, *m_message = nullptr;
    QTabBar* m_tabs = nullptr;
    QPushButton *m_ordA = nullptr, *m_ordT = nullptr, *m_baselineBtn = nullptr, *m_blDone = nullptr;
    class QAction *m_blNone = nullptr, *m_blRubber = nullptr, *m_blPoints = nullptr, *m_blShow = nullptr;
    bool m_showBaseline = false;   // the raw spectrum with its baseline (to place points) instead of the corrected one
    PlotWidget* m_plot = nullptr;
    QWidget* m_cmpBar = nullptr;           // Compare tab: one chip per spectrum, add, offset, save
    class QLayout* m_cmpChips = nullptr;   // a FlowLayout: the chips wrap onto more lines
    QPushButton* m_cmpOffset = nullptr;
    void rebuildCompareChips();
    QProgressBar* m_progress = nullptr;
    // panel
    QLineEdit* m_sample = nullptr;
    QLabel* m_sampleNo = nullptr;
    QLabel* m_scansLabel = nullptr;
    QCheckBox* m_simFilm = nullptr;
    QPushButton *m_measure = nullptr, *m_stop = nullptr, *m_newBg = nullptr, *m_check = nullptr, *m_advBtn = nullptr;
    QComboBox *m_res = nullptr, *m_apt = nullptr, *m_unit = nullptr;
    QSpinBox* m_scans = nullptr;
    QDoubleSpinBox *m_low = nullptr, *m_high = nullptr, *m_minutes = nullptr;
    QCheckBox* m_live = nullptr;
    QLabel* m_advSummary = nullptr;
    QLabel *m_estimate = nullptr, *m_bgState = nullptr, *m_vacSample = nullptr, *m_vacBench = nullptr;
    QPushButton *m_ventS = nullptr, *m_evacS = nullptr, *m_ventB = nullptr, *m_evacB = nullptr;
    // log
    QPlainTextEdit* m_log = nullptr;
    QDockWidget* m_logDock = nullptr;
};
