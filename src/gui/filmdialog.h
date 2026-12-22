#pragma once
// Check with the built-in polystyrene (Instrument menu, benches with a polystyrene film in their filter wheel): Start
// measures the empty beam and the film; the verdict, the bands' shifts, resolution and noise, and what to do. Not
// modal: Stop stays at hand in the window.
#include <QDialog>
#include <QJsonObject>

class QLabel;
class QPushButton;
class QTableWidget;
class QWidget;
namespace ir { class Session; }

class FilmDialog : public QDialog {
    Q_OBJECT
public:
    explicit FilmDialog(ir::Session* session, QWidget* parent = nullptr);
    void refresh(bool again = false);   // again: also what is shown already (another theme)

private:
    ir::Session* m_session;
    QJsonObject m_shown;
    QString m_failed;   // why the last check gave no result
    QLabel *m_dot = nullptr, *m_verdict = nullptr, *m_when = nullptr, *m_note = nullptr, *m_values = nullptr, *m_advice = nullptr;
    QWidget* m_result = nullptr;
    QTableWidget* m_table = nullptr;
    QPushButton* m_start = nullptr;
};
