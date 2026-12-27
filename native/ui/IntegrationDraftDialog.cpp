#include "ui/IntegrationDraftDialog.h"

#include "core/LspTypes.h"
#include "core/WorkerPools.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTabWidget>
#include <QTextBlock>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include <algorithm>

namespace je {
namespace {

using Access = IntegrationDraftHooks::Access;
using Issue = AdoptionIssue;

constexpr int kWidth = 980;
constexpr int kHeight = 700;
constexpr int kReviewPage = 3;
constexpr int kTreeIndent = 12;

QList<ChangeRef> currentRefs(const IntegrationReport& report, const QList<ChangeRef>& previous) {
    QList<ChangeRef> refs;
    for (const auto& ref : previous) {
        const int index = matchingSourceRange(report, ref);
        if (index < 0) return {};
        refs.append(changeRef(report, report.items.at(index)));
    }
    return refs;
}

bool exceedsPreview(const CodeEditor* editor) {
    return editor->isLargeFile() || editor->document()->characterCount() - 1 > kAdoptionBytes;
}

QThreadPool* draftPool() {
    static auto* pool = createWorkerPool(2);
    return pool;
}

QString reason(Issue issue) {
    using Dialog = IntegrationDraftDialog;
    switch (issue) {
    case Issue::Ready: return Dialog::tr("Located");
    case Issue::Already: return Dialog::tr("Already present");
    case Issue::Missing: return Dialog::tr("Original text or context missing");
    case Issue::Ambiguous: return Dialog::tr("Multiple matching locations");
    case Issue::LocalOverlap: return Dialog::tr("Overlaps unsaved edits");
    case Issue::Adjacent: return Dialog::tr("Adjacent changes");
    case Issue::SameInsertion: return Dialog::tr("Same-point insertion");
    case Issue::Overlap: return Dialog::tr("Overlap");
    }
    return {};
}

QPlainTextEdit* pane(QWidget* parent, const QString& label) {
    auto* edit = new QPlainTextEdit(parent);
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::NoWrap);
    edit->setAccessibleName(label);
    return edit;
}

QPlainTextEdit* column(QSplitter* parent, const QString& label) {
    auto* box = new QWidget(parent);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* heading = new QLabel(label, box);
    heading->setWordWrap(true);
    layout->addWidget(heading);
    auto* edit = pane(box, label);
    layout->addWidget(edit, 1);
    parent->addWidget(box);
    return edit;
}

QPushButton* action(QHBoxLayout* layout, const QString& text, const char* name) {
    auto* button = new QPushButton(text);
    button->setObjectName(QString::fromLatin1(name));
    button->setAutoDefault(false);
    layout->addWidget(button);
    return button;
}

QTextEdit::ExtraSelection highlight(QPlainTextEdit* pane, int from, int to, QColor color) {
    QTextEdit::ExtraSelection selection;
    color.setAlpha(80);
    selection.format.setBackground(color);
    selection.format.setProperty(QTextFormat::FullWidthSelection, true);
    selection.cursor = QTextCursor(pane->document());
    selection.cursor.setPosition(from);
    selection.cursor.setPosition(to, QTextCursor::KeepAnchor);
    return selection;
}

void reveal(QPlainTextEdit* pane, int position) {
    auto cursor = pane->textCursor();
    cursor.setPosition(std::clamp(position, 0, pane->document()->characterCount() - 1));
    pane->setTextCursor(cursor);
    pane->centerCursor();
}

void showEdits(QPlainTextEdit* before, QPlainTextEdit* after, const AdoptionPlan& plan) {
    QList<QTextEdit::ExtraSelection> left, right;
    for (const auto& hunk : plan.local) {
        auto* doc = before->document();
        const auto start = doc->findBlockByNumber(hunk.currentStart);
        const auto end = doc->findBlockByNumber(hunk.currentStart + hunk.currentCount);
        const int last = doc->characterCount() - 1;
        left.append(highlight(before, start.isValid() ? start.position() : last,
                              end.isValid() ? std::max(start.position(), end.position() - 1) : last, QColor(222, 155, 24)));
    }
    int delta = 0;
    for (const auto& edit : plan.edits) {
        const int start = edit.start + delta;
        left.append(highlight(before, edit.start, edit.start + static_cast<int>(edit.before.size()), QColor(208, 76, 76)));
        right.append(highlight(after, start, start + static_cast<int>(edit.after.size()), QColor(48, 172, 96)));
        delta += static_cast<int>(edit.after.size() - edit.before.size());
    }
    before->setExtraSelections(left);
    after->setExtraSelections(right);
    if (!plan.edits.isEmpty()) {
        reveal(before, plan.edits.first().start);
        reveal(after, plan.edits.first().start);
    }
}

}  // namespace

IntegrationDraftDialog::IntegrationDraftDialog(QWidget* parent, const WorktreeComparison& comparison, const IntegrationCheck& check,
                                               const QList<IntegrationSelection>& selected, const QString& checkpoints,
                                               const IntegrationDraftHooks& hooks, int initial)
    : QDialog(parent), comparison_(comparison), check_(check), selected_(selected), checkpoints_(checkpoints), hooks_(hooks) {
    setAttribute(Qt::WA_DeleteOnClose);
    setObjectName("integrationDraft");
    setWindowTitle(tr("Review Changes in the Editor"));
    resize(scaled(kWidth), scaled(kHeight));
    buildLayout();
    populate(initial);
    connect(list_, &QTreeWidget::currentItemChanged, this, &IntegrationDraftDialog::selectFile);
    connect(list_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item, int column) {
        if (!item->parent() || column != 0) {
            return;
        }
        list_->setCurrentItem(item);
        expire(files_[active_]);
        start(Operation::Replan);
    });
    selectFile();
}

