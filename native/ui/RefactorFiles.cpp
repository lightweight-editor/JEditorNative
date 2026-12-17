// RefactorIntegration 的安全刪除與檔案複製，以及專案樹的重構要求。
// Safe Delete, file copy and the project tree's refactoring requests of RefactorIntegration.

#include "ui/RefactorIntegration.h"

#include "core/FileIndex.h"
#include "core/RefactorItems.h"
#include "core/TextSearch.h"
#include "syntax/PythonClassInfo.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/RefactorTask.h"

#include <QDir>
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

constexpr int kMaxDocumentCharacters = 1024 * 1024;
constexpr int kMaxDeleteCharacters = 128 * 1024;
constexpr int kMaxDeleteLines = 4000;

QMessageBox* deleteQuestion(QWidget* parent, const QString& prompt) {
    auto* dialog = new QMessageBox(QMessageBox::Question, QObject::tr("Safe Delete"), prompt,
                                  QMessageBox::Yes | QMessageBox::No, parent);
    dialog->setDefaultButton(QMessageBox::No);
    dialog->setTextFormat(Qt::PlainText);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    return dialog;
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
    const QString source = toPackage ? path : QDir(path).filePath(QStringLiteral("__init__.py"));
    const QString root = hooks_.projectRoot ? hooks_.projectRoot() : item.absolutePath();
    const QString kind = toPackage ? QStringLiteral("to_package") : QStringLiteral("to_module");
    const auto title = toPackage ? tr("Convert Module to Package") : tr("Convert Package to Module");
    dispatch(capture({kind, root, source}, title, false));
}

void RefactorIntegration::safeDelete() {
    auto* editor = hooks_.currentEditor();
    if (!editor || editor->languageId() != QStringLiteral("python") || editor->isReadOnly()) {
        emit message(tr("Safe Delete works on Python definitions"));
        return;
    }
    const auto cursor = editor->textCursor();
    const auto snapshot = editor->currentText();
    const auto work = [snapshot, line = cursor.blockNumber(), column = cursor.positionInBlock()](const std::atomic_bool& stop) {
        if (stop.load() || snapshot.size() > kMaxDocumentCharacters) {
            return std::optional<DefinitionSpan>{};
        }
        return pythonDefinitionAt(snapshot, line, column);
    };
    const auto finish = [this, editor, position = cursor.position()](const std::optional<DefinitionSpan>& span, bool cancelled) {
        if (cancelled) {
            return;
        }
        if (!span) {
            emit message(tr("Put the caret on the name of a function, class or variable"));
            return;
        }
        confirmDefinition(editor, position, *span);
    };
    refactorTask(this, hooks_.fileIndex, tr("Safe Delete"), work, finish).observe(editor);
}

void RefactorIntegration::confirmDefinition(CodeEditor* editor, int position, const DefinitionSpan& span) {
    const QPointer<CodeEditor> guard(editor);
    const auto current = [owner = QPointer(this), guard, path = editor->filePath(), revision = editor->textRevision(),
                          root = hooks_.projectRoot()] {
        return owner && guard && owner->hooks_.projectRoot() == root && !guard->isReadOnly() && !guard->isSaving()
               && guard->filePath() == path && guard->textRevision() == revision;
    };
    const auto confirm = [this, guard, span, current](const QList<LspLocation>& usages) {
        if (!current()) {
            return;
        }
        if (!usages.isEmpty()) {
            hooks_.showUsages(tr("Usages of %1").arg(span.name), usages);
        }
        // 伺服器未支援或查詢失敗也可能回傳空清單，刪除前仍需確認。
        // An empty result may mean an unsupported or failed request. Still confirm the deletion.
        const QString prompt = usages.isEmpty() ? tr("No usages reported for %1. Delete the definition?").arg(span.name)
            : tr("%1 has %n usage(s), listed in the Usages panel.\nDelete it anyway?", nullptr, static_cast<int>(usages.size()))
                  .arg(span.name);
        auto* dialog = deleteQuestion(window_, prompt);
        connect(dialog, &QMessageBox::finished, this, [this, current, span, guard](int answer) {
            if (answer == QMessageBox::Yes && current()) {
                deleteDefinition(guard, span);
            }
        });
        dialog->open();
    };
    auto* lsp = hooks_.lspFor ? hooks_.lspFor(editor) : nullptr;
    if (!lsp || !lsp->requestReferences(position, confirm)) {
        confirm({});
    }
}

