#include "gui/filmdialog.h"
#include "gui/healthdialog.h"
#include "gui/theme.h"
#include "core/session.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QStyle>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

static QPixmap dot(const QColor& c) {
    QPixmap p(28, 28);
    p.setDevicePixelRatio(2);
    p.fill(Qt::transparent);
    QPainter g(&p);
    g.setRenderHint(QPainter::Antialiasing);
    g.setPen(Qt::NoPen);
    g.setBrush(c);
    g.drawEllipse(QRectF(0.5, 0.5, 13, 13));
    return p;
}
static QLabel* text(const char* role = nullptr) {
    auto* l = new QLabel;
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    if (role) l->setProperty("role", role);
    return l;
}
static QString number(const QJsonValue& v, int dec, bool sign = false) {
    if (!v.isDouble()) return QStringLiteral("—");
    const QString t = QString::number(std::abs(v.toDouble()), 'f', dec);
    const bool zero = t.toDouble() == 0;
    return (v.toDouble() < 0 && !zero ? QStringLiteral("−") : sign && !zero ? QStringLiteral("+") : QString()) + t;
}

FilmDialog::FilmDialog(ir::Session* session, QWidget* parent) : QDialog(parent), m_session(session) {
    setWindowTitle("Check with the built-in polystyrene");
    setObjectName("filmDialog");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(18, 16, 18, 14);
    v->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    m_dot = new QLabel;
    m_verdict = text("title");
    m_when = new QLabel;
    m_when->setProperty("role", "muted");
    top->addWidget(m_dot, 0, Qt::AlignTop);
    top->addWidget(m_verdict, 1);
    top->addWidget(m_when, 0, Qt::AlignTop);
    v->addLayout(top);
    m_note = text("info");
    v->addWidget(m_note);
    m_result = new QWidget;
    auto* row = new QHBoxLayout(m_result);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(18);
    m_table = new QTableWidget(0, 3);
    m_table->setObjectName("filmTable");
    m_table->setHorizontalHeaderLabels({"Reference", "Measured", "Shift, cm⁻¹"});
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(24);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionMode(QAbstractItemView::NoSelection);
    m_table->setFocusPolicy(Qt::NoFocus);
    row->addWidget(m_table, 3, Qt::AlignTop);
    auto* right = new QVBoxLayout;
    m_values = text();
    m_values->setTextFormat(Qt::RichText);
    right->addWidget(m_values);
    auto* what = text("section");
    what->setText("What to do");
    right->addSpacing(4);
    right->addWidget(what);
    m_advice = text();
    right->addWidget(m_advice);
    right->addStretch(1);
    row->addLayout(right, 4);
    v->addWidget(m_result, 1);
    v->addStretch(0);
    auto* buttons = new QHBoxLayout;
    m_start = new QPushButton("Start check");
    m_start->setObjectName("filmStart");
    m_start->setAutoDefault(false);
    m_start->setToolTip("Measure the empty beam, then the built-in film (16 scans at 4 cm⁻¹ each).");
    connect(m_start, &QPushButton::clicked, this, [this] {
        m_failed.clear();
        const QJsonObject r = m_session->handle({{"cmd", "film_check"}});
        if (!r["ok"].toBool()) m_failed = r["error"].toString();
        refresh();
    });
    auto* close = new QPushButton("Close");
    close->setAutoDefault(false);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(m_start);
    buttons->addStretch(1);
    buttons->addWidget(close);
    v->addLayout(buttons);
    connect(m_session, &ir::Session::jobFinished, this, [this](const QString& job, bool ok, const QString& e) {
        if (job != "film_check") return;
        m_failed = ok ? QString() : e == "stopped" || e == "aborted" ? QStringLiteral("Stopped; no result.") : "The check failed: " + e;
        refresh();
    });
    connect(m_session, &ir::Session::stateChanged, this, [this] { refresh(); });
    resize(720, 420);
    refresh();
}

