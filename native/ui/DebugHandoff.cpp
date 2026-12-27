#include "ui/SharedDebug.h"

#include "core/LspTypes.h"
#include "ui/DebugPanel.h"
#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QLineEdit>
#include <QRegularExpression>
#include <QDir>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace je {

QString DebugExpectation::comparison(const DebugVariable& actual) const {
    if (actual.name.isEmpty() || actual.name != name || actual.value.isEmpty()) {
        return SharedDebug::tr("Not loaded");
    }
    if (actual.value.contains(QStringLiteral("...")) || actual.value.contains(QChar(0x2026))) {
        return SharedDebug::tr("Truncated");
    }
    if (!type.isEmpty() && actual.type != type) {
        return actual.type.isEmpty() ? SharedDebug::tr("Unknown") : SharedDebug::tr("Different type");
    }
    const bool match = operation == QStringLiteral("!=") ? value != actual.value : value == actual.value;
    return match ? SharedDebug::tr("Matches") : SharedDebug::tr("Different value");
}

void SharedDebug::setExpectation(DebugExpectation expected) {
    if (isActive() && !clientControls()) {
        expected_ = std::move(expected);
    }
}

void SharedDebug::clearComparison() {
    history_.clear();
    expected_ = {};
    if (picker_) {
        picker_->reject();
    }
}

bool DebugStop::sameFrame(const DebugStop& other) const {
    if (pytest.number != other.pytest.number || process != other.process || thread <= 0 || thread != other.thread || frame < 0 || frame != other.frame ||
        stack.size() != other.stack.size() || frame >= stack.size()) {
        return false;
    }
    // 停點間不能只靠框架編號。核對完整呼叫路徑及呼叫者位置，遞迴時保守並列。
    // Frame IDs alone do not survive a resume. Check the call chain and caller sites, treating recursion as ambiguous.
    for (int i = frame; i < stack.size(); ++i) {
        const auto& a = stack.at(i);
        const auto& b = other.stack.at(i);
        if (a.path.isEmpty() || a.name.isEmpty() || a.path != b.path || a.name != b.name ||
            (i != frame && (a.line != b.line || a.column != b.column ||
                            (a.path == stack.at(frame).path && a.name == stack.at(frame).name)))) {
            return false;
        }
    }
    return true;
}