void RefactorIntegration::deleteDefinition(CodeEditor* editor, const DefinitionSpan& span) {
    QTextDocument* document = editor->document();
    int last = span.lastLine;
    for (int extra = 0; extra < kTrailingBlankLines; ++extra) {
        const QTextBlock next = document->findBlockByNumber(last + 1);
        if (!next.isValid() || !next.text().trimmed().isEmpty()) {
            break;
        }
        ++last;
    }
    const QTextBlock first = document->findBlockByNumber(span.firstLine);
    const QTextBlock end = document->findBlockByNumber(last + 1);
    const auto finish = end.isValid() ? end.position() : document->characterCount() - 1;
    if (!first.isValid() || last - span.firstLine > kMaxDeleteLines || finish - first.position() > kMaxDeleteCharacters) {
        emit message(tr("This definition is too large to delete in one edit."));
        return;
    }
    QTextCursor cursor(document);
    cursor.setPosition(first.position());
    cursor.setPosition(finish, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
    emit message(tr("Deleted %1").arg(span.name));
}

void RefactorIntegration::safeDeleteFile(const QString& path) {
    auto* index = hooks_.fileIndex;
    if (!index || !index->isReady() || index->root() != hooks_.projectRoot() || index->files().size() >= FileIndex::kFileLimit) {
        emit message(tr("Safe Delete requires a complete file index"));
        return;
    }
    const auto inspect = [root = index->root(), path](const std::atomic_bool& cancel) {
        return inspectRefactorItem(root, path, cancel);
    };
    const auto finish = [this](const std::optional<RefactorItem>& item, bool cancelled) {
        if (!cancelled && item && hooks_.projectRoot() == item->root) {
            searchImports(*item);
        } else if (!cancelled) {
            emit message(tr("Could not verify the selected file or folder."));
        }
    };
    const auto task = refactorTask(this, index, tr("Safe Delete"), inspect, finish);
    connect(index, &FileIndex::rebuilding, task.watcher, task.stop);
}

void RefactorIntegration::searchImports(const RefactorItem& item) {
    FileIndex* index = hooks_.fileIndex;
    const QFileInfo info(item.path);
    const QString module = item.directory ? info.fileName() : info.completeBaseName();
    const QRegularExpression pattern(QStringLiteral(R"re(\b(?:import|from)\s+[\w.]*\b%1\b)re")
                                         .arg(QRegularExpression::escape(module)));
    auto* search = new ProjectSearch(this);
    search->setTaskTitle(tr("Safe Delete"));
    connect(search, &ProjectSearch::cancelled, search, &QObject::deleteLater);
    connect(index, &FileIndex::rebuilding, search, [search] {
        search->cancel();
        search->deleteLater();
    });
    const auto current = [this, index = QPointer<FileIndex>(index), generation = index->generation(), root = item.root] {
        return index && hooks_.projectRoot() == root && index->generation() == generation && index->isReady();
    };
    connect(search, &ProjectSearch::finished, this, [this, search, item, info, current](const QList<SearchHit>& hits) {
        search->deleteLater();
        if (!current()) {
            return;
        }
        if (!hits.isEmpty()) {
            hooks_.showUsages(tr("Imports of %1").arg(info.fileName()), hitsToLocations(hits, item.root));
        }
        const QString question = hits.isEmpty()
                                     ? tr("No imports of %1 found in indexed files. Move it to the Recycle Bin?").arg(info.fileName())
                                     : tr("%1 is imported in %n place(s), listed in the Usages panel.\nDelete it anyway?",
                                          nullptr, static_cast<int>(hits.size())).arg(info.fileName());
        auto* dialog = deleteQuestion(window_, question);
        connect(hooks_.fileIndex, &FileIndex::rebuilding, dialog, &QDialog::reject);
        connect(dialog, &QMessageBox::finished, this, [this, current, item](int answer) {
            if (answer == QMessageBox::Yes && current()) {
                trashItem(item);
            }
        });
        dialog->open();
    });
    search->start(item.root, index->files(), pattern);
}

void RefactorIntegration::trashItem(const RefactorItem& item) {
    auto open = hooks_.editors ? hooks_.editors() : QList<CodeEditor*>{};
    if (hooks_.editorForPath) {
        if (auto* editor = hooks_.editorForPath(item.path)) {
            open.append(editor);
        }
    }
    const auto affected = [key = pathKey(item.path)](const QString& path) {
        return pathKey(path) == key || pathKey(path).startsWith(key + u'/');
    };
    open.removeIf([&](auto* editor) { return !affected(editor->filePath()); });
    for (auto* editor : std::as_const(open)) {
        if (editor->isSaving() || editor->isLoading() || editor->document()->isModified()) {
            emit message(tr("Save changes before deleting this file or folder."));
            return;
        }
    }
    const auto work = [item](const std::atomic_bool& cancel) { return trashRefactorItem(item, cancel); };
    const auto finish = [this, item](bool removed, bool cancelled) {
        if (removed && hooks_.projectRoot() == item.root) {
            hooks_.pathDeleted(item.path);
        } else if (!cancelled) {
            emit message(tr("Could not move %1 to the Recycle Bin. Check for changes.").arg(item.path));
        }
    };
    const auto task = refactorTask(this, hooks_.fileIndex, tr("Safe Delete"), work, finish);
    connect(hooks_.fileIndex, &FileIndex::rebuilding, task.watcher, task.stop);
    connect(this, &RefactorIntegration::fileOpening, task.watcher, [affected, stop = task.stop](const QString& path) {
        if (affected(path)) {
            stop();
        }
    });
    for (auto* editor : std::as_const(open)) {
        task.observe(editor);
    }
}

void RefactorIntegration::copyPath(const QString& path) {
    const QFileInfo info(path);
    const QString suffix = info.suffix().isEmpty() ? QString() : u'.' + info.suffix();
    auto* dialog = new QInputDialog(window_);
    dialog->setWindowTitle(tr("Copy"));
    dialog->setLabelText(tr("New name (may include sub-folders):"));
    dialog->setTextValue(info.completeBaseName() + QStringLiteral("_copy") + suffix);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, dialog, info, root = hooks_.projectRoot()] {
        const QString name = QDir::fromNativeSeparators(dialog->textValue().trimmed());
        if (name.isEmpty() || hooks_.projectRoot() != root) {
            return;
        }
        const QString target = info.dir().filePath(name);
        if (!QDir::isRelativePath(name) || (hooks_.editorForPath && hooks_.editorForPath(target))) {
            emit message(tr("Choose a new name inside the project."));
            return;
        }
        const auto work = [root, source = info.absoluteFilePath(), target](const std::atomic_bool& cancel) {
            const bool copied = copyRefactorItem(root, source, target, cancel);
            return std::pair(copied, copied && QFileInfo(target).isFile());
        };
        const auto finish = [this, root, target](const std::pair<bool, bool>& result, bool cancelled) {
            if (cancelled || root != hooks_.projectRoot()) {
                return;
            }
            if (!result.first) {
                emit message(tr("Could not copy to %1. Check the name, destination and file access.").arg(target));
                return;
            }
            if (result.second && hooks_.openFile) {
                hooks_.openFile(target);
            }
            emit message(tr("Copied to %1").arg(QDir::toNativeSeparators(target)));
        };
        const auto task = refactorTask(this, hooks_.fileIndex, tr("Copy"), work, finish);
        connect(this, &RefactorIntegration::fileOpening, task.watcher, [target, stop = task.stop](const QString& opening) {
            if (pathKey(opening) == pathKey(target) || pathKey(opening).startsWith(pathKey(target) + u'/')) {
                stop();
            }
        });
    });
    dialog->open();
}

}  // namespace je
