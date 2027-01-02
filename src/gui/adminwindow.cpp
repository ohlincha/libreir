#include "gui/adminwindow.h"

#include "core/methods.h"
#include "core/session.h"
#include "core/users.h"
#include "gui/theme.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QJsonArray>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTimer>
#include <QUrl>
#include <memory>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

using namespace ir;

static QString thousands(double v) {   // 31200 -> "31 200"
    QString s = QString::number(std::llround(v));
    for (int i = s.size() - 3; i > 0; i -= 3) s.insert(i, QChar(0x202F));
    return s;
}

static QString settingsSummary(const QJsonObject& s) {
    QStringList p;
    p << QStringLiteral("%1 cm⁻¹").arg(s["resolution"].toDouble());
    p << (s["minutes"].toDouble() > 0 ? QStringLiteral("%1 min").arg(s["minutes"].toDouble())
                                      : QStringLiteral("%1 scans").arg(s["scans"].toInt()));
    if (s["aperture_um"].toInt() > 0) p << QStringLiteral("%1 mm").arg(s["aperture_um"].toInt() / 1000.0);
    p << QStringLiteral("%1–%2 cm⁻¹").arg(s["high"].toDouble()).arg(s["low"].toDouble());
    return p.join(" · ");
}

namespace {
// the stylesheet's item rule hides an item's own background: paint it first (flagged rows)
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& i) const override {
        const QVariant bg = i.data(Qt::BackgroundRole);
        if (bg.canConvert<QBrush>()) p->fillRect(opt.rect, bg.value<QBrush>());
        QStyledItemDelegate::paint(p, opt, i);
    }
};
}  // namespace

static QTableWidget* table(const QStringList& heads) {
    auto* t = new QTableWidget(0, int(heads.size()));
    t->setItemDelegate(new RowDelegate(t));
    t->setHorizontalHeaderLabels(heads);
    t->verticalHeader()->hide();
    t->verticalHeader()->setDefaultSectionSize(38);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);
    t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);
    t->setShowGrid(false);
    t->setFocusPolicy(Qt::NoFocus);
    t->setWordWrap(false);
    t->horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    t->horizontalHeader()->setHighlightSections(false);
    t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    t->horizontalHeader()->setStretchLastSection(true);
    return t;
}

static QTableWidgetItem* cell(const QString& text, bool bold = false) {
    auto* it = new QTableWidgetItem(text);
    it->setToolTip(text.size() > 40 ? text : QString());
    if (bold) {
        QFont f = it->font();
        f.setBold(true);
        it->setFont(f);
    }
    return it;
}

// a table cell that sorts by a number (Qt::UserRole + 1) when it has one
class SortItem : public QTableWidgetItem {
public:
    using QTableWidgetItem::QTableWidgetItem;
    bool operator<(const QTableWidgetItem& o) const override {
        const QVariant a = data(Qt::UserRole + 1), b = o.data(Qt::UserRole + 1);
        if (a.isValid() && b.isValid()) return a.toDouble() < b.toDouble();
        return QTableWidgetItem::operator<(o);
    }
};

static QTableWidgetItem* sortCell(const QString& text, double key) {
    auto* it = new SortItem(text);
    it->setData(Qt::UserRole + 1, key);
    return it;
}

// the traffic light: 0 normal (green), 1 warning (orange), 2 error (red)
static QColor levelColour(int level) {
    const Theme& th = Theme::current();
    return level >= 2 ? QColor("#E5484D") : level == 1 ? QColor(th.name == "dark" ? "#F5A524" : "#D97706") : th.green;
}

static QIcon levelDot(int level) {
    QPixmap pm(24, 24);
    pm.setDevicePixelRatio(2);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(levelColour(level));
    p.drawEllipse(QPointF(6, 6), 4.5, 4.5);
    return QIcon(pm);
}

static QString hmm(int minutes) { return minutes < 60 ? QStringLiteral("%1 min").arg(minutes) : QStringLiteral("%1 h %2 min").arg(minutes / 60).arg(minutes % 60); }

