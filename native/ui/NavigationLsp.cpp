// NavigationActions 裡要靠語言伺服器（或語法樹索引）的部分：Go to Class／Symbol／Implementation／
// Type Declaration／Super Method／Test、階層、使用處、型別資訊與快速定義。
// The parts of NavigationActions that rely on the language server (or the syntax-tree index): Go to
// Class / Symbol / Implementation / Type Declaration / Super Method / Test, hierarchies, usages, type
// information and quick definition.

#include "ui/NavigationActions.h"

#include "core/EditorNavigation.h"
#include "core/FileIndex.h"
#include "core/LspNavigation.h"
#include "core/NavigationPreview.h"
#include "core/PathReference.h"
#include "syntax/SyntaxNavigation.h"
#include "syntax/SyntaxOutline.h"
#include "syntax/SyntaxTree.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"
#include "ui/HierarchyPanel.h"
#include "ui/QuickOpenDialog.h"
#include "ui/UsagePanel.h"

#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QtConcurrentRun>
#include <QMainWindow>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPointer>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStatusBar>
#include <QTextBlock>
#include <QToolTip>
#include <QVBoxLayout>

#include <algorithm>

namespace je {

namespace {

constexpr int kStatusMessageMs = 5000;
struct DefinitionPreview {
    LspLocation location;
    QString text;
};

DefinitionPreview resolveDefinition(const QJsonValue& result, const QHash<QString, QString>& buffers) {
    const auto locations = parseLocations(result);
    if (locations.isEmpty()) {
        return {};
    }
    const auto& location = locations.first();
    const auto text = navigationText(location.path, buffers);
    return {location, definitionExcerpt(text, location.range.start.line)};
}

QVariant locationData(const QString& path, const LspPosition& position) {
    return QVariantList{path, position.line, position.character};
}

HierarchyNode toNode(const HierarchyItem& item) {
    return {item.name, item.detail, item.path, item.position.line, item.position.character, item.raw};
}

QuickSource symbolSource(const QList<ProjectSymbol>& symbols, const QString& root, bool classesOnly) {
    const auto key = [symbols, classesOnly](int i, bool) -> std::optional<QString> {
        const auto& symbol = symbols.at(i);
        if (classesOnly && !isClassLikeKind(symbol.kind)) {
            return std::nullopt;
        }
        return symbol.name;
    };
    const auto item = [symbols, root](int i) -> QuickItem {
        const auto& symbol = symbols.at(i);
        const QString where = pathFromRoot(root, symbol.path);
        return {symbol.name, symbol.container.isEmpty() ? where : symbol.container + QStringLiteral("  ") + where,
                locationData(symbol.path, {symbol.line, symbol.column})};
    };
    return {static_cast<int>(symbols.size()), false, key, item};
}

}  // namespace

void NavigationActions::goToSymbol(bool classesOnly) {
    auto* dialog = new QuickOpenDialog(window_, classesOnly ? tr("Go to class") : tr("Go to symbol"));
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList location = value.toList();
        if (location.size() == 3) {
            hooks_.recordPlace();
            hooks_.openLocation(location[0].toString(), {location[1].toInt(), location[2].toInt()});
        }
    });
    const auto local = [this, dialog, classesOnly] {
        FileIndex* index = hooks_.fileIndex();
        if (index && index->isReady() && symbols_->ensure(index->root(), index->files())) {
            dialog->setSource(symbolSource(symbols_->symbols(), index->root(), classesOnly));
        } else if (index && (index->isReady() || index->isIndexing())) {
            dialog->setItems({{tr("Indexing symbols…"), {}, {}}});
        } else {
            dialog->setItems({{tr("No files indexed. Use Force Refresh to rebuild the index."), {}, {}}});
        }
    };
    if (FileIndex* index = hooks_.fileIndex()) {
        connect(index, &FileIndex::ready, dialog, local);
        connect(index, &FileIndex::rebuilding, dialog, &QDialog::reject);
        connect(index, &FileIndex::cancelled, dialog, &QDialog::reject);
    }
    connect(symbols_, &SymbolIndex::ready, dialog, local);
    connect(symbols_, &SymbolIndex::cancelled, dialog, &QDialog::reject);
    connect(dialog, &QuickOpenDialog::queryChanged, this,
            [this, dialog, classesOnly](const QString& query) { fillSymbols(dialog, classesOnly, query); });
    local();
    dialog->popup();
}