IntegrationDraftDialog::~IntegrationDraftDialog() {
    cancel();
}

void IntegrationDraftDialog::buildLayout() {
    auto* layout = new QVBoxLayout(this);
    auto* splitter = new QSplitter(Qt::Vertical, this);
    list_ = new QTreeWidget(splitter);
    list_->setObjectName("adoptionFiles");
    list_->setHeaderLabels({tr("File / change"), tr("Source"), tr("Assignment"), tr("Status")});
    list_->setUniformRowHeights(true);
    list_->setIndentation(scaled(kTreeIndent));
    list_->header()->setSectionResizeMode(QHeaderView::Stretch);
    tabs_ = new QTabWidget(splitter);
    tabs_->setUsesScrollButtons(true);
    buildPanes();
    splitter->addWidget(list_);
    splitter->addWidget(tabs_);
    splitter->setStretchFactor(1, 2);
    layout->addWidget(splitter, 1);
    status_ = new QLabel(this);
    status_->setObjectName("adoptionStatus");
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(status_);
    buildActions(layout);
}

void IntegrationDraftDialog::buildPanes() {
    auto* preview = new QSplitter(tabs_);
    before_ = column(preview, tr("Editor · unsaved lines in amber"));
    after_ = column(preview, tr("After selected changes"));
    before_->setObjectName("adoptionBefore");
    after_->setObjectName("adoptionAfter");
    tabs_->addTab(preview, tr("Preview"));
    auto* sources = new QTabWidget(tabs_);
    const auto add = [sources](const QString& name) {
        auto* edit = pane(sources, name);
        sources->addTab(edit, name);
        return edit;
    };
    ancestor_ = add(tr("Common ancestor"));
    left_ = add(tr("Source A"));
    right_ = add(tr("Source B"));
    saved_ = add(tr("Saved destination"));
    tabs_->addTab(sources, tr("Sources"));
    auto* conflicts = new QWidget(tabs_);
    auto* layout = new QVBoxLayout(conflicts);
    conflict_ = new QComboBox(conflicts);
    conflict_->setObjectName("adoptionRegion");
    layout->addWidget(conflict_);
    auto* choices = new QSplitter(conflicts);
    optionA_ = column(choices, tr("Source A"));
    optionB_ = column(choices, tr("Source B"));
    manual_ = column(choices, tr("Keep in editor"));
    manual_->setObjectName("adoptionManual");
    manual_->setReadOnly(false);
    layout->addWidget(choices, 1);
    auto* actions = new QHBoxLayout;
    resolve_ = action(actions, tr("Use This Text"), "adoptionResolve");
    discard_ = action(actions, tr("Discard Edits"), "adoptionDiscard");
    omit_ = action(actions, tr("Skip Region"), "adoptionOmit");
    connect(discard_, &QPushButton::clicked, this, &IntegrationDraftDialog::showConflict);
    layout->addLayout(actions);
    tabs_->addTab(conflicts, tr("Resolve"));
    review_ = pane(tabs_, tr("Saved comparison"));
    review_->setObjectName("adoptionReview");
    tabs_->addTab(review_, tr("Saved comparison"));
    if (hooks_.impact) {
        impact_ = pane(tabs_, tr("Affected work"));
        impact_->setObjectName("adoptionImpact");
        tabs_->addTab(impact_, tr("Affected work"));
    }
    connect(conflict_, &QComboBox::currentIndexChanged, this, &IntegrationDraftDialog::showConflict);
    connect(resolve_, &QPushButton::clicked, this, [this] { resolve(false); });
    connect(manual_, &QPlainTextEdit::textChanged, this, [this] {
        manualDirty_ = true;
        confirm_->setChecked(false);
        updateActions();
    });
    connect(omit_, &QPushButton::clicked, this, [this] { resolve(true); });
}

void IntegrationDraftDialog::buildActions(QVBoxLayout* layout) {
    auto* review = new QHBoxLayout;
    open_ = action(review, tr("Open and Preview"), "adoptionOpen");
    skip_ = action(review, tr("Skip File"), "adoptionSkip");
    pause_ = action(review, tr("Pause"), "adoptionPause");
    recheck_ = action(review, tr("Recheck"), "adoptionRecheck");
    recheck_->setToolTip(tr("Recheck Saved Files"));
    recheck_->setAccessibleName(tr("Recheck Saved Files"));
    layout->addLayout(review);
    auto* actions = new QHBoxLayout;
    confirm_ = new QCheckBox(tr("I reviewed this file"), this);
    confirm_->setObjectName("adoptionConfirm");
    layout->addWidget(confirm_);
    actions->addStretch(1);
    apply_ = action(actions, tr("Apply to Editor"), "adoptionApply");
    integration_ = action(actions, tr("Back to Integration"), "adoptionIntegration");
    connect(integration_, &QPushButton::clicked, this, &QDialog::accept);
    auto* close = action(actions, tr("Close"), "adoptionClose");
    layout->addLayout(actions);
    connect(open_, &QPushButton::clicked, this, &IntegrationDraftDialog::openEditor);
    connect(skip_, &QPushButton::clicked, this, &IntegrationDraftDialog::skipFile);
    connect(pause_, &QPushButton::clicked, this, &IntegrationDraftDialog::togglePause);
    connect(recheck_, &QPushButton::clicked, this, [this] { start(Operation::Recheck); });
    connect(confirm_, &QCheckBox::toggled, this, &IntegrationDraftDialog::updateActions);
    connect(apply_, &QPushButton::clicked, this, [this] { start(Operation::Apply); });
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
}

