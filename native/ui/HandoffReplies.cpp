#include "ui/HandoffReplies.h"

#include "core/ReviewComments.h"
#include "ui/AgentHandoffDialog.h"
#include "ui/HandoffTransfer.h"
#include "ui/TestsPanel.h"
#include "ui/SequenceRuns.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTextDocument>
#include <QUuid>
#include <QVBoxLayout>
#include <QtConcurrentRun>
#include <algorithm>

namespace je {

namespace {

using R = HandoffReplies;

QString uuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QStringList states() {
    return {R::tr("Unanswered"), R::tr("Changed"), R::tr("No change needed"), R::tr("Needs clarification"), R::tr("Blocked")};
}

QString summary(const PackageItem& item) {
    QStringList lines{item.id};
    if (!item.path.isEmpty()) lines << item.path;
    if (item.line) lines << QStringLiteral("%1–%2").arg(item.line).arg(item.line + item.lines - 1);
    if (!item.node.isEmpty()) lines << item.node;
    if (!item.text.isEmpty()) lines << item.text;
    if (!item.link.isEmpty()) lines << QStringLiteral("→ %1").arg(item.link);
    return lines.join(" · ");
}

QString answer(const ReplyItem& item) {
    QStringList lines{states().at(static_cast<int>(item.state))};
    if (!item.path.isEmpty()) lines << QStringLiteral("%1:%2–%3").arg(item.path).arg(item.line).arg(item.line + item.lines - 1);
    if (!item.node.isEmpty()) lines << item.node;
    if (!item.note.isEmpty()) lines << item.note;
    if (!item.observation.isEmpty()) lines << item.observation;
    return lines.join(" · ");
}

QPushButton* button(QBoxLayout* parent, const QString& caption, const QString& name, std::function<void()> clicked) {
    auto* b = new QPushButton(caption);
    b->setAutoDefault(false);
    b->setObjectName(name);
    parent->addWidget(b);
    QObject::connect(b, &QPushButton::clicked, b, std::move(clicked));
    return b;
}

QPlainTextEdit* pane(QVBoxLayout* layout, const QString& name) {
    auto* view = new QPlainTextEdit;
    view->setObjectName(name);
    view->setReadOnly(true);
    view->setLineWrapMode(QPlainTextEdit::NoWrap);
    layout->addWidget(view, 1);
    return view;
}

template<class Fn>
auto readFile(QWidget* parent, Fn work) {
    using Result = std::invoke_result_t<Fn>;
    QDialog busy(parent);
    auto* layout = new QVBoxLayout(&busy);
    layout->addWidget(new QLabel(R::tr("Reading file…")));
    QFutureWatcher<Result> watcher;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &busy, &QDialog::accept);
    watcher.setFuture(QtConcurrent::run(std::move(work)));
    return busy.exec() == QDialog::Accepted ? watcher.result() : Result{};
}

bool save(QWidget* parent, const QByteArray& bytes, const QString& filename) {
    const auto path = QFileDialog::getSaveFileName(parent, R::tr("Save copy as…"), filename + ".json", "JSON (*.json)");
    if (path.isEmpty()) return false;
    struct Saving final : QDialog {
        using QDialog::QDialog;
        void reject() override {}
    };
    Saving busy(parent);
    busy.setWindowFlag(Qt::WindowCloseButtonHint, false);
    auto* layout = new QVBoxLayout(&busy);
    layout->addWidget(new QLabel(R::tr("Saving…")));
    QFutureWatcher<QString> watcher;
    QObject::connect(&watcher, &QFutureWatcherBase::finished, &busy, &QDialog::accept);
    watcher.setFuture(QtConcurrent::run(saveNewCopy, path, bytes));
    busy.exec();
    const auto error = watcher.result();
    if (!error.isEmpty()) QMessageBox::warning(parent, R::tr("Save copy as…"), error);
    return error.isEmpty();
}

class Composer : public QDialog {
    Q_DECLARE_TR_FUNCTIONS(HandoffReplies)
public:
    Composer(QWidget* parent, ReplySheet& sheet, const QList<PackageItem>& originals, const QString& selected, SequenceRuns* runs)
        : QDialog(parent), sheet_(sheet), originals_(originals), runs_(runs) {
        setWindowTitle(tr("Reply…"));
        resize(660, 580);
        auto* layout = new QVBoxLayout(this);
        auto* form = new QFormLayout;
        layout->addLayout(form);
        select_ = new QComboBox;
        select_->setObjectName("replyItems");
        select_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        int index = 0;
        for (const auto& item : originals_) {
            if (item.id == selected) index = select_->count();
            select_->addItem(summary(item));
        }
        form->addRow(tr("Original"), select_);
        select_->setCurrentIndex(index);
        auto* label = field(form, tr("Label"), sheet.label, 128);
        auto* previous = field(form, tr("Previous reply ID"), sheet.previous, 64);
        auto* tree = field(form, tr("Tree"), sheet.tree, 64);
        connect(label, &QLineEdit::textEdited, this, [this](const QString& text) { sheet_.label = text; preview(); });
        connect(previous, &QLineEdit::textEdited, this, [this](const QString& text) { sheet_.previous = text; preview(); });
        connect(tree, &QLineEdit::textEdited, this, [this](const QString& text) { sheet_.tree = text; preview(); });
        fields(form);
        auto* trialLine = new QHBoxLayout;
        layout->addLayout(trialLine);
        trials_ = new QComboBox;
        trials_->setObjectName("replyTrials");
        trials_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        trialLine->addWidget(trials_, 1);
        insert_ = button(trialLine, tr("Use trial observation"), "replyUseTrial", [this] { useTrial(); });
        connect(runs_, &SequenceRuns::changed, this, [this] { showTrials(); });
        info_ = new QLabel;
        info_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        info_->setWordWrap(true);
        info_->setTextFormat(Qt::PlainText);
        layout->addWidget(info_);
        preview_ = pane(layout, "replyPreview");
        save_ = button(layout, tr("Save reply…"), "replySave", [this] {
            if (!save(this, encodeReply(sheet_), sheet_.id)) return;
            sheet_.previous = sheet_.id;
            sheet_.id = uuid();
            accept();
        });
        connect(select_, &QComboBox::currentIndexChanged, this, [this] { showItem(); });
        showItem();
    }

private:
    QLineEdit* field(QFormLayout* form, const QString& title, const QString& text = {}, int limit = ReplySheet::kText) {
        auto* edit = new QLineEdit(text);
        edit->setMaxLength(limit);
        edit->setClearButtonEnabled(true);
        form->addRow(title, edit);
        return edit;
    }

