#include "ui/UsagePanel.h"

#include "core/FileIndex.h"
#include "core/Settings.h"
#include "syntax/DocumentMirror.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/PytestFixtureAssist.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QPointer>
#include <QSettings>

#include <memory>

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
    requestUsages(source, client, declarations_, scope_);
}

void UsagePanel::findReferences(CodeEditor* editor, EditorLsp* lsp) {
    // Code Vision 的計數範圍是伺服器的所有參照，不包含宣告。保留一般尋找使用處的個人設定。
    // Code Vision counts every reference except the declaration. Leave the user's normal Find Usages options intact.
    requestUsages(editor, lsp, false, UsageRequest::Scope::Everywhere);
}

void UsagePanel::requestUsages(CodeEditor* editor, EditorLsp* lsp, bool declarations, UsageRequest::Scope scope) {
    QPointer<CodeEditor> source(editor);
    QPointer<EditorLsp> client(lsp);
    if (!source || !client) {
        emit message(tr("The language server cannot find usages"));
        return;
    }
    const QString title = tr("Usages of %1").arg(source->wordAt(source->textCursor()));
    const auto revision = source->textRevision();
    const auto generation = ++generation_;
    search_.cancel();
    const auto current = [guard = QPointer<UsagePanel>(this), source, client, revision, generation,
                          session = client->sessionGeneration()] {
        return guard && source && client && guard->generation_ == generation && source->textRevision() == revision
               && client->sessionGeneration() == session;
    };
    if (const auto fixture = pytestFixtureAtCaret(source)) {
        requestFixtureUsages(*fixture, source, client, declarations, title, scope, current);
        return;
    }
    client->findUsages(declarations, [this, source, title, scope, current](const QJsonValue& result) {
        if (!current()) {
            return;
        }
        UsageRequest request;
        request.response = result;
        request.scope = scope;
        request.currentPath = source->filePath();
        load(title, std::move(request), current);
    });
}

// 兩邊各自完成：掃描先到就先顯示，伺服器的參照到了再合併；伺服器出錯時仍有掃描的結果
// Each side finishes on its own: the scan shows as soon as it is done and the server's references merge in when they
// arrive; a server error still leaves the scan's results.
void UsagePanel::requestFixtureUsages(const PytestFixture& fixture, CodeEditor* editor, EditorLsp* lsp, bool declarations,
                                      const QString& title, UsageRequest::Scope scope, const std::function<bool()>& current) {
    struct Merge {
        QList<LspLocation> parameters;
        QJsonValue references;
        bool scanned = false;
    };
    auto merge = std::make_shared<Merge>();
    const auto show = [this, merge, title, scope, path = editor->filePath(), current] {
        if (!current()) {
            return;
        }
        UsageRequest request;
        request.locations = merge->parameters;
        request.response = merge->references;
        request.scope = scope;
        request.currentPath = path;
        load(title, std::move(request), current);
    };
    if (lsp->supports(QStringLiteral("referencesProvider"))) {
        lsp->findUsages(declarations, [merge, show](const QJsonValue& result) {
            merge->references = result;
            if (merge->scanned) {
                show();
            }
        });
    }
    findPytestFixtureUsages(fixture, index_->root(), index_->files(), usageBuffers(editors_()), this,
                            [merge, show](const QList<LspLocation>& found) {
        merge->parameters = found;
        merge->scanned = true;
        show();
    });
}

void UsagePanel::display(const QString& title, const QList<LspLocation>& locations) {
    ++generation_;
    UsageRequest request;
    request.locations = locations;
    load(title, std::move(request));
}

void UsagePanel::load(const QString& title, UsageRequest request, std::function<bool()> current) {
    request.buffers = usageBuffers(editors_());
    request.project = index_->layout();
    search_.start(request, [this, title, current = std::move(current)](const UsageResults& result) {
        if (current && !current()) {
            return;
        }
        setLocations(result.truncated ? tr("%1 (limited preview)").arg(title) : title, result.items, index_->root());
        emit resultsReady();
    });
}

}  // namespace je