namespace {

constexpr int kWidth = 760;
constexpr int kHeight = 520;
constexpr int kLabelWidth = 170;
constexpr int kHistoryLimit = 20;
constexpr int kMaxHistoryWidth = 256;
enum Column { Field, Value, Previous, Change, Expected, ComparisonResult, Older, Type };

QString location(const DebugFrame& frame, const QString& root) {
    if (frame.path.isEmpty()) {
        return {};
    }
    const bool local = !root.isEmpty() && pathKey(frame.path).startsWith(pathKey(root) + u'/');
    return (local ? QDir(root).relativeFilePath(frame.path) : frame.path) + u':' + QString::number(frame.line + 1);
}

QTreeWidgetItem* addField(QTreeWidget* tree, const QString& name, const QString& value, bool checked = false) {
    auto* row = new QTreeWidgetItem(tree, {name, value});
    row->setCheckState(Field, checked ? Qt::Checked : Qt::Unchecked);
    return row;
}

void addStack(QTreeWidget* tree, const DebugStop& stop, const QString& reason, const QString& root) {
    addField(tree, SharedDebug::tr("Stop reason"), reason, true);
    const QString place = location(stop.stack.value(stop.frame), root);
    if (!place.isEmpty()) {
        addField(tree, SharedDebug::tr("Location"), place, true);
    }
    for (int i = 0; i < stop.stack.size(); ++i) {
        const auto& frame = stop.stack.at(i);
        addField(tree, SharedDebug::tr("Frame %1").arg(i), frame.name + u' ' + location(frame, root));
    }
}

void labelSteps(QTreeWidget* fields, const DebugStop& stop, const QList<DebugStop>& history) {
    const auto label = [fields](int column, const PytestDebugStep& step) {
        if (step.number > 0) {
            auto* header = fields->headerItem();
            header->setText(column, SharedDebug::tr("Step %1 · Hit %2").arg(step.number).arg(step.hits));
            header->setToolTip(column, SharedDebug::stepText(step).toHtmlEscaped());
        }
    };
    label(Value, stop.pytest);
    if (!history.isEmpty()) {
        label(Previous, history.first().pytest);
    }
    if (history.size() > 1) {
        label(Older, history.last().pytest);
    }
}

void addLocals(QTreeWidget* tree, const QList<DebugVariable>& locals, const QList<DebugStop>& history, bool match) {
    const QSignalBlocker blocker(tree);
    QHash<QString, QTreeWidgetItem*> rows;
    for (const auto& variable : locals) {
        auto* item = addField(tree, variable.name, variable.value);
        item->setData(Field, Qt::UserRole, variable.expandedChild);
        item->setText(Type, variable.type);
        rows.insert(variable.name, rows.contains(variable.name) ? nullptr : item);
    }
    if (history.isEmpty()) {
        return;
    }
    for (const auto& [name, value] : history.first().values) {
        auto* item = rows.value(name);
        if (!item) {
            item = new QTreeWidgetItem(tree, {name});
            item->setDisabled(true);
            rows.insert(name, item);
        } else if (match && value != QStringLiteral("[…]") && value.size() < kMaxHistoryWidth) {
            item->setText(Change, item->text(Value) == value ? SharedDebug::tr("Unchanged") : SharedDebug::tr("Changed"));
        }
        item->setText(Previous, value);
    }
    if (history.size() > 1) {
        for (const auto& [name, value] : history.last().values) {
            auto* item = rows.value(name);
            if (!item) {
                item = new QTreeWidgetItem(tree, {name});
                item->setDisabled(true);
            }
            item->setText(Older, value);
        }
    }
}

class StopPicker final : public QDialog {
public:
    StopPicker(DebugPanel* panel, const DebugStop& stop, const QString& reason, const QString& root,
               const QList<DebugStop>& history, const DebugExpectation& expected)
        : QDialog(panel->window()), fields(new QTreeWidget(this)), preview(new QPlainTextEdit(this)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(SharedDebug::tr("Choose Stop Details for Handoff…"));
        resize(scaled(kWidth), scaled(kHeight));
        auto* layout = new QVBoxLayout(this);
        auto* note = new QLabel(SharedDebug::tr("Only checked fields go into the draft. Sharing does not transfer debugger control."), this);
        note->setWordWrap(true);
        layout->addWidget(note);
        fields->setHeaderLabels({SharedDebug::tr("Include"), SharedDebug::tr("Current value"),
                                 SharedDebug::tr("History 1"), SharedDebug::tr("Change"), SharedDebug::tr("Expected"),
                                 SharedDebug::tr("Comparison"), SharedDebug::tr("History 2"), SharedDebug::tr("Type")});
        fields->header()->setStretchLastSection(false);
        fields->setColumnWidth(Field, scaled(kLabelWidth));
        fields->header()->setSectionResizeMode(Value, QHeaderView::Stretch);
        fields->header()->setSectionResizeMode(Previous, QHeaderView::Stretch);
        fields->setColumnHidden(Previous, history.isEmpty());
        fields->setColumnHidden(Change, history.isEmpty());
        fields->setColumnHidden(Older, history.size() < 2);
        labelSteps(fields, stop, history);
        fields->setRootIsDecorated(false);
        fields->setUniformRowHeights(true);
        addStack(fields, stop, reason, root);
        firstLocal = fields->topLevelItemCount();
        const bool steps = stop.pytest.number && !history.isEmpty() && history.first().pytest.number &&
                           stop.pytest.number != history.first().pytest.number;
        const bool match = !history.isEmpty() && (steps || stop.sameFrame(history.first()));
        if (!history.isEmpty() && !match) {
            layout->addWidget(new QLabel(SharedDebug::tr("Frame match uncertain. Compare the two columns manually."), this));
        }
        const bool expanded = stop.pytest.number > 0;
        const auto locals = panel->loadedLocals(expanded);
        addLocals(fields, locals, history, match);
        expectation(layout, expected);
        if (locals.isEmpty()) {
            connect(panel, &DebugPanel::localsLoaded, this, [this, panel, history, match, expanded] {
                while (fields->topLevelItemCount() > firstLocal) {
                    delete fields->takeTopLevelItem(firstLocal);
                }
                addLocals(fields, panel->loadedLocals(expanded), history, match);
                compare();
            }, Qt::SingleShotConnection);
        }
        layout->addWidget(fields, 2);
        preview->setReadOnly(true);
        layout->addWidget(preview, 1);
        historyPreview = new QPlainTextEdit(this);
        historyPreview->setReadOnly(true);
        historyPreview->setObjectName("localHistoryPreview");
        layout->addWidget(historyPreview, 1);
        layout->addWidget(buttons());
        connect(fields, &QTreeWidget::itemChanged, this, [this] { refresh(); });
        refresh();
    }