void FilmDialog::refresh(bool again) {
    const QJsonObject st = m_session->state();
    const QJsonObject r = st["film_check"].toObject();
    const bool busy = st["busy"].toBool(), running = busy && st["job"].toString() == "film_check";
    const bool can = st["connected"].toBool() && st["capabilities"].toObject()["film_check"].toBool();
    m_start->setEnabled(can && !busy);
    if (!can) m_failed.clear();
    const bool shown = !r.isEmpty() && !running && m_failed.isEmpty();   // (after a failed check not the one before)
    m_start->setText(running ? QStringLiteral("Measuring…") : shown ? QStringLiteral("Check again") : QStringLiteral("Start check"));
    const char* role = m_failed.isEmpty() ? "info" : "warn";
    if (m_note->property("role").toString() != role) {
        m_note->setProperty("role", role);
        m_note->style()->unpolish(m_note);
        m_note->style()->polish(m_note);
    }
    m_note->setVisible(!shown);
    if (running) {
        const QJsonObject p = st["progress"].toObject();
        m_note->setText(QStringLiteral("%1 of 2: %2, %3 of %4 scans. Stop is in the main window.")
                            .arg(std::max(1, p["run"].toInt())).arg(p["run"].toInt() == 2 ? "the polystyrene film" : "the empty beam")
                            .arg(p["done"].toInt()).arg(p["total"].toInt()));
    } else {
        m_note->setText(!m_failed.isEmpty() ? m_failed
                        : can ? QStringLiteral("Take any sample out and close the sample compartment. The bench measures the empty beam, then the "
                                               "polystyrene film in its filter wheel, and compares the film's bands with certified positions. "
                                               "Your own background and settings are kept.")
                              : QStringLiteral("Connect to a spectrometer with a built-in polystyrene film."));
    }
    m_result->setVisible(shown);
    m_when->setVisible(shown);
    m_dot->setVisible(shown);
    m_verdict->setText(shown ? r["verdict"].toString() : running ? QStringLiteral("Checking") : !m_failed.isEmpty() ? QStringLiteral("No result") : QStringLiteral("No check yet"));
    if (!shown) {
        m_shown = {};
        return;
    }
    const Theme& th = Theme::current();
    m_dot->setPixmap(dot(healthColor(r["level"].toString())));
    if (r == m_shown && !again) return;
    m_shown = r;
    m_when->setText(QDateTime::fromString(r["time"].toString(), Qt::ISODate).toString("yyyy-MM-dd HH:mm"));
    const QJsonArray bands = r["bands"].toArray();
    m_table->setRowCount(int(bands.size()));
    for (int i = 0; i < bands.size(); ++i) {
        const QJsonObject b = bands[i].toObject();
        const bool off = !b["shift"].isDouble() || std::abs(b["shift"].toDouble()) > r["max_shift"].toDouble();
        const QString cells[] = {number(b["reference"], 2), b["found"].isDouble() ? number(b["found"], 2) : QStringLiteral("not found"),
                                 number(b["shift"], 2, true)};
        for (int c = 0; c < 3; ++c) {
            auto* it = new QTableWidgetItem(cells[c]);
            it->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            if (off && c > 0) it->setForeground(th.bad);
            m_table->setItem(i, c, it);
        }
    }
    m_table->setFixedHeight(m_table->horizontalHeader()->sizeHint().height() + 24 * int(bands.size()) + 4);
    auto line = [&](const QString& name, const QString& value, const QString& limit, bool good, bool stop = false) {
        return QStringLiteral("<tr><td style='padding-right:14px'>%1</td><td style='padding-right:14px; color:%4'><b>%2</b></td><td style='color:%5'>%3</td></tr>")
            .arg(name, value, limit, (good ? th.text : stop ? th.bad : th.warn).name(), th.muted.name());
    };
    auto above = [&](const char* v, const char* lim) { return r[v].isDouble() && r[v].toDouble() > r[lim].toDouble(); };
    const bool quiet = r["noise_percent_t"].isDouble() && r["noise_percent_t"].toDouble() <= r["max_noise_percent_t"].toDouble();
    const bool placed = r["largest_shift"].isDouble() && std::abs(r["largest_shift"].toDouble()) <= r["max_shift"].toDouble();
    m_values->setText("<table cellspacing='0' cellpadding='2'>" +
                      line("Largest shift", number(r["largest_shift"], 2, true) + " cm⁻¹", "limit ±" + number(r["max_shift"], 1) + " cm⁻¹", placed, true) +
                      line("Shift at 3000 cm⁻¹", number(r["shift_at_3000"], 2, true) + " cm⁻¹", "from all bands", true) +
                      line("Resolution, 2850 cm⁻¹", number(r["a_2850_2870"], 2) + " A", "above " + number(r["min_a_2850_2870"], 2) + " A", above("a_2850_2870", "min_a_2850_2870")) +
                      line("Resolution, 1583 cm⁻¹", number(r["a_1583_1589"], 2) + " A", "above " + number(r["min_a_1583_1589"], 2) + " A", above("a_1583_1589", "min_a_1583_1589")) +
                      line("Noise, RMS", number(r["noise_percent_t"], 3) + " %T", "below " + number(r["max_noise_percent_t"], 1) + " %T", quiet) +
                      (r["laser_measured"].isDouble()
                           ? line("Laser, measured", number(r["laser_measured"], 2) + " cm⁻¹", "nominal " + number(r["laser_wavenumber"], 2) + " cm⁻¹", true)
                           : QString()) + "</table>");
    QStringList advice;
    for (const QJsonValue& a : r["advice"].toArray()) advice << a.toString();
    m_advice->setText(advice.join("\n\n"));
}