void NavigationActions::fillSymbols(QuickOpenDialog* dialog, bool classesOnly, const QString& query) {
    EditorLsp* lsp = currentLsp();
    if (lsp == nullptr || query.isEmpty()) {
        return;
    }
    const QPointer<QuickOpenDialog> target = dialog;
    const auto revision = dialog->queryRevision();
    const auto receive = [target, revision, root = hooks_.projectRoot(), classesOnly](const QJsonValue& result) {
        if (!target || target->queryRevision() != revision || !result.isArray()) {
            return;
        }
        auto* watcher = new QFutureWatcher<QList<ProjectSymbol>>(target);
        connect(watcher, &QFutureWatcherBase::finished, target, [watcher, target, revision, root, classesOnly] {
            watcher->deleteLater();
            if (target && target->queryRevision() == revision && !watcher->result().isEmpty()) {
                target->setQuerySource(revision, symbolSource(watcher->result(), root, classesOnly));
            }
        });
        watcher->setFuture(QtConcurrent::run([result] {
            QList<ProjectSymbol> entries;
            for (const auto& symbol : parseWorkspaceSymbols(result)) {
                entries.append({symbol.name, symbol.container, symbol.kind, symbol.path,
                                symbol.position.line, symbol.position.character});
            }
            return entries;
        }));
    };
    lsp->sendRequest("workspace/symbol", QJsonObject{{"query", query}}, "workspaceSymbolProvider", receive);
}

void NavigationActions::goToLocations(const QString& method, const QString& provider, const QString& missing) {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr) {
        return;
    }
    const auto handler = [this, missing](const QJsonValue& result) {
        const QList<LspLocation> locations = parseLocations(result);
        if (locations.isEmpty()) {
            window_->statusBar()->showMessage(missing, kStatusMessageMs);
            return;
        }
        hooks_.recordPlace();
        if (locations.size() == 1) {
            hooks_.openLocation(locations.first().path, locations.first().range.start);
            return;
        }
        auto* dialog = new QuickOpenDialog(window_, tr("Choose a location"));
        QList<QuickItem> items;
        for (const LspLocation& location : locations) {
            items.append({QFileInfo(location.path).fileName() + u':' + QString::number(location.range.start.line + 1),
                          pathFromRoot(hooks_.projectRoot(), location.path), locationData(location.path, location.range.start)});
        }
        dialog->setKeepOrder(true);
        dialog->setItems(std::move(items));
        connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
            const QVariantList location = value.toList();
            hooks_.openLocation(location.value(0).toString(), {location.value(1).toInt(), location.value(2).toInt()});
        });
        dialog->popup();
    };
    if (lsp == nullptr || !lsp->sendRequest(method, lsp->textPositionParams(editor->textCursor().position()), provider, handler)) {
        window_->statusBar()->showMessage(tr("The language server does not support this"), kStatusMessageMs);
    }
}

