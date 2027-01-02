#pragma once
// The administrator's window: Usage log | Users | Problems | Signal trend | Lab methods | Settings, and Export usage log.
// A row of the usage log (or a problem) opens that session's whole log.
#include "core/usage.h"

#include <QDialog>
#include <functional>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSettings;
class QStackedWidget;
class QTableWidget;
namespace ir { class Session; }

// Check signal's peak amplitude over time, one point per session
class TrendPlot : public QWidget {
public:
    explicit TrendPlot(QWidget* parent = nullptr) : QWidget(parent) { setMinimumHeight(240); }
    void setData(const QVector<QPair<QDateTime, double>>& points) { m_p = points; update(); }

protected:
    void paintEvent(QPaintEvent*) override;

private:
    QVector<QPair<QDateTime, double>> m_p;
};

class AdminWindow : public QDialog {
    Q_OBJECT
public:
    struct Hooks {
        std::function<void(const QString&)> setDataRoot;   // Settings: the data folder changed
        std::function<void()> methodsChanged;              // lab methods added or removed
        QString currentLog;                                // the admin's own session (shown as signed in)
    };
    AdminWindow(ir::Session* session, QSettings* settings, Hooks hooks, QWidget* parent = nullptr);
    void showTab(int i);

private:
    QWidget* buildUsage();
    QWidget* buildUsers();
    QWidget* buildProblems();
    QWidget* buildTrend();
    QWidget* buildLabMethods();
    QWidget* buildSettings();
    void reload();
    void reloadUsers();
    void reloadMethods();
    void openSession(const ir::UsageRow& r);
    void exportCsv();
    QString selectedUser() const;

    ir::Session* m_session;
    QSettings* m_settings;
    Hooks m_hooks;
    QVector<ir::UsageRow> m_rows;   // newest first
    bool m_usageReadable = true;   // logs/usage.csv could be read
    QVector<ir::UsageRow> m_problemRows;
    QButtonGroup* m_tabGroup = nullptr;
    QPushButton* m_problemsTab = nullptr;
    QStackedWidget* m_stack = nullptr;
    QTableWidget *m_usage = nullptr, *m_users = nullptr, *m_problems = nullptr, *m_methods = nullptr;
    QCheckBox* m_showRetired = nullptr;
    QPushButton* m_retire = nullptr;
    TrendPlot* m_trend = nullptr;
    QLabel *m_trendNote = nullptr, *m_dataDir = nullptr, *m_usageTotal = nullptr;
    QLineEdit* m_usageFilter = nullptr;
    void filterUsage();
};
