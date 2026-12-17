#include "ui/RefactorIntegration.h"

#include "core/InspectionRules.h"
#include "ui/CodeEditor.h"
#include "ui/UiMetrics.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTextDocument>
#include <QVBoxLayout>

namespace je {

namespace {

constexpr int kDialogWidth = 580;
constexpr int kDialogHeight = 480;
constexpr int kMaxDocumentCharacters = 1024 * 1024;

enum class PickerMode { Run, Configure };

class InspectionPicker final : public QDialog {
public:
    InspectionPicker(QWidget* parent, PickerMode mode, const QString& path, const QStringList& selected)
        : QDialog(parent), mode_(mode), target_(inspectionTarget(path)), filter_(new QLineEdit(this)),
          scope_(new QComboBox(this)), list_(new QListWidget(this)) {
        setAttribute(Qt::WA_DeleteOnClose);
        resize(scaled(kDialogWidth), scaled(kDialogHeight));
        auto* layout = new QVBoxLayout(this);
        if (mode == PickerMode::Run) {
            setWindowTitle(tr("Run Inspection"));
            if (target_ != InspectionTarget::Unsupported) {
                scope_->addItem(tr("Current file · %1").arg(QFileInfo(path).fileName()), true);
            }
            scope_->addItem(tr("Project · saved files"), false);
            layout->addWidget(scope_);
        } else {
            setWindowTitle(tr("Configure Current File Analysis"));
            scope_->hide();
            auto* note = new QLabel(tr("Choose built-in inspections for %1. Language servers and external tools "
                                       "keep their own settings.").arg(QFileInfo(path).fileName()), this);
            note->setWordWrap(true);
            layout->addWidget(note);
        }
        filter_->setPlaceholderText(tr("Filter by name or rule ID"));
        filter_->setClearButtonEnabled(true);
        layout->addWidget(filter_);
        layout->addWidget(list_);
        auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
        apply_ = buttons->addButton(mode == PickerMode::Run ? tr("Run") : tr("Save and Inspect"), QDialogButtonBox::AcceptRole);
        if (mode == PickerMode::Configure) {
            auto* reset = buttons->addButton(QDialogButtonBox::RestoreDefaults);
            connect(reset, &QPushButton::clicked, this, [this] { populate(defaultInspections(target_)); });
        }
        layout->addWidget(buttons);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        connect(scope_, &QComboBox::currentIndexChanged, this, [this] { populate({}); });
        connect(filter_, &QLineEdit::textChanged, this, [this] { filter(); });
        connect(list_, &QListWidget::itemActivated, this, [this] {
            if (mode_ == PickerMode::Run) {
                accept();
            }
        });
        populate(selected);
        filter_->setFocus();
    }

    bool currentFile() const {
        return mode_ == PickerMode::Configure || scope_->currentData().toBool();
    }

    QStringList codes() const {
        QStringList selected;
        for (int i = 0; i < list_->count(); ++i) {
            auto* item = list_->item(i);
            const bool enabled = mode_ == PickerMode::Run ? item == list_->currentItem() : item->checkState() == Qt::Checked;
            if (enabled) {
                selected.append(item->data(Qt::UserRole).toString());
            }
        }
        return selected;
    }

private:
    void populate(const QStringList& selected) {
        list_->clear();
        for (const auto& rule : inspectionRules()) {
            if (currentFile() && !rule.supports(target_)) {
                continue;
            }
            auto* item = new QListWidgetItem(rule.code + QStringLiteral("   ") + rule.title, list_);
            item->setData(Qt::UserRole, rule.code);
            if (mode_ == PickerMode::Configure) {
                item->setCheckState(selected.contains(rule.code) ? Qt::Checked : Qt::Unchecked);
            }
        }
        filter();
    }

    void filter() {
        const QString text = filter_->text().trimmed();
        int first = -1;
        for (int i = 0; i < list_->count(); ++i) {
            auto* item = list_->item(i);
            item->setHidden(!item->text().contains(text, Qt::CaseInsensitive));
            if (first < 0 && !item->isHidden()) {
                first = i;
            }
        }
        list_->setCurrentRow(first);
        apply_->setEnabled(mode_ == PickerMode::Configure || first >= 0);
        apply_->setDefault(true);
    }

    PickerMode mode_;
    InspectionTarget target_;
    QLineEdit* filter_;
    QComboBox* scope_;
    QListWidget* list_;
    QPushButton* apply_;
};

}  // namespace

void RefactorIntegration::pickInspection(bool configure) {
    QPointer<CodeEditor> editor = hooks_.currentEditor();
    const auto root = hooks_.projectRoot();
    const auto path = editor ? editor->filePath() : QString();
    if (configure && inspectionTarget(path) == InspectionTarget::Unsupported) {
        emit message(tr("Open a Python, requirements, pyproject.toml or reStructuredText file."));
        return;
    }
    const auto mode = configure ? PickerMode::Configure : PickerMode::Run;
    auto* dialog = new InspectionPicker(window_, mode, path, configure ? fileInspections(root, path) : QStringList{});
    connect(dialog, &QDialog::accepted, this, [this, dialog, configure, root, editor, path] {
        if (hooks_.projectRoot() != root || (dialog->currentFile() && (!editor || editor->filePath() != path))) {
            return;
        }
        InspectionRequest request;
        const auto codes = dialog->codes();
        if (configure) {
            saveFileInspections(root, path, codes);
        } else if (!codes.isEmpty()) {
            request.rule = codes.first();
        } else {
            return;
        }
        startInspection(std::move(request), dialog->currentFile() ? editor.data() : nullptr);
    });
    dialog->open();
}

void RefactorIntegration::startInspection(InspectionRequest request, CodeEditor* editor) {
    inspection_->stop();
    request.root = hooks_.projectRoot();
    request.python = hooks_.interpreter();
    if (editor) {
        if (editor->document()->characterCount() > kMaxDocumentCharacters) {
            emit message(tr("The current file is too large to inspect."));
            return;
        }
        request.document = InspectionDocument{editor->filePath(), editor->currentText()};
        if (request.root.isEmpty()) {
            request.root = QFileInfo(editor->filePath()).absolutePath();
        }
    } else {
        if (request.root.isEmpty()) {
            emit message(tr("Open a project first."));
            return;
        }
        request.excluded = hooks_.excludedFolders();
        request.files = hooks_.projectFiles();
    }
    if (!inspection_->start(request)) {
        emit message(tr("Choose a Python interpreter in Settings or install Ruff or Pyright for project inspection."));
        return;
    }
    if (editor) {
        // 檢查的是編輯器內容快照。再次編輯或關閉分頁時立刻取消，避免用過期的座標跳轉。
        // Discard the snapshot on edits or tab closure so old coordinates cannot be published.
        inspectionEdited_ = connect(editor->document(), &QTextDocument::contentsChange, this, &RefactorIntegration::cancelInspection);
        inspectionClosed_ = connect(editor, &QObject::destroyed, this, &RefactorIntegration::cancelInspection);
    }
    emit message(editor ? tr("Inspecting the current file…") : tr("Inspecting the project…"));
}

void RefactorIntegration::cancelInspection() {
    if (inspection_->isRunning()) {
        inspection_->stop();
        emit message(tr("Inspection cancelled"));
    }
}

}  // namespace je