    void expectation(QVBoxLayout* layout, const DebugExpectation& expected) {
        auto* row = new QHBoxLayout;
        name = new QLineEdit(expected.name, this);
        name->setPlaceholderText(SharedDebug::tr("Variable"));
        type = new QLineEdit(expected.type, this);
        type->setObjectName("expectedType");
        type->setPlaceholderText(SharedDebug::tr("Type"));
        value = new QLineEdit(expected.value, this);
        value->setObjectName("expectedValue");
        value->setPlaceholderText(SharedDebug::tr("Expected"));
        operation = new QComboBox(this);
        operation->addItems({QStringLiteral("=="), QStringLiteral("!=")});
        operation->setCurrentText(expected.operation);
        for (auto* edit : {name, type, value}) {
            row->addWidget(edit);
            connect(edit, &QLineEdit::textChanged, this, [this] { compare(); });
        }
        row->insertWidget(2, operation);
        connect(operation, &QComboBox::currentIndexChanged, this, [this] { compare(); });
        connect(fields, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* item) {
            if (item && !item->isDisabled() && fields->indexOfTopLevelItem(item) >= firstLocal) {
                name->setText(item->text(Field));
            }
        });
        result = new QLabel(this);
        row->addWidget(result);
        clear = new QPushButton(SharedDebug::tr("Clear comparison"), this);
        row->addWidget(clear);
        layout->addLayout(row);
        compare();
    }

    void compare() {
        const QSignalBlocker block(fields);
        DebugExpectation expected{name->text(), type->text(), value->text(), operation->currentText()};
        result->setText(expected.name.isEmpty() ? QString() : SharedDebug::tr("Not loaded"));
        for (int i = firstLocal; i < fields->topLevelItemCount(); ++i) {
            auto* item = fields->topLevelItem(i);
            const bool active = item->text(Field) == expected.name && !item->isDisabled();
            item->setText(Expected, active ? expected.operation + u' ' + expected.value : QString());
            if (active) {
                result->setText(expected.comparison({item->text(Field), item->text(Value), item->text(Type)}));
            }
            item->setText(ComparisonResult, active ? result->text() : QString());
        }
    }

    QDialogButtonBox* buttons() {
        auto* box = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
        auto* mask = box->addButton(SharedDebug::tr("Mask Value"), QDialogButtonBox::ActionRole);
        mask->setObjectName("maskValue");
        remember = box->addButton(SharedDebug::tr("Remember Checked Variables"), QDialogButtonBox::ActionRole);
        remember->setObjectName("rememberStop");
        add = box->addButton(SharedDebug::tr("Add to Draft"), QDialogButtonBox::AcceptRole);
        add->setObjectName("addStop");
        connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(mask, &QPushButton::clicked, this, [this] {
            auto* row = fields->currentItem();
            if (row && !row->isDisabled()) {
                row->setData(Value, Qt::UserRole, true);
                row->setText(Value, QStringLiteral("[…]"));
                row->setText(Change, {});
                compare();
            }
        });
        return box;
    }