static QPushButton* button(const QString& text) {
    auto* b = new QPushButton(text);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

AdminWindow::AdminWindow(Session* session, QSettings* settings, Hooks hooks, QWidget* parent)
    : QDialog(parent), m_session(session), m_settings(settings), m_hooks(std::move(hooks)) {
    setWindowTitle("Admin");
    setObjectName("adminWindow");
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(16, 12, 16, 12);
    v->setSpacing(12);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(8);
    m_tabGroup = new QButtonGroup(this);
    const QStringList names = {"Usage log", "Users", "Problems", "Signal trend", "Lab methods", "Settings"};
    for (int i = 0; i < names.size(); ++i) {
        auto* b = new QPushButton(names[i]);
        b->setProperty("tab", true);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        m_tabGroup->addButton(b, i);
        bar->addWidget(b);
        if (i == 2) m_problemsTab = b;
    }
    bar->addStretch(1);
    auto* exp = button("Export usage log…");
    exp->setProperty("command", "admin.export-csv");
    exp->setToolTip("Save the usage log as a CSV file");
    connect(exp, &QPushButton::clicked, this, &AdminWindow::exportCsv);
    bar->addWidget(exp);
    v->addLayout(bar);
    m_stack = new QStackedWidget;
    m_stack->addWidget(buildUsage());
    m_stack->addWidget(buildUsers());
    m_stack->addWidget(buildProblems());
    m_stack->addWidget(buildTrend());
    m_stack->addWidget(buildLabMethods());
    m_stack->addWidget(buildSettings());
    v->addWidget(m_stack, 1);
    connect(m_tabGroup, &QButtonGroup::idClicked, this, &AdminWindow::showTab);
    reload();
    showTab(0);
    resize(1180, 660);
}

void AdminWindow::showTab(int i) {
    m_tabGroup->button(i)->setChecked(true);
    m_stack->setCurrentIndex(i);
}

// ---------------------------------------------------------------- usage log

QWidget* AdminWindow::buildUsage() {
    m_usage = table({"Start", "End", "Duration", "User", "Group", "Spectra", "Vacuum at sign-out", "Check signal", "Sign-out",
                     "Notes / errors"});
    m_usage->setCursor(Qt::PointingHandCursor);
    m_usage->setToolTip("Click a session to see its log. Green: normal; orange: warnings; red: errors.");
    m_usage->setSortingEnabled(true);
    m_usage->setIconSize(QSize(12, 12));
    connect(m_usage, &QTableWidget::cellClicked, this, [this](int r) {
        const QTableWidgetItem* it = m_usage->item(r, 0);
        const int i = it ? it->data(Qt::UserRole).toInt() : -1;
        if (i >= 0 && i < m_rows.size()) openSession(m_rows[i]);
    });
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(8);
    m_usageFilter = new QLineEdit;
    m_usageFilter->setPlaceholderText("Filter by user or group");
    m_usageFilter->setClearButtonEnabled(true);
    m_usageFilter->setMaximumWidth(360);
    connect(m_usageFilter, &QLineEdit::textChanged, this, &AdminWindow::filterUsage);
    v->addWidget(m_usageFilter);
    v->addWidget(m_usage, 1);
    m_usageTotal = new QLabel;
    m_usageTotal->setProperty("role", "muted");
    v->addWidget(m_usageTotal);
    return w;
}

void AdminWindow::reload() {
    const QString root = m_session->dataRoot();
    m_rows = usage::read(root, &m_usageReadable);
    std::reverse(m_rows.begin(), m_rows.end());
    const Theme& th = Theme::current();
    QColor flag("#E5484D");
    flag.setAlphaF(th.name == "dark" ? 0.16 : 0.12);
    QColor warnTint = levelColour(1);
    warnTint.setAlphaF(th.name == "dark" ? 0.14 : 0.12);
    m_usage->setSortingEnabled(false);
    m_usage->setRowCount(0);
    m_problemRows.clear();
    for (int ri = 0; ri < m_rows.size(); ++ri) {
        const UsageRow& r = m_rows[ri];
        const int i = m_usage->rowCount();
        m_usage->insertRow(i);
        QStringList notes;
        for (const QString& p : r.problems) notes << "⚠ “" + p + "”";
        if (r.errors) notes << QStringLiteral("%1 error%2").arg(r.errors).arg(r.errors == 1 ? "" : "s");
        for (const QString& n : r.notes) notes << n.left(1).toUpper() + n.mid(1);
        const QString ended = !r.ended.isEmpty() ? r.ended : r.log == m_hooks.currentLog ? QStringLiteral("still signed in")
                                                                                       : QStringLiteral("not signed out");
        const bool vented = r.vacuum.contains("vent");
        const int level = r.level();
        auto* start = sortCell(r.start.toString("yyyy-MM-dd HH:mm"), double(r.start.toSecsSinceEpoch()));
        start->setIcon(levelDot(level));
        start->setData(Qt::UserRole, ri);
        start->setToolTip(level >= 2 ? QStringLiteral("Errors in this session") : level == 1 ? QStringLiteral("Warnings in this session")
                                                                                                : QString());
        const QList<QTableWidgetItem*> items = {
            start,
            sortCell(r.end.date() == r.start.date() ? r.end.toString("HH:mm") : r.end.toString("yyyy-MM-dd HH:mm"),
                     double(r.end.toSecsSinceEpoch())),
            sortCell(hmm(r.minutes()), r.minutes()),
            cell(r.user), cell(r.group), sortCell(QString::number(r.spectra), r.spectra), cell(r.vacuum.isEmpty() ? "—" : r.vacuum, vented),
            sortCell(r.signal < 0 ? QString() : thousands(r.signal), r.signal), cell(ended), cell(notes.join(" · "))};
        for (int c = 0; c < items.size(); ++c) {
            if (level >= 2 || (r.flagged() && !r.problems.isEmpty())) items[c]->setBackground(flag);
            else if (level == 1) items[c]->setBackground(warnTint);
            m_usage->setItem(i, c, items[c]);
        }
        if (!r.problems.isEmpty()) m_problemRows << r;
    }
    m_usage->setSortingEnabled(true);
    m_usage->sortItems(0, Qt::DescendingOrder);
    filterUsage();
    // problems: one row per note, newest first
    m_problems->findChild<QLabel*>("noProblems")->setVisible(m_problemRows.isEmpty());
    m_problems->setRowCount(0);
    int n = 0;
    QVector<UsageRow> expanded;
    for (const UsageRow& r : m_problemRows)
        for (const QString& p : r.problems) {
            const int i = m_problems->rowCount();
            m_problems->insertRow(i);
            m_problems->setItem(i, 0, cell(r.start.toString("yyyy-MM-dd HH:mm")));
            m_problems->setItem(i, 1, cell(r.user));
            m_problems->setItem(i, 2, cell(r.vacuum));
            m_problems->setItem(i, 3, cell(p));
            expanded << r;
            ++n;
        }
    m_problemRows = expanded;
    m_problemsTab->setText(n ? QStringLiteral("Problems (%1)").arg(n) : QStringLiteral("Problems"));
    // signal trend, oldest first
    QVector<QPair<QDateTime, double>> pts;
    for (int i = m_rows.size() - 1; i >= 0; --i)
        if (m_rows[i].signal >= 0) pts << qMakePair(m_rows[i].end.isValid() ? m_rows[i].end : m_rows[i].start, m_rows[i].signal);
    m_trend->setData(pts);
    m_trendNote->setText(pts.isEmpty() ? QStringLiteral("No Check signal levels yet.")
                                       : QStringLiteral("Peak amplitude in Check signal: the last check of each session (%1 sessions).").arg(pts.size()));
    reloadUsers();
    reloadMethods();
}

void AdminWindow::filterUsage() {
    const QString f = m_usageFilter ? m_usageFilter->text().trimmed() : QString();
    int n = 0, minutes = 0;
    for (int i = 0; i < m_usage->rowCount(); ++i) {
        const int ri = m_usage->item(i, 0)->data(Qt::UserRole).toInt();
        const UsageRow& r = m_rows[ri];
        const bool show = f.isEmpty() || r.user.contains(f, Qt::CaseInsensitive) || r.group.contains(f, Qt::CaseInsensitive);
        m_usage->setRowHidden(i, !show);
        if (show) ++n, minutes += r.minutes();
    }
    m_usageTotal->setText(m_usageReadable ? QStringLiteral("%1 session%2 · %3 signed in").arg(n).arg(n == 1 ? "" : "s", hmm(minutes)) : usage::unreadableText(m_session->dataRoot()));
}

void AdminWindow::openSession(const UsageRow& r) {
    QDialog d(this);
    d.setWindowTitle("Session log");
    auto* v = new QVBoxLayout(&d);
    auto* title = new QLabel(QStringLiteral("<b>%1</b>%2 · %3–%4 · %5").arg(r.user.toHtmlEscaped(),
                             r.group.isEmpty() ? QString() : " (" + r.group.toHtmlEscaped() + ")",
                             r.start.toString("yyyy-MM-dd HH:mm"), r.end.toString("HH:mm"), r.log.toHtmlEscaped()));
    title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    v->addWidget(title);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(12);
    auto* show = new QComboBox;
    show->addItems({"All", "Warnings and errors", "Errors"});
    show->setToolTip("Which entries are listed");
    bar->addWidget(new QLabel("Show"));
    bar->addWidget(show);
    auto* traffic = new QCheckBox("Instrument traffic");
    traffic->setChecked(true);
    bar->addWidget(traffic);
    auto* firstErr = button("First error");
    firstErr->setToolTip("Go to the first error in this session");
    bar->addWidget(firstErr);
    bar->addStretch(1);
    auto* counts = new QLabel;
    counts->setProperty("role", "muted");
    bar->addWidget(counts);
    v->addLayout(bar);
    auto* text = new QPlainTextEdit;
    text->setObjectName("trafficLog");
    text->setReadOnly(true);
    text->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    v->addWidget(text, 1);
    const QVector<QJsonObject> ev = usage::readSession(m_session->dataRoot(), r.log);
    int nWarn = 0, nErr = 0;
    for (const QJsonObject& e : ev) {
        const int l = usage::level(e);
        if (l >= 2) ++nErr;
        else if (l == 1) ++nWarn;
    }
    counts->setText(QStringLiteral("%1 error%2 · %3 warning%4").arg(nErr).arg(nErr == 1 ? "" : "s").arg(nWarn).arg(nWarn == 1 ? "" : "s"));
    firstErr->setEnabled(nErr > 0);
    auto firstErrorLine = std::make_shared<int>(-1);
    auto fill = [=] {
        const int minLevel = show->currentIndex();   // 0 all, 1 warnings and errors, 2 errors
        text->clear();
        *firstErrorLine = -1;
        int line = 0;
        QTextCursor cur(text->document());
        QTextCharFormat plain;
        plain.setForeground(Theme::current().text);
        for (const QJsonObject& e : ev) {
            const bool tr = e["kind"].toString().startsWith("traffic");
            const int level = usage::level(e);
            if ((tr && !traffic->isChecked() && level < 2) || level < minLevel) continue;
            const QString when = QDateTime::fromMSecsSinceEpoch(qint64(e["t"].toDouble() * 1000)).toString("HH:mm:ss");
            if (line) cur.insertBlock();
            QTextCharFormat dot = plain, body = plain;
            dot.setForeground(levelColour(level));
            if (level >= 2) body.setForeground(levelColour(2));
            cur.insertText(QStringLiteral("● "), dot);
            cur.insertText(when + "  " + (tr ? "    " : ""), plain);
            cur.insertText(usage::describe(e), body);
            if (level >= 2 && *firstErrorLine < 0) *firstErrorLine = line;
            ++line;
        }
        if (line == 0) text->setPlainText(ev.isEmpty() ? QStringLiteral("This session's log is not in the logs folder.")
                                                       : QStringLiteral("Nothing to show."));
        text->moveCursor(QTextCursor::Start);
    };
    auto goFirstError = [=] {
        if (*firstErrorLine < 0) return;
        QTextCursor c(text->document()->findBlockByNumber(*firstErrorLine));
        text->setTextCursor(c);
        text->centerCursor();
    };
    fill();
    connect(traffic, &QCheckBox::toggled, &d, [=] { fill(); });
    connect(show, &QComboBox::currentIndexChanged, &d, [=] { fill(); });
    connect(firstErr, &QPushButton::clicked, &d, goFirstError);
    auto* bb = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    d.resize(1080, 620);
    if (nErr) QTimer::singleShot(0, &d, goFirstError);   // opened from a session with errors: at the first one
    d.exec();
}

void AdminWindow::exportCsv() {
    bool readable = true;
    usage::read(m_session->dataRoot(), &readable);
    if (!readable) {   // exporting would write an empty log (perhaps over the real one)
        QMessageBox::warning(this, "Export CSV", usage::unreadableText(m_session->dataRoot()));
        return;
    }
    const QString f = QFileDialog::getSaveFileName(this, "Export the usage log", QDir::homePath() + "/usage.csv", "CSV (*.csv)");
    if (f.isEmpty()) return;
    QFile out(f);
    bool stillReadable = true;
    const QVector<UsageRow> now = usage::read(m_session->dataRoot(), &stillReadable);   // read again: it may have changed while the dialog was open
    if (!stillReadable) {
        QMessageBox::warning(this, "Export CSV", usage::unreadableText(m_session->dataRoot()));
        return;
    }
    const QByteArray b = usage::toCsv(now);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(b) != b.size())
        QMessageBox::warning(this, "Export usage log", "Not saved: " + f);
}