void NavigationActions::goToSuperMethod() {
    // 找出游標所在的方法與它的類別，取類別標頭裡每個父類別的定義，再在那裡找同名方法
    // Find the method at the caret and its class, take the definition of each base named in the class
    // header, and look for a method of the same name there.
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr || editor->syntaxTree() == nullptr || lsp == nullptr) {
        return;
    }
    const int line = editor->textCursor().blockNumber();
    const QList<SymbolEntry> symbols = syntaxSymbols(editor->syntaxTree()->tree(), editor->currentText());
    const SymbolEntry* method = nullptr;
    const SymbolEntry* owner = nullptr;
    for (const SymbolEntry& symbol : symbols) {
        if (symbol.position.line > line) {
            break;
        }
        if (isClassLikeKind(symbol.kind)) {
            owner = &symbol;
        } else if (owner != nullptr && symbol.depth == owner->depth + 1) {
            method = &symbol;
        }
    }
    if (method == nullptr || owner == nullptr) {
        window_->statusBar()->showMessage(tr("The caret is not inside a method"), kStatusMessageMs);
        return;
    }
    const QString header = editor->document()->findBlockByNumber(owner->position.line).text();
    const qsizetype open = header.indexOf(u'(');
    if (open < 0) {
        window_->statusBar()->showMessage(tr("%1 has no base classes").arg(owner->name), kStatusMessageMs);
        return;
    }
    const int basePosition = editor->positionAt({owner->position.line, static_cast<int>(open) + 1});
    const QString name = method->name;
    const auto current = navigationGuard(editor);
    const auto receive = [this, current, name](const QJsonValue& result) {
        if (!current()) {
            return;
        }
        auto* watcher = new QFutureWatcher<LspLocation>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, current] {
            watcher->deleteLater();
            if (!current()) {
                return;
            }
            const auto location = watcher->result();
            if (location.path.isEmpty()) {
                window_->statusBar()->showMessage(tr("No super method found"), kStatusMessageMs);
                return;
            }
            hooks_.recordPlace();
            hooks_.openLocation(location.path, location.range.start);
        });
        watcher->setFuture(QtConcurrent::run([result, name, buffers = usageBuffers(hooks_.editors())]() -> LspLocation {
            for (const auto& base : parseLocations(result)) {
                const auto source = navigationText(base.path, buffers);
                const auto symbols = scanPythonSymbols(source, base.path);
                QString baseName;
                for (const auto& candidate : symbols) {
                    if (candidate.line == base.range.start.line && isClassLikeKind(candidate.kind)) {
                        baseName = candidate.container.isEmpty() ? candidate.name : candidate.container + u'.' + candidate.name;
                    } else if (!baseName.isEmpty() && candidate.container == baseName && candidate.name == name) {
                        return {base.path, {{candidate.line, candidate.column}, {candidate.line, candidate.column}}};
                    }
                }
            }
            return {};
        }));
    };
    if (!lsp->sendRequest("textDocument/definition", lsp->textPositionParams(basePosition), "definitionProvider", receive)) {
        window_->statusBar()->showMessage(tr("No super method found"), kStatusMessageMs);
    }
}

void NavigationActions::goToTest() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->filePath().isEmpty()) {
        return;
    }
    const QString path = editor->filePath();
    const bool isTest = isTestFile(path);
    const QStringList candidates = isTest ? subjectFileCandidates(hooks_.projectRoot(), path)
                                          : testFileCandidates(hooks_.projectRoot(), path);
    for (const QString& candidate : candidates) {
        if (QFileInfo(candidate).isFile()) {
            hooks_.recordPlace();
            hooks_.openFile(candidate);
            return;
        }
    }
    if (isTest || candidates.isEmpty()) {
        window_->statusBar()->showMessage(tr("No tested file found"), kStatusMessageMs);
        return;
    }
    // 像 PyCharm 的 Create Test：沒有測試檔就建一個 / Like PyCharm's Create Test: make one when none exists.
    const QString target = candidates.value(1, candidates.first());
    if (QMessageBox::question(window_, tr("Go to Test"), tr("No test found. Create %1?").arg(QDir::toNativeSeparators(target)))
        != QMessageBox::Yes) {
        return;
    }
    QDir().mkpath(QFileInfo(target).absolutePath());
    QSaveFile file(target);
    const QByteArray content = QStringLiteral("import pytest\n\n\ndef test_%1():\n    assert True\n")
                                   .arg(QFileInfo(path).completeBaseName()).toUtf8();
    if (file.open(QIODevice::WriteOnly) && file.write(content) == content.size() && file.commit()) {
        hooks_.openFile(target);
    }
}