    void fields(QFormLayout* form) {
        state_ = new QComboBox;
        state_->setObjectName("replyState");
        state_->addItems(states());
        form->addRow(tr("Reply"), state_);
        note_ = field(form, tr("Explanation"));
        note_->setObjectName("replyNote");
        path_ = field(form, tr("Relative path"));
        auto* row = new QHBoxLayout;
        form->addRow(tr("First line / count"), row);
        first_ = new QSpinBox;
        count_ = new QSpinBox;
        first_->setRange(1, 10000000);
        count_->setRange(1, 10000);
        for (auto* spin : {first_, count_}) {
            row->addWidget(spin);
            connect(spin, &QSpinBox::valueChanged, this, [this] { change(); });
        }
        node_ = field(form, tr("Full test node"));
        observation_ = field(form, tr("Observation"));
        for (auto* edit : {note_, path_, node_, observation_}) {
            connect(edit, &QLineEdit::textEdited, this, [this] { change(); });
        }
        connect(state_, &QComboBox::currentIndexChanged, this, [this] { change(); });
    }

    void showItem() {
        const auto& item = sheet_.items.at(select_->currentIndex());
        const QSignalBlocker a(state_), b(first_), c(count_);
        state_->setCurrentIndex(static_cast<int>(item.state));
        note_->setText(item.note);
        path_->setText(item.path);
        first_->setValue(item.line);
        count_->setValue(item.lines);
        node_->setText(item.node);
        observation_->setText(item.observation);
        showTrials();
        preview();
    }

    void showTrials() {
        const auto item = originals_.value(select_->currentIndex());
        const auto old = trials_->currentData();
        trials_->clear();
        if (item.kind == PackageItem::Criterion) {
            for (const int id : runs_->observations(sheet_.source, item.id)) {
                const auto sample = runs_->sample(id);
                trials_->addItem(QStringLiteral("#%1 · %2 · %3").arg(id).arg(trialStatusText(sample.trial.status()), sample.link.label()), id);
            }
        }
        trials_->setCurrentIndex(qMax(0, trials_->findData(old)));
        trials_->setVisible(trials_->count());
        insert_->setVisible(trials_->count());
    }

    void useTrial() {
        const int id = trials_->currentData().toInt();
        const auto item = originals_.value(select_->currentIndex());
        if (!runs_->observations(sheet_.source, item.id).contains(id)) return showTrials();
        if (!observation_->text().isEmpty() && QMessageBox::question(this, tr("Observation"),
            tr("Replace the observation with this local trial?"), QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)
            != QMessageBox::Yes) return;
        const auto text = runs_->observation(id);
        if (text.isEmpty() || text.size() > observation_->maxLength()) return;
        observation_->setText(text);
        change();
    }

    void change() {
        auto& item = sheet_.items[select_->currentIndex()];
        item = {item.id, static_cast<ReplyState>(state_->currentIndex()), note_->text(), path_->text(),
                path_->text().isEmpty() ? 0 : first_->value(), path_->text().isEmpty() ? 0 : count_->value(),
                node_->text(), observation_->text()};
        preview();
    }