// ---------------------------------------------------------------- users

QWidget* AdminWindow::buildUsers() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* add = button("Add…");
    auto* ren = button("Rename…");
    auto* grp = button("Set group…");
    auto* merge = button("Merge into…");
    m_retire = button("Retire");
    auto* open = button("Open folder");
    open->setProperty("command", "admin.open-user-folder");   // (which page is in front changes the order of the controls)
    for (QPushButton* b : {add, ren, grp, merge, m_retire, open}) row->addWidget(b);
    row->addStretch(1);
    m_showRetired = new QCheckBox("Show retired users");
    row->addWidget(m_showRetired);
    v->addLayout(row);
    // (names given here: which page is in front changes the order of the controls)
    m_users = table({"Name", "Group", "Folder", "Sessions", "Last used", "Also known as"});
    m_users->setProperty("command", "admin.user-table");
    v->addWidget(m_users, 1);
    auto* note = new QLabel("Renaming keeps the folder. Merging moves the files of the first user into the folder of the "
                            "second. Retired users are hidden from the sign-in list; their files stay.");
    note->setProperty("role", "muted");
    note->setWordWrap(true);
    v->addWidget(note);
    connect(m_showRetired, &QCheckBox::toggled, this, &AdminWindow::reloadUsers);
    connect(m_users, &QTableWidget::itemSelectionChanged, this, [this] {
        UserStore s(m_session->dataRoot());
        s.load();
        const User* u = s.find(selectedUser());
        m_retire->setText(u && u->retired ? QStringLiteral("Restore") : QStringLiteral("Retire"));
    });
    auto store = [this] {
        UserStore s(m_session->dataRoot());
        s.load();
        return s;
    };
    auto fail = [this](const QString& e) { QMessageBox::warning(this, "Users", e); };
    connect(add, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        bool ok = false;
        const QString n = QInputDialog::getText(this, "Add a user", "Name", QLineEdit::Normal, {}, &ok).simplified();
        if (!ok || n.isEmpty()) return;
        QStringList like;
        for (const User& u : s.similar(n)) like << u.name;
        if (!like.isEmpty() &&
            QMessageBox::question(this, "Add a user", "Similar names are in the list: " + like.join(", ") + ".\n\nAdd " + n + " as a new user?") !=
                QMessageBox::Yes)
            return;
        const QString g = QInputDialog::getItem(this, "Add a user", "Group", s.groups(), -1, true, &ok);
        if (!ok) return;
        QString e;
        if (!s.add(n, g, nullptr, &e)) fail(e);
        reloadUsers();
    });
    connect(ren, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        bool ok = false;
        const QString n = QInputDialog::getText(this, "Rename", "Name", QLineEdit::Normal, u->name, &ok);
        QString e;
        if (ok && !n.trimmed().isEmpty() && !s.rename(u->slug, n, &e)) fail(e);
        reloadUsers();
    });
    connect(grp, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        bool ok = false;
        QStringList groups = s.groups();
        const QString g = QInputDialog::getItem(this, "Set group", u->name, groups, std::max(0, int(groups.indexOf(u->group))), true, &ok);
        QString e;
        if (ok && !s.setGroup(u->slug, g, &e)) fail(e);
        reloadUsers();
    });
    connect(merge, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        if (!u) return;
        const User from = *u;
        QStringList others;
        QStringList slugs;
        for (const User& o : s.users())
            if (o.slug != from.slug) others << o.name, slugs << o.slug;
        if (others.isEmpty()) return;
        bool ok = false;
        const QString into = QInputDialog::getItem(this, "Merge", "Merge " + from.name + " into", others, 0, false, &ok);
        if (!ok) return;
        const QString intoSlug = slugs[others.indexOf(into)];
        if (QMessageBox::question(this, "Merge", QStringLiteral("Merge %1 into %2? The files of %1 move to the folder of %2, "
                                                                "and %1 is removed from the list.").arg(from.name, into)) != QMessageBox::Yes)
            return;
        QString e;
        if (!s.merge(from.slug, intoSlug, &e)) fail(e);
        reloadUsers();
    });
    connect(m_retire, &QPushButton::clicked, this, [=] {
        UserStore s = store();
        const User* u = s.find(selectedUser());
        QString e;
        if (u && !s.setRetired(u->slug, !u->retired, &e)) fail(e);
        reloadUsers();
    });
    connect(open, &QPushButton::clicked, this, [=] {
        const QString slug = selectedUser();
        const QString dir = m_session->dataRoot() + (slug.isEmpty() ? QString() : "/" + slug);
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    return w;
}

QString AdminWindow::selectedUser() const {
    const int r = m_users->currentRow();
    return r >= 0 && m_users->item(r, 2) ? m_users->item(r, 2)->text() : QString();
}

void AdminWindow::reloadUsers() {
    UserStore s(m_session->dataRoot());
    s.load();
    QVector<User> list = s.users();
    std::sort(list.begin(), list.end(), [](const User& a, const User& b) { return nameKey(a.name) < nameKey(b.name); });
    const QString keep = selectedUser();
    m_users->setRowCount(0);
    for (const User& u : list) {
        if (u.retired && !m_showRetired->isChecked()) continue;
        int sessions = 0;
        QDateTime last;
        for (const UsageRow& r : m_rows)
            if (r.slug == u.slug) {
                ++sessions;
                if (!last.isValid() || r.start > last) last = r.start;
            }
        const int i = m_users->rowCount();
        m_users->insertRow(i);
        m_users->setItem(i, 0, cell(u.name + (u.retired ? QStringLiteral(" (retired)") : QString())));
        m_users->setItem(i, 1, cell(u.group));
        m_users->setItem(i, 2, cell(u.slug));
        m_users->setItem(i, 3, cell(QString::number(sessions)));
        m_users->setItem(i, 4, cell(last.isValid() ? last.toString("yyyy-MM-dd HH:mm") : QString()));
        m_users->setItem(i, 5, cell(u.aliases.join(", ")));
        if (u.slug == keep) m_users->selectRow(i);
    }
}

// ---------------------------------------------------------------- problems, trend

QWidget* AdminWindow::buildProblems() {
    m_problems = table({"Session", "User", "Vacuum at sign-out", "Note"});
    m_problems->setCursor(Qt::PointingHandCursor);
    m_problems->setToolTip("Click a problem to see the session's log");
    connect(m_problems, &QTableWidget::cellClicked, this, [this](int r) {
        if (r >= 0 && r < m_problemRows.size()) openSession(m_problemRows[r]);
    });
    auto* none = new QLabel("No problems.", m_problems);
    none->setObjectName("noProblems");
    none->setProperty("role", "muted");
    none->move(12, 48);
    return m_problems;
}

QWidget* AdminWindow::buildTrend() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    m_trendNote = new QLabel;
    m_trendNote->setProperty("role", "muted");
    v->addWidget(m_trendNote);
    m_trend = new TrendPlot;
    v->addWidget(m_trend, 1);
    return w;
}