void IntegrationDraftDialog::populate(int initial) {
    const auto& report = check_.report;
    QHash<QString, int> paths;
    QTreeWidgetItem* first = nullptr;
    for (int i = 0; i < report.items.size() && i < selected_.size(); ++i) {
        const auto& item = report.items.at(i);
        if (!selected_.at(i).segment || item.status == IntegrationStatus::Same) {
            continue;
        }
        if (!paths.contains(item.path)) {
            paths.insert(item.path, static_cast<int>(files_.size()));
            auto* row = new QTreeWidgetItem(list_, {item.path, {}, {}, tr("Needs preview")});
            row->setToolTip(0, Qt::convertFromPlainText(item.path));
            File entry{};
            entry.item = row;
            files_.append(std::move(entry));
        }
        auto& file = files_[paths.value(item.path)];
        const auto ref = changeRef(report, item);
        file.refs.append(ref);
        const auto& selected = selected_.at(i);
        const auto& source = report.roots.at(selected.right ? 1 : 0);
        const QString label = (selected.right ? "B · " : "A · ") + (source.branch.isEmpty() ? source.path : source.branch);
        const auto& range = selected.right ? selected.segment->right : selected.segment->left;
        const auto lines = tr("Line %1 · −%2 +%3").arg(range.start + 1).arg(item.baseCount).arg(range.count);
        const auto owner = hooks_.owner ? hooks_.owner(ref) : QString();
        auto* row = new QTreeWidgetItem(file.item, {lines, label, owner.isEmpty() ? tr("Unassigned") : owner, tr("Needs preview")});
        row->setCheckState(0, Qt::Checked);
        row->setToolTip(0, Qt::convertFromPlainText(lines));
        row->setToolTip(1, Qt::convertFromPlainText(source.path));
        row->setToolTip(2, Qt::convertFromPlainText(row->text(2)));
        if (i == initial) {
            first = row;
        }
    }
    list_->expandAll();
    list_->setCurrentItem(first ? first : list_->topLevelItem(0));
}

QString IntegrationDraftDialog::absolutePath(const File& file) const {
    return QDir(check_.report.destination).filePath(file.refs.first().path);
}

QList<int> IntegrationDraftDialog::marked(const File& file) const {
    QList<int> marked;
    for (int i = 0; i < file.item->childCount(); ++i) {
        if (file.item->child(i)->checkState(0) == Qt::Checked) {
            marked.append(i);
        }
    }
    return marked;
}

IntegrationDraftDialog::Stamp IntegrationDraftDialog::snapshot(const File& file) const {
    auto* editor = hooks_.editor(check_.report.destination, absolutePath(file), Access::Find);
    if (!editor || pathKey(editor->filePath()) != pathKey(absolutePath(file))) return {};
    const bool tooLarge = exceedsPreview(editor);
    return {editor, editor->document(), editor->textRevision(), editor->document()->isModified(),
            tooLarge ? QString() : editor->currentText(), tooLarge};
}

bool IntegrationDraftDialog::stillCurrent(const AdoptionFile& file) const {
    auto* editor = stamp_.editor.data();
    return editor && stamp_.document && editor->document() == stamp_.document && editor->textRevision() == stamp_.revision
        && stamp_.document->isModified() == stamp_.modified && editor->currentText() == stamp_.buffer
        && hooks_.editor(check_.report.destination, file.path, Access::Current) == editor && editor->canAdopt(file);
}

void IntegrationDraftDialog::cancel() {
    applying_ = false;
    if (token_) {
        token_->store(true);
        token_.reset();
    }
}

void IntegrationDraftDialog::resetPreview() {
    cancel();
    stamp_ = {};
    sample_ = {};
    stale_ = false;
    manualDirty_ = false;
    const QSignalBlocker block(manual_);
    confirm_->setChecked(false);
    for (auto* edit : {before_, after_, ancestor_, left_, right_, saved_, optionA_, optionB_, manual_, review_}) {
        edit->clear();
        edit->setExtraSelections({});
    }
    if (impact_) impact_->clear();
    conflict_->clear();
    updateActions();
}

void IntegrationDraftDialog::selectFile() {
    auto* item = list_->currentItem();
    const int index = item ? list_->indexOfTopLevelItem(item->parent() ? item->parent() : item) : -1;
    if (index < 0) {
        return;
    }
    if (index == active_) {
        focusChange();
        return;
    }
    active_ = index;
    resetPreview();
    tabs_->setCurrentIndex(0);
    start(Operation::Preview);
}