void NavigationActions::showHierarchy(bool calls) {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr) {
        return;
    }
    const QString provider = calls ? QStringLiteral("callHierarchyProvider") : QStringLiteral("typeHierarchyProvider");
    const QString prepare = calls ? QStringLiteral("textDocument/prepareCallHierarchy") : QStringLiteral("textDocument/prepareTypeHierarchy");
    const QPointer<EditorLsp> guard = lsp;
    const auto fetch = [guard, calls](const QJsonObject& item, bool reverse, std::function<void(QList<HierarchyNode>)> deliver) {
        const QString method = calls ? (reverse ? QStringLiteral("callHierarchy/outgoingCalls") : QStringLiteral("callHierarchy/incomingCalls"))
                                     : (reverse ? QStringLiteral("typeHierarchy/subtypes") : QStringLiteral("typeHierarchy/supertypes"));
        if (guard == nullptr) {
            return;
        }
        guard->sendRequest(method, QJsonObject{{"item", item}}, QString(), [deliver, calls, reverse](const QJsonValue& result) {
            const QList<HierarchyItem> items = calls ? parseHierarchyCalls(result, !reverse) : parseHierarchyItems(result);
            QList<HierarchyNode> nodes;
            for (const HierarchyItem& item : items) {
                nodes.append(toNode(item));
            }
            deliver(nodes);
        });
    };
    const bool sent = lsp != nullptr
                      && lsp->sendRequest(prepare, lsp->textPositionParams(editor->textCursor().position()), provider,
                                          [this, calls, fetch](const QJsonValue& result) {
                                              const QList<HierarchyItem> roots = parseHierarchyItems(result);
                                              if (roots.isEmpty()) {
                                                  window_->statusBar()->showMessage(tr("Nothing to show here"), kStatusMessageMs);
                                                  return;
                                              }
                                              hierarchy_->showRoot(calls ? tr("Call Hierarchy") : tr("Type Hierarchy"),
                                                                   calls ? tr("Callers") : tr("Supertypes"),
                                                                   calls ? tr("Callees") : tr("Subtypes"), toNode(roots.first()), fetch);
                                              hooks_.showPanel(hierarchy_);
                                          });
    if (!sent) {
        window_->statusBar()->showMessage(calls ? tr("The language server does not offer a call hierarchy")
                                                : tr("The language server does not offer a type hierarchy"),
                                          kStatusMessageMs);
    }
}

void NavigationActions::showUsagesPopup() {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr || lsp == nullptr) {
        return;
    }
    auto* dialog = new QuickOpenDialog(window_, tr("Show Usages…"));
    dialog->setKeepOrder(true);
    dialog->setItems({{tr("Loading usage previews…"), {}, {}}});
    if (FileIndex* index = hooks_.fileIndex()) {
        connect(index, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QuickOpenDialog::chosen, this, [this](const QVariant& value) {
        const QVariantList location = value.toList();
        hooks_.recordPlace();
        hooks_.openLocation(location.value(0).toString(), {location.value(1).toInt(), location.value(2).toInt()});
    });
    const auto root = hooks_.projectRoot();
    const QPointer<QuickOpenDialog> target(dialog);
    QJsonObject params = lsp->textPositionParams(editor->textCursor().position());
    params.insert("context", QJsonObject{{"includeDeclaration", false}});
    const auto receive = [this, target, root](const QJsonValue& response) {
        if (!target) {
            return;
        }
        auto* search = new UsageSearch(target);
        connect(search, &UsageSearch::cancelled, target, &QDialog::reject);
        UsageRequest request;
        request.root = root;
        request.response = response;
        request.buffers = usageBuffers(hooks_.editors());
        search->start(request, [target, root](const UsageResults& results) {
            if (!target) {
                return;
            }
            const auto rows = results.items;
            target->setSource({static_cast<int>(rows.size()), false,
                               [rows](int i, bool) { return rows.at(i).preview; },
                               [rows, root](int i) {
                                   const auto& row = rows.at(i);
                                   return QuickItem{row.preview, QStringLiteral("%1:%2").arg(pathFromRoot(root, row.path)).arg(row.line + 1),
                                                    locationData(row.path, {row.line, row.column})};
                               }});
        });
    };
    if (!lsp->sendRequest("textDocument/references", params, "referencesProvider", receive)) {
        delete dialog;
        window_->statusBar()->showMessage(tr("The language server cannot find usages"), kStatusMessageMs);
        return;
    }
    dialog->popup();
}