void TrendPlot::paintEvent(QPaintEvent*) {
    const Theme& th = Theme::current();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), th.panel);
    p.setPen(th.border);
    p.drawRect(rect().adjusted(0, 0, -1, -1));
    if (m_p.isEmpty()) {
        p.setPen(th.muted);
        p.setFont(Theme::ui(14));
        p.drawText(rect(), Qt::AlignCenter, "No peak heights yet. Run Check signal.");
        return;
    }
    const QRectF plot = QRectF(rect()).adjusted(80, 28, -30, -58);
    double hi = 0;
    for (const auto& pt : m_p) hi = std::max(hi, pt.second);
    hi = hi > 0 ? hi * 1.15 : 1;
    const double step = std::pow(10, std::floor(std::log10(hi / 4)));
    const double tick = step * (hi / step / 4 > 5 ? 5 : hi / step / 4 > 2 ? 2 : 1);
    qint64 t0 = m_p.first().first.toSecsSinceEpoch(), t1 = m_p.last().first.toSecsSinceEpoch();
    if (t1 <= t0) t0 -= 3600, t1 += 3600;
    auto X = [&](const QDateTime& t) { return plot.left() + plot.width() * double(t.toSecsSinceEpoch() - t0) / double(t1 - t0); };
    auto Y = [&](double v) { return plot.bottom() - plot.height() * v / hi; };
    p.setFont(Theme::mono(12));
    for (double v = 0; v <= hi; v += tick) {
        p.setPen(th.border);
        p.drawLine(QPointF(plot.left(), Y(v)), QPointF(plot.right(), Y(v)));
        p.setPen(th.muted);
        p.drawText(QRectF(0, Y(v) - 9, plot.left() - 10, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(v, 'f', 0));
    }
    for (int k = 0; k <= 4; ++k) {   // dates along the bottom
        const QDateTime t = QDateTime::fromSecsSinceEpoch(t0 + (t1 - t0) * k / 4);
        const double x = plot.left() + plot.width() * k / 4;
        p.setPen(th.muted);
        const QRectF box = k == 0 ? QRectF(x, plot.bottom() + 8, 140, 18) : k == 4 ? QRectF(x - 140, plot.bottom() + 8, 140, 18)
                                                                           : QRectF(x - 70, plot.bottom() + 8, 140, 18);
        p.drawText(box, (k == 0 ? Qt::AlignLeft : k == 4 ? Qt::AlignRight : Qt::AlignHCenter) | Qt::AlignVCenter,
                   t.toString(t1 - t0 > 3 * 86400 ? "yyyy-MM-dd" : "MM-dd HH:mm"));
    }
    p.setFont(Theme::ui(12));
    p.drawText(QRectF(10, 4, width() - 20, 20), Qt::AlignLeft | Qt::AlignVCenter, "Peak height (ADC counts)");
    p.drawText(QRectF(plot.left(), plot.bottom() + 28, plot.width(), 20), Qt::AlignCenter, "Date and time");
    QPolygonF line;
    for (const auto& pt : m_p) line << QPointF(X(pt.first), Y(pt.second));
    p.setPen(QPen(th.accent, Theme::line(p)));
    p.drawPolyline(line);
    p.setBrush(th.accent);
    for (const QPointF& q : line) p.drawEllipse(q, 3.5, 3.5);
}

