#include "ui/UsagePanel.h"

#include "core/FileIndex.h"
#include "core/Settings.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPointer>
#include <QSettings>

namespace je {

QHash<QString, QString> usageBuffers(const QList<CodeEditor*>& editors) {
    QHash<QString, QString> buffers;
    for (CodeEditor* editor : editors) {
        if (editor && editor->mirror() && !editor->isLoading() && !editor->filePath().isEmpty()) {
            buffers.insert(pathKey(editor->filePath()), editor->isPaged() ? QString() : editor->mirror()->text());
        }
    }
    return buffers;
}

UsagePanel::UsagePanel(FileIndex* index, std::function<QList<CodeEditor*>()> editors, QWidget* parent)
    : LocationsPanel(parent), index_(index), editors_(std::move(editors)), search_(this) {
    enableUsageTools();
    auto settings = openSettings();
    declarations_ = settings->value("usages/includeDeclaration", true).toBool();
    const int scope = settings->value("usages/scope", 0).toInt();
    if (scope >= 0 && scope <= static_cast<int>(UsageRequest::Scope::CurrentFile)) {
        scope_ = static_cast<UsageRequest::Scope>(scope);
    }
    connect(index_, &FileIndex::projectChanged, this, [this] {
        ++generation_;
        search_.cancel();
        clear();
    });
}

bool UsagePanel::configureSearch() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Find Usages Settings…"));
    auto* form = new QFormLayout(&dialog);
    auto* scope = new QComboBox(&dialog);
    scope->addItems({tr("Everywhere"), tr("Project files"), tr("Open files"), tr("Current file")});
    scope->setCurrentIndex(static_cast<int>(scope_));
    form->addRow(tr("Scope"), scope);
    auto* declarations = new QCheckBox(tr("Include declaration"), &dialog);
    declarations->setChecked(declarations_);
    form->addRow(declarations);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    declarations_ = declarations->isChecked();
    scope_ = static_cast<UsageRequest::Scope>(scope->currentIndex());
    auto settings = openSettings();
    settings->setValue("usages/includeDeclaration", declarations_);
    settings->setValue("usages/scope", scope->currentIndex());
    return true;
}

void UsagePanel::find(CodeEditor* editor, EditorLsp* lsp, bool configure) {
    QPointer<CodeEditor> source(editor);
    QPointer<EditorLsp> client(lsp);
    if (configure && !configureSearch()) {
        return;
    }
    if (!source || !client) {
        emit message(tr("The language server cannot find usages"));
        return;
    }
    const QString title = tr("Usages of %1").arg(source->wordAt(source->textCursor()));
    const auto revision = source->document()->revision();
    const auto generation = ++generation_;
    search_.cancel();
    client->findUsages(declarations_, [this, guard = QPointer<UsagePanel>(this), source, revision, title, generation](const QJsonValue& result) {
        if (!guard || !source || generation != generation_ || source->document()->revision() != revision) {
            return;
        }
        UsageRequest request;
        request.response = result;
        request.scope = scope_;
        request.currentPath = source->filePath();
        load(title, std::move(request));
    });
}

void UsagePanel::display(const QString& title, const QList<LspLocation>& locations) {
    ++generation_;
    UsageRequest request;
    request.locations = locations;
    load(title, std::move(request));
}

void UsagePanel::load(const QString& title, UsageRequest request) {
    request.buffers = usageBuffers(editors_());
    request.root = index_->root();
    search_.start(request, [this, title](const UsageResults& result) {
        setLocations(result.truncated ? tr("%1 (limited preview)").arg(title) : title, result.items, index_->root());
        emit resultsReady();
    });
}

}  // namespace je