    void preview() {
        const auto bytes = encodeReply(sheet_);
        const auto result = decodeReply(bytes);
        const int index = select_->currentIndex();
        int replied = 0;
        for (int i = 0; i < sheet_.items.size(); ++i) {
            const auto state = sheet_.items.at(i).state;
            if (state != ReplyState::Unanswered) ++replied;
            select_->setItemText(i, states().at(static_cast<int>(state)) + " · " + summary(originals_.at(i)).left(150));
        }
        const auto description = summary(originals_.at(index));
        info_->setToolTip(Qt::convertFromPlainText(description));
        info_->setText(info_->fontMetrics().elidedText(description, Qt::ElideRight, qMax(200, width() - 60)) + "\n" +
                       tr("%1 · %2/%3 replies · %4 bytes").arg(sheet_.source.id).arg(replied).arg(sheet_.items.size()).arg(bytes.size()) +
                       " · " + tr("Review free text in the label, explanation, node and observation.") + " " + result.error);
        preview_->setPlainText(result.sheet ? QString::fromUtf8(QJsonDocument::fromJson(bytes).toJson()) : result.error);
        save_->setEnabled(result.sheet.has_value());
    }

    ReplySheet& sheet_;
    QList<PackageItem> originals_;
    QComboBox* select_;
    QComboBox* state_;
    QLineEdit *note_, *path_, *node_, *observation_;
    SequenceRuns* runs_;
    QComboBox* trials_;
    QPushButton* insert_;
    QSpinBox *first_, *count_;
    QPlainTextEdit* preview_;
    QLabel* info_;
    QPushButton* save_;
};

}  // namespace

void HandoffReplies::compose(const ImportedItem& entry) {
    auto& draft = drafts_[entry.fingerprint];
    if (draft.id.isEmpty()) draft = {.id = uuid(), .source = {entry.packageId, entry.fingerprint}};
    QList<PackageItem> originals;
    QList<ReplyItem> items;
    for (const auto& kept : std::as_const(transfer_->inbox_.items)) {
        if (kept.fingerprint != entry.fingerprint) continue;
        originals.append(kept.item);
        ReplyItem item{kept.item.id};
        for (const auto& previous : std::as_const(draft.items)) {
            if (previous.id == item.id) item = previous;
        }
        items.append(item);
    }
    draft.items = items;
    Composer dialog(window_, draft, originals, entry.item.id, owner_->tests_->sequences());
    dialog.exec();
}

HandoffReplies::HandoffReplies(HandoffTransfer* transfer, QVBoxLayout* layout)
    : transfer_(transfer), owner_(transfer->owner_), window_(transfer->window_) {
    auto* files = new QHBoxLayout;
    layout->addLayout(files);
    button(files, tr("Original…"), "replyOriginal", [this] { openSource(false); });
    button(files, tr("Open reply…"), "replyOpen", [this] { openReply(); });
    button(files, tr("Remove reply"), "replyRemove", [this] { removeReply(); });
    button(files, tr("Reopen…"), "replyRestore", [this] { reopen(); });
    button(files, tr("Save checklist…"), "replyChecklist", [this] { saveChecklist(); });
    status_ = new QLabel;
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    filter_ = new QComboBox;
    filter_->setObjectName("replyFilter");
    filter_->addItems({tr("All"), tr("Unanswered"), tr("Blocked"), tr("Source missing"), tr("Conflicts or versions"), tr("Pending")});
    layout->addWidget(filter_);
    rows_ = new QTreeWidget;
    rows_->setObjectName("replyRows");
    rows_->setRootIsDecorated(false);
    rows_->setHeaderLabels({tr("Original"), tr("Reply"), tr("External"), tr("Local")});
    rows_->header()->setSectionResizeMode(QHeaderView::Interactive);
    rows_->setUniformRowHeights(true);
    layout->addWidget(rows_, 1);
    details_ = pane(layout, "replyDetails");
    question_ = new QLineEdit;
    question_->setObjectName("replyQuestion");
    question_->setMaxLength(ReplySheet::kText);
    question_->setPlaceholderText(tr("Enter a question to include this item."));
    layout->addWidget(question_);
    createActions(layout);
    QObject::connect(rows_, &QTreeWidget::currentItemChanged, window_, [this] { select(); });
    QObject::connect(filter_, &QComboBox::currentIndexChanged, window_, [this](int i) { list_.filter = i; updateRows(); });
    QObject::connect(question_, &QLineEdit::textEdited, window_, [this](const QString& text) {
        const auto id = current().original.id;
        if (text.trimmed().isEmpty()) list_.pending.remove(id);
        else list_.pending[id] = text;
        dirty_ = true;
        ++revision_;
    });
    QObject::connect(owner_->tests_, &TestsPanel::sessionSettled, window_, [this] {
        if (transfer_->current()) updateRows();
    });
    QObject::connect(transfer_->tabs_, &QTabWidget::currentChanged, window_, [this](int index) {
        if (index == transfer_->tabs_->count() - 1 && transfer_->current()) sample();
    });
}