void IntegrationDraftDialog::focusChange() {
    if (active_ < 0 || sample_.file.inputs.parts.isEmpty()) {
        return;
    }
    const auto& file = files_.at(active_);
    const int index = std::max(0, file.item->indexOfChild(list_->currentItem()));
    const auto& part = sample_.file.inputs.parts.at(index);
    if (impact_) {
        const auto text = hooks_.impact(part.ref);
        if (file.refs.at(index) != part.ref) {
            impact_->setPlainText(text + QStringLiteral("\n\n") + tr("Previous links · version changed")
                                  + u'\n' + hooks_.impact(file.refs.at(index)));
        } else {
            impact_->setPlainText(text);
        }
    }
    const auto focus = [](QPlainTextEdit* view, int start, int count) {
        view->setExtraSelections({});
        if (start < 0) {
            return;
        }
        const auto* doc = view->document();
        const auto from = doc->findBlockByNumber(start);
        const auto to = doc->findBlockByNumber(start + count);
        const int last = doc->characterCount() - 1;
        const int position = from.isValid() ? from.position() : last;
        reveal(view, position);
        view->setExtraSelections({highlight(view, position, to.isValid() ? to.position() : last, view->palette().highlight().color())});
    };
    focus(ancestor_, part.segment.base.start, part.segment.base.count);
    focus(left_, part.segment.left.start, part.segment.left.count);
    focus(right_, part.segment.right.start, part.segment.right.count);
    focus(saved_, part.ref.targetStart, part.ref.targetCount);
    const int selected = static_cast<int>(marked(file).indexOf(index));
    for (const auto& region : sample_.plan.regions) {
        if (region.parts.contains(selected)) {
            reveal(before_, region.edit.start);
            int offset = region.edit.start;
            for (const auto& edit : sample_.plan.edits) {
                if (edit.start < region.edit.start) {
                    offset += static_cast<int>(edit.after.size() - edit.before.size());
                }
            }
            reveal(after_, offset);
            break;
        }
    }
}

void IntegrationDraftDialog::openEditor() {
    const auto& file = sample_.file;
    const QFileInfo info(file.path);
    if (file.path.isEmpty() || !file.error.isEmpty() || !info.isFile() || info.isSymLink() || info.size() > kAdoptionBytes
        || pathKey(info.canonicalFilePath()) != pathKey(file.path)
        || !hooks_.editor(check_.report.destination, file.path, Access::Open)) {
        status_->setText(tr("Open an editable, unshared file in the destination project."));
        return;
    }
    start(Operation::Preview);
}

void IntegrationDraftDialog::togglePause() {
    paused_ = !paused_;
    list_->setEnabled(!paused_);
    pause_->setText(paused_ ? tr("Resume") : tr("Pause"));
    if (paused_) {
        resetPreview();
        status_->setText(tr("Paused. Your editor tabs are unchanged."));
    } else {
        start(Operation::Preview);
    }
}

void IntegrationDraftDialog::skipFile() {
    if (active_ < 0) {
        return;
    }
    auto& file = files_[active_];
    file.skipped = !file.skipped;
    const QSignalBlocker block(list_);
    file.item->setText(3, file.skipped ? tr("Skipped") : tr("Needs preview"));
    if (file.skipped) {
        resetPreview();
        status_->setText(tr("Skipped"));
    } else {
        start(Operation::Preview);
    }
}

IntegrationDraftDialog::Sample IntegrationDraftDialog::evaluate(const IntegrationReport& report, const Request& request,
                                                               AdoptionFile file) {
    Sample result;
    result.file = std::move(file);
    if (!result.file.error.isEmpty()) {
        return result;
    }
    auto& inputs = result.selected;
    inputs = result.file.inputs;
    inputs.parts.clear();
    for (int i : request.marked) {
        inputs.parts.append(result.file.inputs.parts.at(i));
    }
    const auto& buffer = request.buffer.value_or(inputs.saved);
    if (!inputs.parts.isEmpty()) {
        result.expired = !request.resolutions.isEmpty() && request.digests != result.file.digests;
        result.plan = result.expired ? planAdoption(inputs, buffer) : planAdoption(inputs, buffer, request.resolutions);
    } else {
        result.plan.preview = buffer;
        result.plan.error = tr("Select a change in this file.");
    }
    if (request.applied) {
        result.review = reviewAdoption(request.applied->inputs, request.applied->plan, inputs.saved, report);
    }
    return result;
}

IntegrationDraftDialog::Batch IntegrationDraftDialog::inspect(const WorktreeComparison& comparison, const IntegrationCheck& check,
                                                             const QList<IntegrationSelection>& selected,
                                                             const QList<Request>& requests, const QString& checkpoints,
                                                             const Token& token, Operation operation) {
    Batch result;
    result.check = check;
    if (operation == Operation::Recheck) {
        result.check = checkIntegration(comparison, selected, check.report.destination, checkpoints, check.report, token);
        if (!result.check.error.isEmpty()) {
            result.error = result.check.error;
            return result;
        }
    } else if (operation != Operation::Replan && !integrationCurrent(check.report, checkpoints, token)) {
        result.error = tr("A worktree changed. Recheck saved files before continuing.");
        return result;
    }
    QList<QList<ChangeRef>> groups;
    for (const auto& request : requests) {
        if (token->load()) return {};
        groups.append(request.tooLarge ? QList<ChangeRef>() : currentRefs(result.check.report, request.refs));
    }
    auto files = requests.size() == 1 && requests.first().cached
        ? QList<AdoptionFile>{*requests.first().cached} : readAdoptionFiles(comparison, result.check, selected, groups, token);
    if (files.size() != requests.size()) {
        result.error = tr("Select up to 100 changes in UTF-8 files of at most 256 KiB.");
        return result;
    }
    for (int i = 0; i < requests.size(); ++i) {
        if (token->load()) return {};
        const auto& request = requests.at(i);
        if (request.tooLarge) {
            files[i].error = tr("Select up to 100 changes in UTF-8 files of at most 256 KiB.");
        } else if (groups.at(i).isEmpty()) {
            files[i].error = tr("Select this change again in the comparison.");
        }
        result.samples.append(evaluate(result.check.report, request, std::move(files[i])));
    }
    return result;
}