void NavigationActions::highlightUsagesInFile(bool sticky) {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr) {
        return;
    }
    const QPointer<CodeEditor> target = editor;
    const auto apply = [this, target, sticky](QList<LspRange> ranges) {
        if (target == nullptr || ranges.isEmpty()) {
            return;
        }
        QList<QTextEdit::ExtraSelection> selections;
        std::sort(ranges.begin(), ranges.end(), [](const LspRange& left, const LspRange& right) {
            return std::make_pair(left.start.line, left.start.character) < std::make_pair(right.start.line, right.start.character);
        });
        for (const LspRange& range : ranges) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = QTextCursor(target->document());
            selection.cursor.setPosition(target->positionAt(range.start));
            selection.cursor.setPosition(target->positionAt(range.end), QTextCursor::KeepAnchor);
            selection.format.setBackground(target->palette().color(QPalette::Highlight).darker());
            selections.append(selection);
        }
        target->setHighlightLayer(CodeEditor::HighlightLayer::StickyUsages, selections);
        window_->statusBar()->showMessage(tr("%n usage(s) in this file; Esc clears the highlight", nullptr,
                                             static_cast<int>(ranges.size())), kStatusMessageMs);
        // Find Usages in File 另外跳到下一個使用處 / Find Usages in File also moves to the next usage.
        if (!sticky) {
            const int caret = target->textCursor().position();
            for (const LspRange& range : ranges) {
                if (target->positionAt(range.start) > caret) {
                    target->goTo(range.start);
                    return;
                }
            }
            target->goTo(ranges.first().start);
        }
    };
    EditorLsp* lsp = currentLsp();
    if (lsp == nullptr || !lsp->requestDocumentHighlights(editor->textCursor().position(), apply)) {
        // 沒有伺服器時用整個字比對 / Without a server, match the whole word.
        const QString word = editor->wordAt(editor->textCursor());
        QList<LspRange> ranges;
        if (!word.isEmpty()) {
            const QRegularExpression pattern(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(word)));
            for (auto it = pattern.globalMatch(editor->currentText()); it.hasNext();) {
                const QRegularExpressionMatch match = it.next();
                ranges.append({editor->lspPosition(static_cast<int>(match.capturedStart())),
                               editor->lspPosition(static_cast<int>(match.capturedEnd()))});
            }
        }
        apply(ranges);
    }
}

void NavigationActions::showTypeInfo() {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (editor == nullptr || lsp == nullptr) {
        return;
    }
    const QPoint where = editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft());
    const QPointer<CodeEditor> target = editor;
    lsp->sendRequest("textDocument/hover", lsp->textPositionParams(editor->textCursor().position()), "hoverProvider",
                     [target, where](const QJsonValue& result) {
                         // 說明的第一段通常就是型別簽名 / The first paragraph of the hover is usually the type signature.
                         QString text = parseHoverText(result).trimmed().section(QStringLiteral("\n\n"), 0, 0);
                         text.remove(QStringLiteral("```python")).remove(QStringLiteral("```"));
                         if (target != nullptr && !text.trimmed().isEmpty()) {
                             QToolTip::showText(where, text.trimmed(), target);
                         }
                     });
}

