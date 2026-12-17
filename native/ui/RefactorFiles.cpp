// RefactorIntegration 的安全刪除與檔案複製，以及專案樹的重構要求。
// Safe Delete, file copy and the project tree's refactoring requests of RefactorIntegration.

#include "ui/RefactorIntegration.h"

#include "core/FileIndex.h"
#include "core/TextSearch.h"
#include "syntax/PythonClassInfo.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QRegularExpression>
#include <QTextBlock>

namespace je {

namespace {

// 刪掉定義時一起帶走它後面的空行，最多兩行（PEP 8 的頂層間距）
// Deleting a definition also takes up to two blank lines after it (PEP 8's top-level spacing).
constexpr int kTrailingBlankLines = 2;

bool copyRecursively(const QString& source, const QString& target) {
    if (QFileInfo(source).isFile()) {
        return QFile::copy(source, target);
    }
    if (!QDir().mkpath(target)) {
        return false;
    }
    QDirIterator it(source, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    while (it.hasNext()) {
        const QString path = it.next();
        if (!copyRecursively(path, QDir(target).filePath(it.fileName()))) {
            return false;
        }
    }
    return true;
}

QList<LspLocation> hitsToLocations(const QList<SearchHit>& hits, const QString& root) {
    QList<LspLocation> locations;
    for (const SearchHit& hit : hits) {
        const LspPosition start{hit.line, hit.column};
        locations.append({QDir(root).filePath(hit.path), {start, {hit.line, hit.column + hit.length}}});
    }
    return locations;
}

}  // namespace

void RefactorIntegration::onProjectTreeRequest(const QString& kind, const QString& path) {
    if (kind == QStringLiteral("to_package") || kind == QStringLiteral("to_module")) {
        convertModule(path, kind == QStringLiteral("to_package"));
    } else if (kind == QStringLiteral("rename_module")) {
        renameModule(path);
    } else if (kind == QStringLiteral("move_module")) {
        moveModule(path);
    } else if (kind == QStringLiteral("safe_delete")) {
        safeDeleteFile(path);
    } else if (kind == QStringLiteral("copy")) {
        copyPath(path);
    }
}

void RefactorIntegration::convertModule(const QString& path, bool toPackage) {
    const QFileInfo item(path);
    const QString name = toPackage ? item.completeBaseName() : item.fileName();
    const QString folder = item.dir().absoluteFilePath(name);
    const QString module = folder + QStringLiteral(".py");
    const QString init = QDir(folder).filePath(QStringLiteral("__init__.py"));
    const QString source = toPackage ? module : init;
    const QString target = toPackage ? init : module;
    static const QRegularExpression identifier(QStringLiteral(R"(^[_\p{L}][_\p{L}\p{N}]*$)"));
    if (!identifier.match(name).hasMatch() || name == QStringLiteral("__init__") || item.isSymLink() || item.isJunction()
        || item.absoluteFilePath() != (toPackage ? module : folder) || !QFileInfo(source).isFile() || QFileInfo(source).isSymLink()) {
        emit message(tr("Choose a regular Python module or package."));
        return;
    }
    const CodeEditor* editor = hooks_.editorForPath(source);
    if ((editor && editor->document()->isModified()) || hooks_.editorForPath(target) || QFileInfo::exists(toPackage ? folder : module)) {
        emit message(tr("Save the source and ensure the destination is neither open nor occupied."));
        return;
    }
    const QDir::Filters entries = QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot;
    if (!toPackage && QDir(folder).entryList(entries) != QStringList{QStringLiteral("__init__.py")}) {
        emit message(tr("Only packages containing just __init__.py can become modules."));
        return;
    }
    // 轉換會改變相對匯入的基準，保留原始位元組，遇到相對匯入就停止。
    // Moving changes the base for relative imports. Keep bytes intact and decline these files.
    QFile file(source);
    static const QRegularExpression relative(QStringLiteral(R"(\bfrom(?:\s|\\\r?\n)*\.)"));
    if (!file.open(QIODevice::ReadOnly) || relative.match(QString::fromLatin1(file.readAll())).hasMatch() || file.error() != QFile::NoError) {
        emit message(tr("Check file access and use absolute imports before converting."));
        return;
    }
    file.close();
    if (toPackage && !QDir().mkdir(folder)) {
        emit message(tr("Could not create %1.").arg(folder));
        return;
    }
    if (!QFile::rename(source, target)) {
        if (toPackage) {
            QDir().rmdir(folder);
        }
        emit message(tr("Could not move %1 to %2.").arg(source, target));
        return;
    }
    if (!toPackage && !QDir().rmdir(folder)) {
        if (QFile::rename(target, source)) {
            emit message(tr("Could not remove the package directory. Conversion rolled back."));
            return;
        }
        hooks_.pathRenamed(source, target);
        emit message(tr("Moved the file to %1 but could not remove %2.").arg(target, folder));
        return;
    }
    hooks_.pathRenamed(source, target);
    emit message(tr("Moved %1 to %2.").arg(source, target));
}

void RefactorIntegration::safeDelete() {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = editor != nullptr ? hooks_.lspFor(editor) : nullptr;
    if (editor == nullptr || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Safe Delete works on Python definitions"));
        return;
    }
    const QTextCursor cursor = editor->textCursor();
    const int line = cursor.blockNumber();
    const int column = cursor.positionInBlock();
    const std::optional<DefinitionSpan> span = pythonDefinitionAt(editor->currentText(), line, column);
    if (!span) {
        emit message(tr("Put the caret on the name of a function, class or variable"));
        return;
    }
    const QPointer<CodeEditor> guard(editor);
    const auto decide = [this, guard, line, column, name = span->name](const QList<LspLocation>& usages) {
        if (guard == nullptr) {
            return;
        }
        if (!usages.isEmpty()) {
            hooks_.showUsages(tr("Usages of %1").arg(name), usages);
            const auto answer = QMessageBox::question(
                window_, tr("Safe Delete"), tr("%1 has %n usage(s), listed in the Usages panel.\nDelete it anyway?", nullptr,
                                               static_cast<int>(usages.size())).arg(name));
            if (answer != QMessageBox::Yes) {
                return;
            }
        }
        deleteDefinition(guard, line, column);
    };
    // 沒有語言伺服器時無法確認用法：直接問 / Without a language server usages cannot be checked: ask directly.
    if (lsp == nullptr || !lsp->requestReferences(cursor.position(), decide)) {
        if (QMessageBox::question(window_, tr("Safe Delete"),
                                  tr("Usages of %1 cannot be checked without a language server. Delete it?").arg(span->name))
            == QMessageBox::Yes) {
            deleteDefinition(editor, line, column);
        }
    }
}

void RefactorIntegration::deleteDefinition(CodeEditor* editor, int line, int column) {
    // 重新找一次：等待用法時文件可能改過 / Look it up again: the document may have changed while usages were found.
    const std::optional<DefinitionSpan> span = pythonDefinitionAt(editor->currentText(), line, column);
    if (!span) {
        return;
    }
    QTextDocument* document = editor->document();
    int last = span->lastLine;
    for (int extra = 0; extra < kTrailingBlankLines; ++extra) {
        const QTextBlock next = document->findBlockByNumber(last + 1);
        if (!next.isValid() || !next.text().trimmed().isEmpty()) {
            break;
        }
        ++last;
    }
    const QTextBlock first = document->findBlockByNumber(span->firstLine);
    const QTextBlock end = document->findBlockByNumber(last + 1);
    QTextCursor cursor(document);
    cursor.setPosition(first.position());
    cursor.setPosition(end.isValid() ? end.position() : document->characterCount() - 1, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    emit message(tr("Deleted %1").arg(span->name));
}

void RefactorIntegration::safeDeleteFile(const QString& path) {
    FileIndex* index = hooks_.fileIndex;
    if (!index || !index->isReady() || index->root() != hooks_.projectRoot() || index->files().size() >= FileIndex::kFileLimit) {
        emit message(tr("Safe Delete requires a complete file index"));
        return;
    }
    const QFileInfo info(path);
    const QString module = info.isDir() ? info.fileName() : info.completeBaseName();
    const QString root = hooks_.projectRoot();
    // 找 import 這個模組的地方；用背景執行緒的全專案搜尋 / Look for imports of the module with the background project search.
    const QRegularExpression pattern(QStringLiteral(R"re(\b(?:import|from)\s+[\w.]*\b%1\b)re")
                                         .arg(QRegularExpression::escape(module)));
    auto* search = new ProjectSearch(this);
    search->setTaskTitle(tr("Safe Delete"));
    connect(search, &ProjectSearch::cancelled, search, &QObject::deleteLater);
    connect(index, &FileIndex::rebuilding, search, [search] {
        search->cancel();
        search->deleteLater();
    });
    const auto current = [this, index = QPointer<FileIndex>(index), generation = index->generation(), root] {
        return index && hooks_.projectRoot() == root && index->generation() == generation && index->isReady();
    };
    connect(search, &ProjectSearch::finished, this, [this, search, path, root, info, current](const QList<SearchHit>& hits) {
        search->deleteLater();
        if (!current()) {
            return;
        }
        if (!hits.isEmpty()) {
            hooks_.showUsages(tr("Imports of %1").arg(info.fileName()), hitsToLocations(hits, root));
        }
        const QString question = hits.isEmpty()
                                     ? tr("No imports of %1 found in indexed files. Move it to the Recycle Bin?").arg(info.fileName())
                                     : tr("%1 is imported in %n place(s), listed in the Usages panel.\nDelete it anyway?",
                                          nullptr, static_cast<int>(hits.size())).arg(info.fileName());
        auto* dialog = new QMessageBox(QMessageBox::Question, tr("Safe Delete"), question,
                                       QMessageBox::Yes | QMessageBox::No, window_);
        dialog->setDefaultButton(QMessageBox::No);
        dialog->setTextFormat(Qt::PlainText);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(hooks_.fileIndex, &FileIndex::rebuilding, dialog, &QDialog::reject);
        connect(dialog, &QMessageBox::finished, this, [this, current, path, info](int answer) {
            if (answer == QMessageBox::Yes && current() && QFile::moveToTrash(path)) {
                hooks_.pathDeleted(info.absoluteFilePath());
            }
        });
        dialog->open();
    });
    search->start(root, index->files(), pattern);
}

void RefactorIntegration::copyPath(const QString& path) {
    const QFileInfo info(path);
    const QString suggestion = info.isDir() ? info.fileName() + QStringLiteral("_copy")
                                            : info.completeBaseName() + QStringLiteral("_copy.") + info.suffix();
    bool accepted = false;
    const QString name = QInputDialog::getText(window_, tr("Copy"), tr("New name (may include sub-folders):"),
                                               QLineEdit::Normal, suggestion, &accepted)
                             .trimmed();
    if (!accepted || name.isEmpty()) {
        return;
    }
    const QString target = info.dir().filePath(name);
    if (QFileInfo::exists(target)) {
        QMessageBox::warning(window_, tr("Copy"), tr("%1 already exists.").arg(name));
        return;
    }
    QDir().mkpath(QFileInfo(target).absolutePath());
    if (!copyRecursively(path, target)) {
        QMessageBox::warning(window_, tr("Copy"), tr("Could not copy %1.").arg(info.fileName()));
        return;
    }
    if (QFileInfo(target).isFile()) {
        hooks_.openFile(target);
    }
    emit message(tr("Copied to %1").arg(QDir::toNativeSeparators(target)));
}

}  // namespace je