void HandoffReplies::createActions(QVBoxLayout* layout) {
    auto* bar = new QHBoxLayout;
    layout->addLayout(bar);
    actions_ = new QComboBox;
    actions_->addItems({tr("Link local evidence…"), tr("Unlink"), tr("Rerun"), tr("Open location"),
                        tr("Ask for clarification…"), tr("Review excerpt…"), tr("Compare version…"),
                        tr("Match items…"), tr("Refresh"), tr("Clear list"), tr("Compare trial replies…")});
    actions_->setObjectName("replyActions");
    bar->addWidget(actions_);
    button(bar, tr("Apply"), "replyApply", [this] { runAction(); });
    button(bar, tr("Prepare questions…"), "replyPrepare", [this] { prepare(); });
}

void HandoffReplies::notify(const QString& text) const {
    QMessageBox box(QMessageBox::Warning, tr("Check replies"), text, QMessageBox::Ok, window_);
    box.setTextFormat(Qt::PlainText);
    box.exec();
}

void HandoffReplies::reset() {
    list_ = {};
    source_ = {};
    next_ = {};
    sheets_.clear();
    missing_.clear();
    paths_.clear();
    selectedClaim_.clear();
    tree_.clear();
    links_.clear();
    posted_.clear();
    ++revision_;
    dirty_ = false;
}

void HandoffReplies::openSource(bool next) {
    if (next && !source_.package) return notify(tr("Source missing"));
    if (next && list_.next.id.isEmpty() && !list_.pending.isEmpty()) return notify(tr("Finish pending questions first."));
    const auto expected = next ? list_.next : list_.source;
    const auto path = QFileDialog::getOpenFileName(window_, tr("Original…") + " " + expected.id, {}, "JSON (*.json)");
    if (path.isEmpty()) return;
    const auto read = readFile(window_, [path, root = owner_->project_] { return loadPackage(path, root); });
    if (!transfer_->current()) return;
    if (!read.package) {
        if (!read.error.isEmpty()) notify(read.error);
        return;
    }
    const auto ref = reference(*read.package);
    if (!expected.id.isEmpty() && ref != expected) return notify(tr("Source changed · %1").arg(expected.id));
    if (!expected.id.isEmpty() && !checklistMatches(list_, next ? *source_.package : *read.package,
                                                    next ? &*read.package : nullptr)) return notify(tr("Invalid checklist"));
    if (!next) {
        for (const auto& sheet : std::as_const(sheets_)) {
            const auto error = replyMismatch(*read.package, sheet);
            if (!error.isEmpty()) return notify(error);
        }
        source_ = read;
        list_.source = ref;
    } else {
        next_ = read;
        list_.next = ref;
    }
    paths_[ref.digest] = path;
    ++revision_;
    refresh();
    sample();
    if (next) mapVersions();
}

void HandoffReplies::openReply(const SourceRef& expected) {
    const auto path = QFileDialog::getOpenFileName(window_, tr("Open reply…") + " " + expected.id, {}, "JSON (*.json)");
    if (path.isEmpty()) return;
    const auto read = readFile(window_, [path, root = owner_->project_] { return loadReply(path, root); });
    if (!transfer_->current()) return;
    if (!read.sheet) {
        if (!read.error.isEmpty()) notify(read.error);
        return;
    }
    const auto& sheet = *read.sheet;
    const auto ref = reference(sheet);
    if (!expected.id.isEmpty() && ref != expected) return notify(tr("Source changed · %1").arg(expected.id));
    if (source_.package) {
        const auto error = replyMismatch(*source_.package, sheet);
        if (!error.isEmpty()) return notify(error);
    } else if (!list_.source.id.isEmpty() && sheet.source != list_.source) {
        return notify(tr("Source changed · %1").arg(list_.source.id));
    }
    auto incoming = sheets_;
    incoming.insert(ref.digest, sheet);
    const auto error = revisionError(incoming.values());
    if (!error.isEmpty()) return notify(error);
    if (!list_.replies.contains(ref)) {
        if (list_.replies.size() >= ReplySheet::kLimit) return notify(tr("Remove a reply first."));
        list_.replies.append(ref);
    }
    list_.source = sheet.source;
    sheets_ = incoming;
    paths_[ref.digest] = path;
    missing_[ref.digest] = read.missing;
    ++revision_;
    refresh();
}

void HandoffReplies::removeReply() {
    QStringList options;
    for (const auto& ref : std::as_const(list_.replies)) options << ref.id + " · " + ref.digest.toHex();
    if (options.isEmpty()) return;
    const auto chosen = QInputDialog::getItem(window_, tr("Remove reply"), tr("Reply"), options, 0, false);
    if (chosen.isEmpty()) return;
    const auto ref = list_.replies.takeAt(options.indexOf(chosen));
    sheets_.remove(ref.digest);
    missing_.remove(ref.digest);
    paths_.remove(ref.digest);
    for (auto it = links_.begin(); it != links_.end();) {
        if (it->key == QString::fromLatin1(ref.digest.toHex())) it = links_.erase(it);
        else ++it;
    }
    ++revision_;
    refresh();
}