std::function<bool()> NavigationActions::navigationGuard(CodeEditor* editor) {
    const auto revision = editor->textRevision();
    const auto position = editor->textCursor().position();
    return [this, guard = QPointer<NavigationActions>(this), source = QPointer<CodeEditor>(editor), revision, position,
            path = editor->filePath(), request = ++definitionRequest_] {
        return guard && source && request == definitionRequest_ && hooks_.currentEditor() == source
               && revision == source->textRevision() && position == source->textCursor().position()
               && source->filePath() == path;
    };
}

void NavigationActions::showQuickDefinition() {
    CodeEditor* editor = hooks_.currentEditor();
    EditorLsp* lsp = currentLsp();
    if (!editor || !lsp) {
        return;
    }
    const auto current = navigationGuard(editor);
    const auto receive = [this, editor, current](const QJsonValue& result) {
        if (!current()) {
            return;
        }
        auto* watcher = new QFutureWatcher<DefinitionPreview>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, current, editor] {
            watcher->deleteLater();
            if (!current()) {
                return;
            }
            const auto preview = watcher->result();
            if (preview.text.isEmpty()) {
                window_->statusBar()->showMessage(tr("No definition found"), kStatusMessageMs);
                return;
            }
            auto* popup = new QDialog(window_, Qt::Popup);
            popup->setAttribute(Qt::WA_DeleteOnClose);
            auto* view = new QPlainTextEdit(popup);
            view->setReadOnly(true);
            view->setFont(editor->font());
            view->setLineWrapMode(QPlainTextEdit::NoWrap);
            view->setPlainText(preview.text);
            auto* layout = new QVBoxLayout(popup);
            layout->setContentsMargins(1, 1, 1, 1);
            layout->addWidget(view);
            popup->setWindowTitle(QStringLiteral("%1:%2").arg(QFileInfo(preview.location.path).fileName())
                                      .arg(preview.location.range.start.line + 1));
            popup->resize(window_->width() / 2, window_->height() / 3);
            popup->move(editor->viewport()->mapToGlobal(editor->cursorRect().bottomLeft()));
            popup->show();
        });
        watcher->setFuture(QtConcurrent::run(resolveDefinition, result, usageBuffers(hooks_.editors())));
    };
    if (!lsp->sendRequest("textDocument/definition", lsp->textPositionParams(editor->textCursor().position()),
                          "definitionProvider", receive)) {
        window_->statusBar()->showMessage(tr("The language server does not support this"), kStatusMessageMs);
    }
}

void NavigationActions::showContextInfo() {
    CodeEditor* editor = hooks_.currentEditor();
    if (editor == nullptr || editor->syntaxTree() == nullptr) {
        return;
    }
    // 游標外層每一層定義的標頭行，像 PyCharm 的 Context Info / The header of each enclosing definition.
    const int line = editor->textCursor().blockNumber();
    QStringList headers;
    QList<int> depths;
    for (const SymbolEntry& symbol : syntaxSymbols(editor->syntaxTree()->tree(), editor->currentText())) {
        if (symbol.position.line > line) {
            break;
        }
        while (!depths.isEmpty() && depths.last() >= symbol.depth) {
            depths.removeLast();
            headers.removeLast();
        }
        depths.append(symbol.depth);
        headers.append(editor->document()->findBlockByNumber(symbol.position.line).text());
    }
    if (headers.isEmpty()) {
        window_->statusBar()->showMessage(tr("The caret is not inside a definition"), kStatusMessageMs);
        return;
    }
    QToolTip::showText(editor->viewport()->mapToGlobal(QPoint(0, 0)), headers.join(u'\n'), editor);
}

}  // namespace je