void IntegrationDraftDialog::start(Operation operation) {
    if (active_ < 0 || paused_ || manualDirty_ || !hooks_.editor) {
        return;
    }
    auto& active = files_[active_];
    if (operation == Operation::Replan && (sample_.file.path.isEmpty() || stale_)) {
        operation = Operation::Preview;
    }
    if (active.skipped && operation != Operation::Recheck) {
        status_->setText(tr("Skipped"));
        updateActions();
        return;
    }
    if (operation == Operation::Apply && (token_ || !confirm_->isChecked() || !stillCurrent(sample_.file))) {
        status_->setText(tr("The document changed. Preview again before applying."));
        confirm_->setChecked(false);
        updateActions();
        return;
    }
    cancel();
    token_ = std::make_shared<std::atomic_bool>(false);
    if (operation == Operation::Preview || operation == Operation::Recheck) {
        stamp_ = snapshot(active);
    }
    confirm_->setChecked(false);
    status_->setText(tr("Checking the worktrees and editor…"));
    applying_ = operation == Operation::Apply;
    if (applying_ || operation == Operation::Recheck) checked_ = false;
    list_->setEnabled(!applying_ && operation != Operation::Recheck);
    updateActions();
    submit(operation);
}

void IntegrationDraftDialog::submit(Operation operation) {
    QList<Request> requests;
    QList<Stamp> stamps;
    for (int i = 0; i < files_.size(); ++i) {
        if (i != active_ && operation != Operation::Recheck) {
            continue;
        }
        const auto& file = files_.at(i);
        const auto stamp = i == active_ ? stamp_ : snapshot(file);
        watch(i, stamp.editor);
        stamps.append(stamp);
        const auto buffer = stamp.editor ? std::optional(stamp.buffer) : std::nullopt;
        const bool review = !stamp.modified && (operation == Operation::Recheck || file.reviewed);
        const bool reuse = operation == Operation::Replan && sample_.file.error.isEmpty();
        requests.append({file.refs, marked(file), buffer, file.resolutions, review ? file.applied : std::nullopt,
                         reuse ? std::optional(sample_.file) : std::nullopt, file.digests, stamp.tooLarge});
    }
    auto* watcher = new QFutureWatcher<Batch>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, operation, stamps, token = token_] {
        watcher->deleteLater();
        if (token != token_ || token->load() || !isVisible()) {
            return;
        }
        token_.reset();
        applying_ = false;
        list_->setEnabled(true);
        if (!unchanged(stamps, operation == Operation::Recheck)) {
            invalidate();
            return;
        }
        finish(operation, watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(draftPool(), &IntegrationDraftDialog::inspect, comparison_, check_, selected_,
                                         requests, checkpoints_, token_, operation));
}

bool IntegrationDraftDialog::unchanged(const QList<Stamp>& stamps, bool all) const {
    if (hooks_.project && pathKey(hooks_.project()) != pathKey(check_.report.destination)) {
        return false;
    }
    for (int i = 0; i < stamps.size(); ++i) {
        const auto& stamp = stamps.at(i);
        const auto now = snapshot(files_.at(all ? i : active_));
        if (stamp.revision != now.revision || stamp.editor != now.editor || stamp.document != now.document
            || stamp.modified != now.modified || stamp.tooLarge != now.tooLarge || stamp.buffer != now.buffer) {
            return false;
        }
    }
    return true;
}

void IntegrationDraftDialog::finish(Operation operation, const Batch& result) {
    if (!result.error.isEmpty() || result.samples.isEmpty()) {
        checked_ = false;
        resetPreview();
        status_->setText(result.error);
        return;
    }
    if (operation == Operation::Apply) {
        auto* modal = QApplication::activeModalWidget();
        if (modal && modal != this && !modal->isAncestorOf(this)) {
            invalidate();
        } else {
            commit(result.samples.first());
        }
        return;
    }
    stale_ = false;
    const bool all = operation == Operation::Recheck;
    if (all) {
        check_ = result.check;
        checked_ = true;
        for (int i = 0; i < files_.size(); ++i) {
            updateRows(files_[i], result.samples.at(i));
        }
    }
    sample_ = result.samples.at(all ? active_ : 0);
    auto& file = files_[active_];
    if (!all) {
        updateRows(file, sample_);
    }
    if (!sample_.file.error.isEmpty()) {
        const auto error = sample_.file.error;
        resetPreview();
        status_->setText(error);
        return;
    }
    describe();
    showReview(file);
    if (all && sample_.review) {
        tabs_->setCurrentIndex(kReviewPage);
    }
    updateActions();
}