void HandoffReplies::refresh() {
    const QSignalBlocker block(filter_);
    filter_->setCurrentIndex(list_.filter);
    QStringList missing;
    if (!source_.package) missing << list_.source.id;
    if (!next_.package && !list_.next.id.isEmpty()) missing << list_.next.id;
    for (const auto& ref : std::as_const(list_.replies)) {
        if (!sheets_.contains(ref.digest)) missing << ref.id;
    }
    QString text = list_.source.id + " · " + tr("Pending") + " " + list_.pending.keys().join(", ");
    const int number = transfer_->exporters_.value(list_.source.digest);
    if (number) {
        const auto* receipt = owner_->history_.find(number);
        text += QStringLiteral(" · #%1 · ").arg(number) + (receipt ? receipt->terminal : tr("Source missing"));
    }
    if (!missing.isEmpty()) text += "\n" + tr("Source missing") + " · " + missing.join(", ");
    status_->setText(text);
    lines_.clear();
    if (source_.package) {
        for (const auto& group : compareReplies(*source_.package, sheets_.values())) {
            const auto& item = group.original;
            const bool absent = source_.missing.contains(item.id);
            if (group.answers.isEmpty()) lines_.append(Line{item, {}, {}, item.node, absent});
            for (const auto& claim : group.answers) {
                const auto node = claim.item.node.isEmpty() ? item.node : claim.item.node;
                lines_.append({item, claim.ref.id, claim, node, absent || missing_.value(claim.ref.digest).contains(item.id),
                               group.conflict || group.versions});
            }
        }
    } else {
        for (auto it = sheets_.cbegin(); it != sheets_.cend(); ++it) {
            for (const auto& item : it->items) {
                lines_.append(Line{{item.id}, it->id, {{it->id, it.key()}, item}, {}, true});
            }
        }
        for (const auto& id : list_.pending.keys()) lines_.append(Line{{id}, {}, {}, {}, true});
    }
    updateRows();
}

HandoffReplies::Line HandoffReplies::current() const {
    const auto* row = rows_->currentItem();
    return row ? lines_.value(row->data(0, Qt::UserRole).toInt()) : Line{};
}

void HandoffReplies::updateRows() {
    const QSignalBlocker block(rows_);
    rows_->clear();
    for (int i = 0; i < lines_.size(); ++i) {
        const auto& line = lines_.at(i);
        const auto id = line.original.id;
        const auto& claim = line.claim;
        const bool show[]{true, line.sheet.isEmpty(), claim.item.state == ReplyState::Blocked,
                          line.missing || claim.missing, line.conflict, list_.pending.contains(id)};
        if (!show[list_.filter]) continue;
        auto* row = new QTreeWidgetItem(rows_);
        row->setData(0, Qt::UserRole, i);
        row->setText(0, summary(line.original).left(200));
        QString flags;
        if (claim.collision || line.conflict) flags += tr("Conflict") + " · ";
        if (claim.superseded) flags += tr("Previous") + " · ";
        if (line.missing || claim.missing) flags += tr("Source missing") + " · ";
        row->setText(1, flags + answer(claim.item).left(200));
        row->setText(2, line.sheet + " · " + sheets_.value(claim.ref.digest).label);
        const auto local = links_.value(id);
        if (local.key == QString::fromLatin1(claim.ref.digest.toHex())) row->setText(3, evidence(local).left(200));
        if (id == list_.selected && (!rows_->currentItem() || selectedClaim_ == claim.ref.digest)) rows_->setCurrentItem(row);
    }
    if (!rows_->currentItem()) rows_->setCurrentItem(rows_->topLevelItem(0));
    select();
}

QString HandoffReplies::description(const Line& line) const {
    const auto sheet = sheets_.value(line.claim.ref.digest);
    return tr("External") + " · " + sheet.label + " · " + sheet.id + " ← " + sheet.previous + " · " +
           line.claim.ref.digest.toHex() + "\n" + sheet.tree + "\n" + answer(line.claim.item);
}

void HandoffReplies::select() {
    const auto line = current();
    const auto id = line.original.id;
    question_->setText(list_.next.id.isEmpty() ? list_.pending.value(id) : QString());
    question_->setEnabled(source_.package && !id.isEmpty() && list_.next.id.isEmpty() && !line.claim.collision);
    if (id.isEmpty()) {
        details_->clear();
        return;
    }
    list_.selected = id;
    selectedClaim_ = line.claim.ref.digest;
    QStringList text{summary(line.original), source_.package ? source_.package->tree : tr("Source missing")};
    for (const auto& other : std::as_const(lines_)) {
        if (other.original.id == id && !other.sheet.isEmpty()) text << description(other);
    }
    text << tr("Local") + " · " + tree_;
    const auto local = links_.value(id);
    if (local.key == QString::fromLatin1(line.claim.ref.digest.toHex())) text << evidence(local);
    if (posted_.contains(id)) {
        const auto* receipt = owner_->history_.find(posted_.value(id));
        text << (receipt ? tr("Pasted") + " · #" + QString::number(receipt->number) + " · " + receipt->terminal : tr("Source missing"));
    }
    details_->setPlainText(text.join('\n'));
}