// ---------------------------------------------------------------- lab methods

QWidget* AdminWindow::buildLabMethods() {
    auto* w = new QWidget;
    auto* v = new QVBoxLayout(w);
    v->setContentsMargins(0, 0, 0, 0);
    auto* row = new QHBoxLayout;
    row->setSpacing(8);
    auto* save = button("Save the current settings as a lab method…");
    auto* imp = button("Import experiment files…");
    imp->setToolTip("Experiment files (.xpm) as lab methods, one per file");
    auto* del = button("Delete…");
    auto* open = button("Open folder");
    open->setProperty("command", "admin.open-method-folder");   // (which page is in front changes the order of the controls)
    row->addWidget(save);
    row->addWidget(imp);
    row->addWidget(del);
    row->addWidget(open);
    row->addStretch(1);
    v->addLayout(row);
    m_methods = table({"Name", "Settings", "Saved", "Note"});
    m_methods->setProperty("command", "admin.lab-method-table");
    v->addWidget(m_methods, 1);
    auto* note = new QLabel("Lab methods are listed for every user under Method in the side panel. Users can load them "
                            "and save copies in their own folder.");
    note->setProperty("role", "muted");
    note->setWordWrap(true);
    v->addWidget(note);
    connect(save, &QPushButton::clicked, this, [this] {
        QDialog d(this);
        d.setWindowTitle("Lab method");
        auto* dv = new QVBoxLayout(&d);
        auto* f = new QFormLayout;
        auto* name = new QLineEdit;
        name->setMinimumWidth(320);
        auto* note = new QLineEdit;
        f->addRow("Name", name);
        f->addRow("Note", note);
        dv->addLayout(f);
        auto* sum = new QLabel(settingsSummary(m_session->state()["settings"].toObject()));
        sum->setProperty("role", "muted");
        dv->addWidget(sum);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
        connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        dv->addWidget(bb);
        if (d.exec() != QDialog::Accepted || name->text().trimmed().isEmpty()) return;
        const QString path = m_session->labMethodsDir() + "/" + methodFileName(name->text());
        if (QFile::exists(path) &&
            QMessageBox::question(this, "Lab method", "Replace the lab method " + name->text().trimmed() + "? Its saved settings are overwritten.") != QMessageBox::Yes)
            return;
        const QJsonObject r = m_session->handle({{"cmd", "method_save"}, {"name", name->text()}, {"note", note->text()},
                                                 {"path", path}, {"replace", true}});
        if (!r["ok"].toBool()) QMessageBox::warning(this, "Lab method", r["error"].toString());
        reloadMethods();
        if (m_hooks.methodsChanged) m_hooks.methodsChanged();
    });
    connect(imp, &QPushButton::clicked, this, [this] {
        const QStringList files = QFileDialog::getOpenFileNames(this, "Import experiment files", QString(),
                                                                "Experiment files (*.xpm *.XPM)");
        if (files.isEmpty()) return;
        const QJsonObject r = m_session->handle({{"cmd", "method_import"}, {"paths", QJsonArray::fromStringList(files)}});
        if (!r["ok"].toBool()) {
            QMessageBox::warning(this, "Import", r["error"].toString());
            return;
        }
        QStringList lines;
        lines << QStringLiteral("%1 of %2 imported as lab methods.").arg(r["imported"].toArray().size()).arg(files.size());
        for (const QJsonValue& n : r["notes"].toArray()) lines << n.toString();
        QMessageBox::information(this, "Import", lines.join("\n"));
        reloadMethods();
        if (m_hooks.methodsChanged) m_hooks.methodsChanged();
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const int r = m_methods->currentRow();
        if (r < 0) return;
        const QString path = m_methods->item(r, 0)->data(Qt::UserRole).toString(), name = m_methods->item(r, 0)->text();
        if (QMessageBox::question(this, "Delete", "Delete the lab method " + name + "? Users can no longer load it.") != QMessageBox::Yes)
            return;
        QFile::remove(path);
        reloadMethods();
        if (m_hooks.methodsChanged) m_hooks.methodsChanged();
    });
    connect(open, &QPushButton::clicked, this, [this] {
        QDir().mkpath(m_session->labMethodsDir());
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_session->labMethodsDir()));
    });
    return w;
}