void IntegrationDraftDialog::commit(const Sample& fresh) {
    auto& file = files_[active_];
    if (!fresh.file.error.isEmpty() || !fresh.plan.error.isEmpty() || fresh.file.digests != sample_.file.digests
        || fresh.plan.edits != sample_.plan.edits || fresh.plan.preview != sample_.plan.preview || !stillCurrent(fresh.file)) {
        resetPreview();
        status_->setText(tr("The document changed. Preview again before applying."));
        return;
    }
    const auto guard = QPointer<IntegrationDraftDialog>(this);
    const auto editor = stamp_.editor;
    const int revision = stamp_.revision;
    stamp_ = {};
    if (!editor->applyAdoption(fresh.file, revision, fresh.plan.edits)) {
        resetPreview();
        status_->setText(tr("The document changed. Preview again before applying."));
        return;
    }
    if (!guard) {
        return;
    }
    file.applied = Applied{fresh.selected, fresh.plan};
    sample_.plan.edits.clear();
    file.resolutions.clear();
    file.resolvedLines.clear();
    file.expiredLines.clear();
    changed(fresh.file.path);
    status_->setText(tr("In editor. Save the file, then recheck. Undo follows the usual typing order."));
    updateActions();
    emit adopted(fresh.file.path);
}

void IntegrationDraftDialog::watch(int index, CodeEditor* editor) {
    auto& file = files_[index];
    if (file.observed == editor) {
        return;
    }
    if (file.observed) {
        disconnect(file.observed, nullptr, this, nullptr);
    }
    expire(file);
    file.observed = editor;
    if (!editor) {
        return;
    }
    const auto update = [this, path = absolutePath(file)] { changed(path); };
    connect(editor, &CodeEditor::saved, this, update);
    connect(editor, &CodeEditor::pathChanged, this, update);
    connect(editor, &CodeEditor::formatChanged, this, update);
    // QWidget 發出 destroyed 時，編輯器欄位已釋放，但 QPointer 可能仍非空。
    // QWidget can emit destroyed after the editor's members are gone but before QPointer clears.
    connect(editor, &QObject::destroyed, this, [this, index, editor, update] {
        auto& observed = files_[index].observed;
        if (observed && observed.data() != editor) {
            return;
        }
        observed.clear();
        if (index == active_) {
            stamp_.editor.clear();
        }
        update();
    });
    connect(editor, &QPlainTextEdit::textChanged, this, update);
}

void IntegrationDraftDialog::expire(File& file) {
    if (!file.resolutions.isEmpty()) {
        file.expiredLines = file.resolvedLines;
        file.resolvedLines.clear();
        file.resolutions.clear();
    }
}

void IntegrationDraftDialog::invalidate() {
    cancel();
    stale_ = true;
    checked_ = false;
    stamp_ = {};
    sample_.plan.edits.clear();
    sample_.review.reset();
    review_->clear();
    confirm_->setChecked(false);
    status_->setText(tr("The document changed. Preview again before applying."));
    updateActions();
}

void IntegrationDraftDialog::changed(const QString& path) {
    const QSignalBlocker block(list_);
    for (int i = 0; i < files_.size(); ++i) {
        auto& file = files_[i];
        if (pathKey(path) != pathKey(absolutePath(file))) {
            continue;
        }
        const auto* editor = file.observed.data();
        if (i == active_ && editor && stamp_.editor == editor && editor->document() == stamp_.document
            && editor->textRevision() == stamp_.revision && editor->document()->isModified() == stamp_.modified
            && pathKey(editor->filePath()) == pathKey(path)) {
            updateActions();
            return;
        }
        file.reviewed = false;
        file.exact = false;
        checked_ = false;
        expire(file);
        if (file.applied) {
            const bool same = editor && !exceedsPreview(editor) && editor->currentText() == file.applied->plan.preview;
            if (!editor || pathKey(editor->filePath()) != pathKey(path)) {
                file.item->setText(3, tr("Editor closed or renamed"));
            } else if (editor->document()->isModified()) {
                file.item->setText(3, same ? tr("In editor") : tr("Editor changed. Use normal undo order."));
            } else {
                file.item->setText(3, same ? tr("Saved · recheck") : tr("Saved content differs"));
            }
        } else if (!file.skipped) {
            file.item->setText(3, tr("Needs preview"));
        }
        file.item->setToolTip(3, Qt::convertFromPlainText(file.item->text(3)));
        for (int row = 0; row < file.item->childCount(); ++row) {
            file.item->child(row)->setText(3, tr("Needs preview"));
        }
        if (active_ == i) {
            invalidate();
        } else {
            updateActions();
        }
        return;
    }
}