    void refresh() {
        selected.clear();
        QStringList lines;
        QStringList local;
        static const QRegularExpression sensitive(QStringLiteral("secret|pass|credential|token|key|auth|cookie"),
                                                   QRegularExpression::CaseInsensitiveOption);
        for (int i = 0; i < fields->topLevelItemCount(); ++i) {
            const auto* row = fields->topLevelItem(i);
            if (row->isDisabled() || row->checkState(Field) != Qt::Checked) {
                continue;
            }
            const auto label = row->data(Field, Qt::UserRole).toBool()
                ? SharedDebug::tr("Field %1").arg(i - firstLocal + 1) : row->text(Field);
            lines.append(label + QStringLiteral(" = ") + (i < firstLocal ? row->text(Value) : QStringLiteral("[…]")));
            if (i >= firstLocal && !row->data(Value, Qt::UserRole).toBool()) {
                const auto field = row->text(Field);
                const auto saved = sensitive.match(field).hasMatch() ? QStringLiteral("[…]") : row->text(Value).left(kMaxHistoryWidth);
                selected.append({field, saved});
                local << field + QStringLiteral(" = ") + saved;
            }
        }
        preview->setPlainText(lines.join(u'\n'));
        add->setEnabled(!lines.isEmpty());
        historyPreview->setVisible(!local.isEmpty());
        historyPreview->setPlainText(SharedDebug::tr("Local history preview (up to 20 fields)") + u'\n' + local.join(u'\n'));
        remember->setEnabled(!selected.isEmpty() && selected.size() <= kHistoryLimit);
    }

    QTreeWidget* fields;
    QPlainTextEdit* preview;
    QPushButton* remember;
    QPushButton* add;
    QPushButton* clear;
    QLineEdit* name;
    QLineEdit* type;
    QLineEdit* value;
    QComboBox* operation;
    QLabel* result;
    QPlainTextEdit* historyPreview;
    int firstLocal;
    QList<QPair<QString, QString>> selected;
};

}  // namespace

std::function<bool()> SharedDebug::stopCurrent() const {
    return [self = QPointer<const SharedDebug>(this), revision = stopRevision_] {
        return self && self->session_->isPaused() && self->stopRevision_ == revision;
    };
}

QDialog* SharedDebug::chooseStop(DebugPanel* panel, const QString& root) {
    if (!session_->isPaused()) {
        return nullptr;
    }
    if (picker_ && picker_->isVisible()) {
        picker_->raise();
        picker_->activateWindow();
        return picker_;
    }
    const DebugStop stop{session_->currentProcess(), session_->currentThread(), session_->currentFrame(),
                         session_->frames(), {}, session_->pytestStep()};
    auto* dialog = new StopPicker(panel, stop, session_->stopReason(), root, history_, expected_);
    picker_ = dialog;
    connect(this, &SharedDebug::stopExpired, dialog, &QDialog::reject);
    connect(session_, &DebugSession::scopesChanged, dialog, [this, dialog, frame = stop.frame] {
        if (session_->currentFrame() != frame) {
            dialog->reject();
        }
    });
    const auto current = stopCurrent();
    connect(dialog->clear, &QPushButton::clicked, this, &SharedDebug::clearComparison);
    connect(dialog->remember, &QPushButton::clicked, dialog, [this, dialog, stop, current] {
        if (current() && dialog->isVisible()) {
            if (!history_.isEmpty() && lastRemembered_ == stopRevision_) {
                history_.removeFirst();
            }
            lastRemembered_ = stopRevision_;
            history_.prepend(stop);
            history_.first().values = dialog->selected;
            if (history_.size() > 2) {
                history_.removeLast();
            }
            dialog->remember->setText(tr("Variables Remembered"));
        }
    });
    connect(dialog->add, &QPushButton::clicked, dialog, [this, dialog, current] {
        if (current() && dialog->isVisible()) {
            const auto text = dialog->preview->toPlainText();
            dialog->accept();
            emit stopChosen(text);
        }
    });
    dialog->show();
    return dialog;
}

}  // namespace je