void AdminWindow::reloadMethods() {
    m_methods->setRowCount(0);
    for (const Method& m : listMethods(m_session->labMethodsDir(), true)) {
        const int i = m_methods->rowCount();
        m_methods->insertRow(i);
        auto* n = cell(m.name);
        n->setData(Qt::UserRole, m.path);
        m_methods->setItem(i, 0, n);
        m_methods->setItem(i, 1, cell(settingsSummary(m.settings)));
        m_methods->setItem(i, 2, cell(QDateTime::fromString(m.saved, Qt::ISODate).toString("yyyy-MM-dd HH:mm")));
        m_methods->setItem(i, 3, cell(m.note));
    }
}

// ---------------------------------------------------------------- settings

QWidget* AdminWindow::buildSettings() {
    auto* w = new QWidget;
    auto* outer = new QVBoxLayout(w);
    outer->setContentsMargins(0, 8, 0, 0);
    auto* f = new QFormLayout;
    f->setHorizontalSpacing(16);
    f->setVerticalSpacing(12);
    f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    // data folder
    auto* dr = new QHBoxLayout;
    m_dataDir = new QLabel(QDir::toNativeSeparators(m_session->dataRoot()));
    m_dataDir->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* change = button("Change…");
    dr->addWidget(m_dataDir, 1);
    dr->addWidget(change);
    connect(change, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, "Data folder", m_session->dataRoot());
        if (d.isEmpty()) return;
        if (m_hooks.setDataRoot) m_hooks.setDataRoot(d);
        m_dataDir->setText(QDir::toNativeSeparators(m_session->dataRoot()));
        reload();
    });
    f->addRow("Data folder", dr);
    // instrument address
    auto* host = new QLineEdit(m_settings->value("gui/host", "10.10.0.1").toString());
    host->setMaximumWidth(260);
    host->setToolTip("The spectrometer's network address");
    connect(host, &QLineEdit::editingFinished, this, [this, host] {
        if (!host->text().trimmed().isEmpty()) m_settings->setValue("gui/host", host->text().trimmed());
    });
    f->addRow("Instrument address", host);
    // auto sign-out
    auto* idle = new QComboBox;
    idle->setMaximumWidth(260);
    for (int m : {0, 5, 10, 15, 30, 60}) idle->addItem(m ? QStringLiteral("After %1 min without activity").arg(m) : QStringLiteral("Off"), m);
    idle->setCurrentIndex(std::max(0, idle->findData(m_settings->value("admin/auto_signout_min", 15).toInt())));
    idle->setToolTip("Never during a measurement, a background or Check signal");
    idle->setMinimumWidth(300);
    connect(idle, &QComboBox::activated, this, [this, idle] { m_settings->setValue("admin/auto_signout_min", idle->currentData().toInt()); });
    f->addRow("Auto sign-out", idle);
    // password
    auto* pw = button("Change…");
    connect(pw, &QPushButton::clicked, this, [this] {
        QDialog d(this);
        d.setWindowTitle("Administrator password");
        auto* dv = new QVBoxLayout(&d);
        auto* df = new QFormLayout;
        auto* cur = new QLineEdit, *n1 = new QLineEdit, *n2 = new QLineEdit;
        for (QLineEdit* e : {cur, n1, n2}) e->setEchoMode(QLineEdit::Password), e->setMinimumWidth(240);
        df->addRow("Current password", cur);
        df->addRow("New password", n1);
        df->addRow("Repeat", n2);
        dv->addLayout(df);
        auto* err = new QLabel;
        err->setProperty("role", "warn");
        err->hide();
        dv->addWidget(err);
        auto* bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
        dv->addWidget(bb);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        connect(bb, &QDialogButtonBox::accepted, &d, [&] {
            QString e;
            if (!admin::checkPassword(m_session->dataRoot(), cur->text())) e = "Wrong password.";
            else if (n1->text() != n2->text()) e = "The new passwords differ.";
            else admin::setPassword(m_session->dataRoot(), n1->text(), &e);
            if (!e.isEmpty()) {
                err->setText(e);
                err->show();
                return;
            }
            d.accept();
        });
        d.exec();
    });
    auto* pr = new QHBoxLayout;
    pr->addWidget(pw);
    pr->addStretch(1);
    f->addRow("Administrator password", pr);
    outer->addLayout(f);
    auto* note = new QLabel("Users, the usage log, lab methods and the password are kept in the data folder.");
    note->setProperty("role", "muted");
    note->setWordWrap(true);
    outer->addSpacing(10);
    outer->addWidget(note);
    outer->addStretch(1);
    return w;
}