void IntegrationDraftDialog::updateRows(File& file, const Sample& sample) {
    const QSignalBlocker block(list_);
    file.reviewed = sample.review.has_value();
    file.exact = sample.review && sample.review->exact;
    if (sample.expired) {
        expire(file);
    }
    const auto marks = marked(file);
    const auto& plan = sample.plan;
    const auto error = sample.file.error.isEmpty() ? plan.error : sample.file.error;
    for (int i = 0; i < file.item->childCount(); ++i) {
        auto* row = file.item->child(i);
        row->setText(3, marks.contains(i) ? error : tr("Skipped"));
        if (hooks_.owner && i < sample.file.inputs.parts.size()) {
            const auto owner = hooks_.owner(sample.file.inputs.parts.at(i).ref);
            row->setText(2, owner.isEmpty() ? tr("Unassigned") : owner);
            row->setToolTip(2, Qt::convertFromPlainText(row->text(2)));
        }
    }
    QStringList reasons;
    for (const auto& region : plan.regions) {
        const auto label = region.manual ? tr("Manually resolved") : region.skipped ? tr("Skipped") : reason(region.issue);
        if (region.issue != Issue::Ready && !region.skipped && !region.manual) {
            reasons << label;
        }
        for (auto i : region.parts) {
            file.item->child(marks.at(i))->setText(3, label);
        }
    }
    reasons.removeDuplicates();
    QString status = !error.isEmpty() ? error : reasons.isEmpty() ? tr("Located") : reasons.join(QStringLiteral(" · "));
    if (sample.review) {
        status = sample.review->exact ? tr("Saved as previewed") : tr("Saved content differs");
    } else if (file.applied && file.observed && !exceedsPreview(file.observed) && file.observed->document()->isModified()) {
        status = file.observed->currentText() == file.applied->plan.preview ? tr("In editor") : tr("Editor changed. Use normal undo order.");
    }
    file.item->setText(3, file.skipped ? tr("Skipped") : tr("%1 selected · %2").arg(marks.size()).arg(status));
    file.item->setToolTip(3, Qt::convertFromPlainText(file.item->text(3)));
}

void IntegrationDraftDialog::describe() {
    const auto& file = sample_.file;
    const auto& plan = sample_.plan;
    before_->setPlainText(stamp_.editor ? stamp_.buffer : file.inputs.saved);
    after_->setPlainText(plan.preview);
    ancestor_->setPlainText(file.inputs.ancestor);
    left_->setPlainText(file.left);
    right_->setPlainText(file.right);
    saved_->setPlainText(file.inputs.saved);
    showEdits(before_, after_, plan);
    focusChange();
    const QSignalBlocker block(conflict_);
    conflict_->clear();
    for (int i = 0; i < plan.regions.size(); ++i) {
        const auto& region = plan.regions.at(i);
        if (region.conflict()) {
            const int line = before_->document()->findBlock(region.edit.start).blockNumber() + 1;
            conflict_->addItem(tr("Line %1 · %2").arg(line).arg(reason(region.issue)), i);
        }
    }
    showConflict();
    QString text = plan.error;
    if (text.isEmpty() && !stillCurrent(file)) {
        text = tr("Open an editable, unshared file in the destination project.");
    } else if (text.isEmpty() && plan.edits.isEmpty()) {
        text = tr("No edits ready. Resolve or uncheck blocked changes.");
    } else if (text.isEmpty()) {
        text = tr("%1 edits · %2 local changes in preview · One undo. No automatic save.").arg(plan.edits.size()).arg(plan.local.size());
    }
    auto& expired = files_[active_].expiredLines;
    if (!expired.isEmpty()) {
        text += u'\n' + tr("The selection changed. Review manual resolutions again.") + u' ' + tr("Lines %1").arg(expired.join(", "));
        expired.clear();
    }
    status_->setText(text);
}

void IntegrationDraftDialog::showConflict() {
    const QSignalBlocker block(manual_);
    manualDirty_ = false;
    if (conflict_->currentIndex() < 0) {
        optionA_->clear();
        optionB_->clear();
        manual_->clear();
    } else {
        const auto& region = sample_.plan.regions.at(conflict_->currentData().toInt());
        optionA_->setPlainText(region.left);
        optionB_->setPlainText(region.right);
        manual_->setPlainText(region.manual ? region.edit.after : region.edit.before);
    }
    updateActions();
}

void IntegrationDraftDialog::resolve(bool skip) {
    if (!resolve_->isEnabled() || (manualDirty_ && skip) || conflict_->currentIndex() < 0 || token_) {
        return;
    }
    const auto& region = sample_.plan.regions.at(conflict_->currentData().toInt());
    auto& file = files_[active_];
    file.digests = sample_.file.digests;
    file.resolutions.removeIf([&](const auto& r) { return r.parts == region.parts; });
    const int line = before_->document()->findBlock(region.edit.start).blockNumber() + 1;
    const auto number = QString::number(line);
    if (!file.resolvedLines.contains(number)) {
        file.resolvedLines.append(number);
    }
    const auto text = manual_->document()->toRawText().replace(QChar::ParagraphSeparator, u'\n');
    file.resolutions.append(region.resolve(skip ? std::nullopt : std::optional(text)));
    manualDirty_ = false;
    tabs_->setCurrentIndex(0);
    start(Operation::Replan);
}