QString HandoffReplies::evidence(const Local& local, bool* resolved) const {
    if (resolved) *resolved = false;
    if (local.session) {
        for (const auto& report : owner_->tests_->replyReports(local.node)) {
            if (report.session != local.session) continue;
            if (resolved) *resolved = report.outcome == "passed" && !tree_.isEmpty() && tree_ == report.tree;
            return QStringLiteral("#%1 · ").arg(report.session) + report.title + " · " + local.node + " · " +
                   (report.outcome.isEmpty() ? tr("Not run") : report.outcome) + " · " + report.tree;
        }
        return tr("Source missing");
    }
    if (local.comment) {
        if (const auto* comment = owner_->comments_->find(local.comment)) {
            if (resolved) *resolved = comment->handled;
            return commentPlace(*comment) + " · " + comment->text + " · " + comment->tree +
                   (comment->handled ? " · " + tr("Resolved") : QString());
        }
        return tr("Source missing");
    }
    if (local.receipt) {
        if (const auto* receipt = owner_->history_.find(local.receipt)) {
            if (resolved) *resolved = receipt->activeCriterion(local.criterion) && !receipt->recheck && !receipt->missingPoint &&
                !tree_.isEmpty() && receipt->decidedTree == tree_ &&
                (receipt->acceptedFor(tree_, owner_->tests_->handoffRevision(receipt->number)) ||
                 receipt->checkedCriteria.contains(local.criterion));
            return QStringLiteral("#%1 · ").arg(local.receipt) +
                   receipt->criteria.value(local.criterion).text + " · " + receipt->decidedTree;
        }
        return tr("Source missing");
    }
    return tr("Not run");
}

void HandoffReplies::link() {
    const auto line = current();
    QList<Local> candidates;
    QStringList labels;
    const auto offer = [&](const Local& local) {
        candidates.append(local);
        labels << QString::number(labels.size() + 1) + " · " + evidence(local).left(240);
    };
    for (const auto& comment : owner_->comments_->comments()) offer({.comment = comment.id});
    for (const auto& receipt : owner_->history_.retained()) {
        for (int i = 0; i < receipt.criteria.size(); ++i) offer({.receipt = receipt.number, .criterion = i});
    }
    bool ok = false;
    const auto node = QInputDialog::getText(window_, tr("Link local evidence…"), tr("Full test node"), QLineEdit::Normal, line.node, &ok);
    if (!ok) return;
    for (const auto& report : owner_->tests_->replyReports(node)) offer({.session = report.session, .node = node});
    if (labels.isEmpty()) return notify(tr("Source missing"));
    const auto selected = QInputDialog::getItem(window_, tr("Link local evidence…"), summary(line.original).left(100).toHtmlEscaped(),
                                                 labels, 0, false);
    if (selected.isEmpty()) return;
    auto local = candidates.at(labels.indexOf(selected));
    if (local.session) owner_->tests_->noteReplyTest(local.session, node);
    local.key = QString::fromLatin1(line.claim.ref.digest.toHex());
    links_[line.original.id] = local;
    ++revision_;
    updateRows();
}

void HandoffReplies::sample() {
    auto tree = std::make_shared<QString>();
    owner_->queue_->run(window_, [tree](const CheckpointStore& store, const QString&) {
        QString error;
        bool incomplete = false;
        if (store.isValid()) *tree = snapshotTree(store, &error, &incomplete);
        if (!error.isEmpty() || incomplete) tree->clear();
    }, [this, tree, generation = transfer_->generation_] {
        if (!transfer_->current() || generation != transfer_->generation_) return;
        tree_ = *tree;
        refresh();
    });
}

void HandoffReplies::runAction() {
    const auto line = current();
    const auto id = line.original.id;
    const auto& item = line.claim.item;
    const int action = actions_->currentIndex();
    if (action == 9) {
        if (canClose()) {
            reset();
            refresh();
        }
        return;
    }
    if (action == 8) return sample();
    if (!source_.package) return notify(tr("Source missing"));
    if (action == 6) return openSource(true);
    if (action == 7 && next_.package) return mapVersions();
    if (action == 10 && line.original.kind == PackageItem::Criterion) return compareTrials();
    if (id.isEmpty() || line.claim.collision) return notify(tr("Source missing"));
    const auto tag = list_.source.id + "/" + id + " · " + line.sheet;
    if (action == 0) return link();
    if (action == 1) {
        links_.remove(id);
        ++revision_;
        updateRows();
        return;
    }
    if (action == 2) {
        const auto local = links_.value(id);
        if (!local.session || local.key != QString::fromLatin1(line.claim.ref.digest.toHex())) return notify(tr("Link local evidence…"));
        const int session = owner_->tests_->rerunReply(local.session, local.node);
        if (!session) return notify(tr("Source missing"));
        links_[id].session = session;
        ++revision_;
        updateRows();
        return;
    }
    if (action == 3 && !item.path.isEmpty()) {
        const auto tree = sheets_.value(line.claim.ref.digest).tree;
        transfer_->jump({line.sheet, line.claim.ref.digest, {.id = id, .kind = PackageItem::Comment, .path = item.path,
                                                            .line = item.line, .lines = item.lines, .tree = tree}});
        return;
    }
    if (action == 4 && item.state == ReplyState::Clarify) {
        window_->accept();
        return owner_->clarify(tag, answer(item));
    }
    if (action == 5 && !line.sheet.isEmpty()) {
        window_->accept();
        return owner_->compareExcerpt(description(line));
    }
    notify(tr("Source missing"));
}

