#include "ui/SharedDebug.h"

#include "core/LspTypes.h"
#include "ui/DebugPanel.h"
#include "ui/UiMetrics.h"

#include <QDialog>
#include <QDialogButtonBox>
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

bool DebugStop::sameFrame(const DebugStop& other) const {
    if (process != other.process || thread <= 0 || thread != other.thread || frame < 0 || frame != other.frame ||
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
enum Column { Field, Value, Previous, Change };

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

void addLocals(QTreeWidget* tree, const QList<DebugVariable>& locals, const std::optional<DebugStop>& previous, bool match) {
    const QSignalBlocker blocker(tree);
    QHash<QString, QTreeWidgetItem*> rows;
    for (const auto& variable : locals) {
        auto* item = addField(tree, variable.name, variable.value);
        rows.insert(variable.name, rows.contains(variable.name) ? nullptr : item);
    }
    if (!previous) {
        return;
    }
    for (const auto& [name, value] : previous->values) {
        auto* item = rows.value(name);
        if (!item) {
            item = new QTreeWidgetItem(tree, {name});
            item->setDisabled(true);
        } else if (match) {
            item->setText(Change, item->text(Value) == value ? SharedDebug::tr("Unchanged") : SharedDebug::tr("Changed"));
        }
        item->setText(Previous, value);
    }
}

class StopPicker final : public QDialog {
public:
    StopPicker(DebugPanel* panel, const DebugStop& stop, const QString& reason, const QString& root,
               const std::optional<DebugStop>& previous)
        : QDialog(panel->window()), fields(new QTreeWidget(this)), preview(new QPlainTextEdit(this)) {
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(SharedDebug::tr("Choose Stop Details for Handoff…"));
        resize(scaled(kWidth), scaled(kHeight));
        auto* layout = new QVBoxLayout(this);
        auto* note = new QLabel(SharedDebug::tr("Only checked fields go into the draft. Sharing does not transfer debugger control."), this);
        note->setWordWrap(true);
        layout->addWidget(note);
        fields->setHeaderLabels({SharedDebug::tr("Include"), SharedDebug::tr("Current value"),
                                 SharedDebug::tr("Remembered value"), SharedDebug::tr("Change")});
        fields->header()->setStretchLastSection(false);
        fields->setColumnWidth(Field, scaled(kLabelWidth));
        fields->header()->setSectionResizeMode(Value, QHeaderView::Stretch);
        fields->header()->setSectionResizeMode(Previous, QHeaderView::Stretch);
        fields->setColumnHidden(Previous, !previous);
        fields->setColumnHidden(Change, !previous);
        fields->setRootIsDecorated(false);
        fields->setUniformRowHeights(true);
        addStack(fields, stop, reason, root);
        firstLocal = fields->topLevelItemCount();
        const bool match = previous && stop.sameFrame(*previous);
        if (previous && !match) {
            layout->addWidget(new QLabel(SharedDebug::tr("Frame match uncertain. Compare the two columns manually."), this));
        }
        const auto locals = panel->loadedLocals();
        addLocals(fields, locals, previous, match);
        if (locals.isEmpty()) {
            connect(panel, &DebugPanel::localsLoaded, this, [this, panel, previous, match] {
                while (fields->topLevelItemCount() > firstLocal) {
                    delete fields->takeTopLevelItem(firstLocal);
                }
                addLocals(fields, panel->loadedLocals(), previous, match);
            }, Qt::SingleShotConnection);
        }
        layout->addWidget(fields, 2);
        preview->setReadOnly(true);
        layout->addWidget(preview, 1);
        layout->addWidget(buttons());
        connect(fields, &QTreeWidget::itemChanged, this, [this] { refresh(); });
        refresh();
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
            }
        });
        return box;
    }

    void refresh() {
        selected.clear();
        QStringList lines;
        for (int i = 0; i < fields->topLevelItemCount(); ++i) {
            const auto* row = fields->topLevelItem(i);
            if (row->checkState(Field) != Qt::Checked) {
                continue;
            }
            lines.append(row->text(Field) + QStringLiteral(" = ") + row->text(Value));
            if (i >= firstLocal && !row->data(Value, Qt::UserRole).toBool()) {
                selected.append({row->text(Field), row->text(Value)});
            }
        }
        preview->setPlainText(lines.join(u'\n'));
        add->setEnabled(!lines.isEmpty());
        remember->setEnabled(!selected.isEmpty());
    }

    QTreeWidget* fields;
    QPlainTextEdit* preview;
    QPushButton* remember;
    QPushButton* add;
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
    const DebugStop stop{session_->currentProcess(), session_->currentThread(), session_->currentFrame(), session_->frames(), {}};
    auto* dialog = new StopPicker(panel, stop, session_->stopReason(), root, remembered_);
    picker_ = dialog;
    connect(this, &SharedDebug::stopExpired, dialog, &QDialog::reject);
    connect(session_, &DebugSession::scopesChanged, dialog, [this, dialog, frame = stop.frame] {
        if (session_->currentFrame() != frame) {
            dialog->reject();
        }
    });
    const auto current = stopCurrent();
    connect(dialog->remember, &QPushButton::clicked, dialog, [this, dialog, stop, current] {
        if (current() && dialog->isVisible()) {
            remembered_ = stop;
            remembered_->values = dialog->selected;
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