void IntegrationDraftDialog::updateActions() {
    const bool file = active_ >= 0 && !paused_;
    const bool idle = file && !token_;
    const bool selected = idle && !files_.at(active_).skipped;
    const bool loaded = selected && sample_.file.error.isEmpty() && !sample_.file.path.isEmpty();
    const bool valid = loaded && !stale_ && stillCurrent(sample_.file);
    const bool ready = valid && !manualDirty_ && !sample_.plan.edits.isEmpty();
    if (!token_) {
        list_->setEnabled(!paused_ && !manualDirty_);
    }
    pause_->setEnabled(!manualDirty_ && !applying_);
    open_->setEnabled(loaded && !manualDirty_);
    confirm_->setEnabled(ready);
    apply_->setEnabled(ready && confirm_->isChecked());
    recheck_->setEnabled(idle && !manualDirty_);
    const auto pending = [](const File& entry) {
        return (entry.applied && !entry.reviewed)
            || (entry.observed && (entry.observed->isSaving() || entry.observed->document()->isModified()));
    };
    integration_->setEnabled(idle && checked_ && !manualDirty_ && std::none_of(files_.cbegin(), files_.cend(), pending));
    skip_->setEnabled(idle && !manualDirty_);
    skip_->setText(file && files_.at(active_).skipped ? tr("Resume File") : tr("Skip File"));
    resolve_->setEnabled(valid && conflict_->currentIndex() >= 0);
    discard_->setEnabled(idle && manualDirty_);
    omit_->setEnabled(resolve_->isEnabled() && !manualDirty_);
    manual_->setReadOnly(!resolve_->isEnabled());
    conflict_->setEnabled(loaded && conflict_->count() > 0 && !manualDirty_);
}

void IntegrationDraftDialog::showReview(const File& file) {
    if (!file.applied || !sample_.review) {
        review_->setPlainText(tr("Save in the editor, then recheck saved files."));
        return;
    }
    const auto& review = *sample_.review;
    QStringList lines{review.exact ? tr("Saved as previewed") : tr("Saved content differs")};
    for (int i = 0; i < file.applied->inputs.parts.size(); ++i) {
        const auto& part = file.applied->inputs.parts.at(i);
        QString label = review.unknown.contains(i) ? tr("Unknown") : review.missing.contains(i) ? tr("Missing or different")
                                                                                                 : tr("Same content and mode");
        if (review.manual.contains(i)) {
            label += QStringLiteral(" · ") + tr("Manual resolution changed");
        }
        lines << tr("%1 · Line %2 · %3").arg(part.right ? "B" : "A").arg(part.segment.base.start + 1).arg(label);
    }
    if (!review.exact && review.differences.isEmpty()) lines << tr("Diff limit reached");
    for (const auto& diff : review.differences) {
        lines << tr("Extra change at line %1 · −%2 +%3").arg(diff.currentStart + 1).arg(diff.baseCount).arg(diff.currentCount);
    }
    lines << QString() << tr("Preview") << file.applied->plan.preview << tr("Saved destination") << sample_.file.inputs.saved;
    review_->setPlainText(lines.join(u'\n'));
}

bool IntegrationDraftDialog::confirmClose() {
    QStringList pending, unsaved, manual;
    for (const auto& file : files_) {
        const auto name = file.refs.first().path;
        auto* editor = hooks_.editor ? hooks_.editor(check_.report.destination, absolutePath(file), Access::Find) : nullptr;
        if (editor && pathKey(editor->filePath()) != pathKey(absolutePath(file))) {
            editor = nullptr;
        }
        const bool same = editor ? file.applied && !exceedsPreview(editor) && editor->currentText() == file.applied->plan.preview
                                 : file.exact && checked_;
        if (!file.applied || !same
            || file.applied->inputs.parts.size() != file.refs.size()
            || std::any_of(file.applied->plan.regions.cbegin(), file.applied->plan.regions.cend(), [](const auto& region) {
                   return region.skipped;
               })) {
            pending << name;
        }
        if (editor && editor->document()->isModified()) {
            unsaved << name;
        }
        if ((manualDirty_ && active_ >= 0 && &file == &files_.at(active_)) || !file.resolutions.isEmpty()) {
            manual << name;
        }
    }
    if (pending.isEmpty() && unsaved.isEmpty() && manual.isEmpty()) {
        return true;
    }
    QStringList text;
    if (!pending.isEmpty()) {
        text << tr("Not yet adopted") << pending;
    }
    if (!unsaved.isEmpty()) {
        text << tr("Unsaved in the editor") << unsaved;
    }
    if (!manual.isEmpty()) {
        text << tr("Manual resolutions will be discarded") << manual;
    }
    text << tr("Close the list? Editors stay as they are. Nothing will be saved or undone.");
    QMessageBox box(QMessageBox::Question, windowTitle(), text.join(u'\n'), QMessageBox::Yes | QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec() == QMessageBox::Yes;
}

void IntegrationDraftDialog::cancelApplying(QWidget* parent, const QList<CodeEditor*>& closing) {
    for (auto* draft : parent->findChildren<IntegrationDraftDialog*>()) {
        if (!draft->applying_) continue;
        for (auto* editor : closing) {
            if (editor->document() == draft->stamp_.document) {
                draft->invalidate();
                break;
            }
        }
    }
}

bool IntegrationDraftDialog::closeUnder(QWidget* parent) {
    QList<QPointer<IntegrationDraftDialog>> drafts;
    for (auto* dialog : parent->findChildren<IntegrationDraftDialog*>()) {
        drafts.append(dialog);
    }
    for (const auto& dialog : std::as_const(drafts)) {
        if (dialog && dialog->isVisible() && !dialog->close()) {
            return false;
        }
    }
    return true;
}

void IntegrationDraftDialog::done(int result) {
    if (closing_) {
        return;
    }
    closing_ = true;
    if (applying_) {
        invalidate();
    }
    const bool close = confirmClose();
    closing_ = false;
    if (close) {
        cancel();
        QDialog::done(result);
    }
}

}  // namespace je