std::function<QString()> HandoffReplies::checkFiles() const {
    return [paths = paths_, list = list_, project = owner_->project_]() -> QString {
        for (const auto& ref : {list.source, list.next}) {
            if (ref.id.isEmpty()) continue;
            const auto file = loadPackage(paths.value(ref.digest), project);
            if (!file.package || reference(*file.package) != ref) return tr("Source changed · %1").arg(ref.id);
        }
        for (const auto& ref : list.replies) {
            if (!paths.contains(ref.digest)) continue;
            const auto file = loadReply(paths.value(ref.digest), project);
            if (!file.sheet || reference(*file.sheet) != ref) return tr("Source changed · %1").arg(ref.id);
        }
        return {};
    };
}

void HandoffReplies::prepare() {
    if (!source_.package || (!list_.next.id.isEmpty() && !next_.package)) return notify(tr("Source missing"));
    const auto& source = next_.package ? *next_.package : *source_.package;
    HandoffDraft draft;
    draft.goal = tr("Follow up on these items");
    QMap<QString, QString> proof;
    QStringList changed;
    for (const auto& item : source.items) {
        const auto id = item.id;
        if (!list_.pending.contains(id)) continue;
        const auto original = next_.package ? QString() : id;
        bool resolved = false;
        const auto local = links_.value(original);
        const auto result = evidence(local, &resolved);
        if (resolved || result == tr("Source missing")) {
            changed << id;
            continue;
        }
        const auto question = list_.pending.value(id);
        if (question.trimmed().isEmpty()) return notify(tr("Enter a question to include this item."));
        QString text = summary(item) + "\n" + question;
        if (!original.isEmpty()) proof[original] = result;
        if (result != tr("Not run")) text += "\n" + tr("Local") + " · " + result;
        draft.items.append({HandoffItem::Kind::Verification, tr("External") + " · " + source.id + "/" + id, text, 0, {}, true});
    }
    if (!changed.isEmpty()) return notify(tr("Resolved or changed · %1").arg(changed.join(", ")));
    if (draft.items.isEmpty()) return notify(tr("Enter a question to include this item."));
    const auto verify = [this, proof, revision = revision_]() -> QString {
        QStringList changes;
        for (auto it = proof.cbegin(); it != proof.cend(); ++it) {
            bool resolved = false;
            if (evidence(links_.value(it.key()), &resolved) != it.value() || resolved) changes << it.key();
        }
        if (revision != revision_) changes << list_.source.id;
        return changes.isEmpty() ? QString() : tr("Resolved or changed · %1").arg(changes.join(", "));
    };
    const auto posted = [this, ids = list_.pending.keys()](int receipt) {
        for (const auto& id : ids) {
            posted_[id] = receipt;
            list_.pending.remove(id);
        }
        ++revision_;
    };
    if (owner_->prepareReturn(draft, verify, posted, checkFiles())) window_->accept();
}

void HandoffReplies::mapVersions() {
    const auto& before = *source_.package;
    const auto& after = *next_.package;
    const auto candidates = versionCandidates(before, after);
    QDialog dialog(window_);
    dialog.setWindowTitle(tr("Match items…"));
    dialog.resize(700, 510);
    auto* layout = new QVBoxLayout(&dialog);
    auto* targets = new QComboBox;
    auto* choices = new QComboBox;
    for (auto* combo : {targets, choices}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        layout->addWidget(combo);
    }
    for (const auto& item : after.items) targets->addItem(summary(item).left(200), item.id);
    auto* view = pane(layout, "replyVersions");
    auto* ask = new QLineEdit;
    ask->setPlaceholderText(tr("Enter a question to include this item."));
    ask->setMaxLength(ReplySheet::kText);
    layout->addWidget(ask);
    QString lastTarget, lastMatch, removedQuestion;
    const auto show = [&] {
        const QSignalBlocker blocked(choices);
        const auto id = targets->currentData().toString();
        choices->clear();
        choices->addItem(tr("Added or unpaired"), QString());
        QStringList text{after.id + " · " + after.tree, summary(after.items.at(targets->currentIndex())), before.id + " · " + before.tree};
        for (const auto& item : before.items) {
            bool paired = false;
            for (const auto& candidate : candidates.value(item.id)) {
                if (candidate.id != id) continue;
                auto reason = candidate.same ? (candidate.moved ? tr("Moved") : tr("Unchanged")) : tr("Changed");
                if (candidate.location) reason += " · " + tr("Relative path");
                if (candidate.node) reason += " · " + tr("Full test node");
                if (candidate.link) reason += " · " + tr("Link");
                choices->addItem(reason + " · " + summary(item).left(160), item.id);
                choices->setItemData(choices->count() - 1, candidate.same, Qt::UserRole + 1);
                text << reason + " · " + summary(item);
                paired = true;
            }
            if (!paired && !list_.pairs.values().contains(item.id)) text << tr("Removed or unpaired") + " · " + summary(item);
        }
        choices->setCurrentIndex(qMax(0, choices->findData(list_.pairs.value(id))));
        view->setPlainText(text.join('\n'));
        ask->setText(list_.pending.value(id));
        const auto original = choices->currentData().toString();
        const bool replied = std::any_of(lines_.cbegin(), lines_.cend(), [&](const auto& line) {
            return line.original.id == original && !line.sheet.isEmpty() && !line.claim.collision;
        });
        ask->setEnabled(!replied || !choices->currentData(Qt::UserRole + 1).toBool());
    };
    QObject::connect(targets, &QComboBox::currentIndexChanged, &dialog, show);
    auto* undo = button(layout, tr("Undo matches"), "replyUndo", [&] {
        if (lastMatch.isEmpty()) list_.pairs.remove(lastTarget);
        else list_.pairs[lastTarget] = lastMatch;
        if (!removedQuestion.isEmpty()) list_.pending[lastTarget] = removedQuestion;
        targets->setCurrentIndex(targets->findData(lastTarget));
        show();
        ++revision_;
    });
    undo->setEnabled(false);
    QObject::connect(undo, &QPushButton::clicked, &dialog, [undo] { undo->setEnabled(false); });
    QObject::connect(choices, &QComboBox::currentIndexChanged, &dialog, [&] {
        const auto id = targets->currentData().toString();
        lastTarget = id;
        lastMatch = list_.pairs.value(id);
        removedQuestion.clear();
        undo->setEnabled(true);
        if (choices->currentIndex() == 0) list_.pairs.remove(id);
        else list_.pairs[id] = choices->currentData().toString();
        show();
        if (!ask->isEnabled()) {
            removedQuestion = list_.pending.take(id);
            ask->clear();
        }
        dirty_ = true;
        ++revision_;
    });
    QObject::connect(ask, &QLineEdit::textEdited, &dialog, [&](const QString& text) {
        const auto id = targets->currentData().toString();
        if (text.trimmed().isEmpty()) list_.pending.remove(id);
        else list_.pending[id] = text;
        dirty_ = true;
        ++revision_;
    });
    button(layout, tr("Close"), "replyDone", [&] { dialog.accept(); });
    show();
    dialog.exec();
    refresh();
}

bool HandoffReplies::saveChecklist() {
    if (list_.source.id.isEmpty()) return false;
    QDialog dialog(window_->isVisible() ? static_cast<QWidget*>(window_) : owner_->parentWidget());
    dialog.setWindowTitle(tr("Save checklist…"));
    dialog.resize(620, 380);
    auto* layout = new QVBoxLayout(&dialog);
    auto* include = new QCheckBox(tr("Include free text in pending questions"));
    layout->addWidget(include);
    auto* preview = pane(layout, "replyProgress");
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    const auto render = [&] {
        const auto bytes = encodeChecklist(list_, include->isChecked());
        preview->setPlainText(QString::fromUtf8(QJsonDocument::fromJson(bytes).toJson()));
        buttons->button(QDialogButtonBox::Save)->setEnabled(decodeChecklist(bytes).has_value());
    };
    QObject::connect(include, &QCheckBox::toggled, &dialog, render);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (save(&dialog, encodeChecklist(list_, include->isChecked()), "checklist")) dialog.accept();
    });
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    render();
    if (dialog.exec() != QDialog::Accepted) return false;
    dirty_ = false;
    return true;
}

bool HandoffReplies::canClose() {
    if (!dirty_) return true;
    QMessageBox box(QMessageBox::Question, tr("Check replies"), tr("Save matches and pending questions?"),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
                    window_->isVisible() ? static_cast<QWidget*>(window_) : owner_->parentWidget());
    box.setDefaultButton(QMessageBox::Cancel);
    box.setDetailedText(QString::fromUtf8(encodeChecklist(list_, true)));
    const int result = box.exec();
    if (result == QMessageBox::Cancel && !window_->isVisible()) {
        transfer_->open();
        transfer_->tabs_->setCurrentIndex(transfer_->tabs_->count() - 1);
    }
    return result == QMessageBox::Discard || (result == QMessageBox::Save && saveChecklist());
}

void HandoffReplies::reopen() {
    const auto path = QFileDialog::getOpenFileName(window_, tr("Reopen…"), {}, "JSON (*.json)");
    if (path.isEmpty()) return;
    const auto restored = readFile(window_, [path] { return decodeChecklist(readCopy(path)); });
    if (!restored) return notify(tr("Invalid checklist"));
    if (!canClose()) return;
    reset();
    list_ = *restored;
    openSource(false);
    for (const auto& ref : restored->replies) openReply(ref);
    if (!restored->next.id.isEmpty() && source_.package) openSource(true);
    list_.selected = restored->selected;
    refresh();
}

}  // namespace je
