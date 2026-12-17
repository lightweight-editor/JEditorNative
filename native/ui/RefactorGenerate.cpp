#include "ui/RefactorIntegration.h"

#include "syntax/PythonClassInfo.h"
#include "ui/EditorLsp.h"
#include "ui/RefactorDialogs.h"
#include "ui/RefactorTask.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QStringDecoder>
#include <QTextBlock>

namespace je {

namespace {

constexpr int kMaxSource = 1024 * 1024;
constexpr int kMaxBases = 24;
constexpr int kMaxMethods = 256;
constexpr int kMaxLineLength = 8192;
constexpr int kMaxGenerated = 128 * 1024;

struct BaseSource {
    QString name;
    QString path;
    int line;
    std::optional<QString> buffer;
};

struct MethodChoices {
    QList<std::pair<QString, MethodInfo>> offered;
    QHash<QString, QByteArray> versions;
};

struct Insertion {
    LspRange range;
    QString indent;
    bool replacePass = false;
};

std::optional<Insertion> insertionPoint(CodeEditor* editor, const ClassInfo& cls) {
    const auto block = editor->document()->findBlockByNumber(cls.endLine);
    if (!block.isValid() || block.length() > kMaxLineLength) {
        return {};
    }
    const auto text = block.text();
    const LspPosition end{cls.endLine, static_cast<int>(text.size())};
    if (cls.bodyIndent.trimmed().isEmpty()) {
        if (cls.endLine == cls.line + 1 && text.trimmed() == QStringLiteral("pass")) {
            return Insertion{{{cls.endLine, 0}, end}, cls.bodyIndent, true};
        }
        return Insertion{{end, end}, cls.bodyIndent};
    }
    // 單行 class C(B): pass 要展開本體，不能把整個類別標頭當成縮排。
    // Expand a one-line class C(B): pass. Its declaration is not the body's indentation.
    const auto colon = cls.bodyIndent.lastIndexOf(u':');
    if (colon < 0 || text.mid(colon + 1).trimmed() != QStringLiteral("pass")) {
        return {};
    }
    const auto indent = text.left(text.indexOf(QStringLiteral("class"))) + QString(CodeEditor::kIndentWidth, u' ');
    return Insertion{{{cls.endLine, static_cast<int>(colon + 1)}, end}, indent};
}

std::optional<QByteArray> readSource(const QString& path) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly)) {
        return {};
    }
    const auto bytes = file.read(kMaxSource + 1);
    if (file.error() != QFile::NoError || bytes.size() > kMaxSource) {
        return {};
    }
    return bytes;
}

std::optional<ClassInfo> baseClass(const BaseSource& ref, MethodChoices& choices) {
    if (ref.buffer) {
        if (ref.buffer->size() > kMaxSource) {
            return {};
        }
        return ref.line < 0 ? pythonClassNamed(*ref.buffer, ref.name) : pythonClassAt(*ref.buffer, ref.line);
    }
    const auto bytes = readSource(ref.path);
    if (!bytes) {
        return {};
    }
    choices.versions.insert(ref.path, QCryptographicHash::hash(*bytes, QCryptographicHash::Sha256));
    QStringDecoder decoder(QStringDecoder::Utf8, QStringConverter::Flag::Stateless);
    const auto source = normalizeLineBreaks(decoder(*bytes));
    return decoder.hasError() ? std::nullopt : pythonClassAt(source, ref.line);
}

MethodChoices collectMethods(const ClassInfo& target, const QList<BaseSource>& bases, bool implement,
                             const std::atomic_bool& cancel) {
    MethodChoices choices;
    QSet<QString> seen;
    for (const auto& method : target.methods) {
        seen.insert(method.name);
    }
    for (const auto& ref : bases) {
        if (cancel.load()) {
            return {};
        }
        const auto base = baseClass(ref, choices);
        if (!base) {
            continue;
        }
        for (const auto& method : base->methods) {
            const bool mangled = method.name.startsWith(QStringLiteral("__")) && !method.name.endsWith(QStringLiteral("__"));
            if (seen.contains(method.name) || mangled || (implement && !method.isAbstract)
                || method.parameters.size() > kMaxLineLength) {
                continue;
            }
            seen.insert(method.name);
            choices.offered.append({base->name, method});
            if (choices.offered.size() >= kMaxMethods) {
                return choices;
            }
        }
    }
    return choices;
}

std::optional<LspTextEdit> generateEdit(const Insertion& point, const QList<MethodInfo>& methods, bool implement,
                                        const QHash<QString, QByteArray>& versions, const std::atomic_bool& cancel) {
    for (auto it = versions.cbegin(); it != versions.cend(); ++it) {
        const auto bytes = readSource(it.key());
        if (!bytes || cancel.load() || QCryptographicHash::hash(*bytes, QCryptographicHash::Sha256) != it.value()) {
            return {};
        }
    }
    QString text = point.replacePass ? QString() : QStringLiteral("\n");
    for (const auto& method : methods) {
        text += pythonMethodStub(method, point.indent, implement, CodeEditor::kIndentWidth) + u'\n';
        if (text.size() > kMaxGenerated || cancel.load()) {
            return {};
        }
    }
    text.chop(2);
    return LspTextEdit{point.range, text};
}

}  // namespace

struct RefactorIntegration::Generation {
    RefactorDocument document;
    QString root;
    bool implement;
    QString title;
    ClassInfo target;
    int pending = 0;
    QList<BaseSource> bases;
    QList<RefactorDocument> dependencies;
    MethodChoices choices;

    bool current(const Hooks& hooks) const {
        if (hooks.projectRoot() != root || !document.current() || document.editor->isReadOnly()) {
            return false;
        }
        for (const auto& source : dependencies) {
            if (!source.current()) {
                return false;
            }
        }
        for (const auto& base : bases) {
            if (!base.buffer && hooks.editorForPath(base.path)) {
                return false;
            }
        }
        return true;
    }
};

void RefactorIntegration::generateMethods(bool implement) {
    auto* editor = hooks_.currentEditor();
    if (!editor || editor->languageId() != QStringLiteral("python")) {
        emit message(tr("Generate works on Python files"));
        return;
    }
    const auto title = implement ? tr("Select Methods to Implement") : tr("Select Methods to Override");
    const auto job = std::make_shared<Generation>(RefactorDocument(editor), hooks_.projectRoot(), implement, title);
    const auto parse = [text = editor->currentText(), line = editor->textCursor().blockNumber()](const std::atomic_bool& stop) {
        return stop.load() || text.size() > kMaxSource ? std::optional<ClassInfo>{} : pythonClassAt(text, line);
    };
    const auto ready = [this, job](const std::optional<ClassInfo>& target, bool cancelled) {
        if (cancelled || !job->current(hooks_)) {
            return;
        }
        if (!target || target->bases.isEmpty() || target->bases.size() > kMaxBases) {
            emit message(tr("Put the caret inside a class that has base classes"));
            return;
        }
        job->target = *target;
        resolveBases(job);
    };
    refactorTask(this, hooks_.fileIndex, title, parse, ready).observe(editor);
}

void RefactorIntegration::resolveBases(const std::shared_ptr<Generation>& job) {
    auto* editor = job->document.editor.data();
    auto* lsp = hooks_.lspFor ? hooks_.lspFor(editor) : nullptr;
    const auto header = editor->document()->findBlockByNumber(job->target.line);
    const auto text = header.length() <= kMaxLineLength ? header.text() : QString();
    job->pending = static_cast<int>(job->target.bases.size());
    for (const auto& base : std::as_const(job->target.bases)) {
        const QString simple = base.section(u'.', -1);
        const auto collect = [this, owner = QPointer(this), job, simple](const QList<LspLocation>& locations) {
            if (!owner || !job->current(hooks_)) {
                return;
            }
            if (locations.isEmpty()) {
                job->bases.append({simple, job->document.path, -1, job->document.editor->currentText()});
            }
            for (const auto& location : locations) {
                if (job->bases.size() >= kMaxBases) {
                    break;
                }
                BaseSource source{simple, location.path, location.range.start.line};
                if (auto* open = hooks_.editorForPath(location.path)) {
                    source.buffer = open->currentText();
                    job->dependencies.append(RefactorDocument(open));
                }
                job->bases.append(source);
            }
            if (--job->pending == 0) {
                prepareMethods(job);
            }
        };
        const auto at = text.indexOf(base);
        if (lsp && at >= 0) {
            lsp->requestDefinition(header.position() + static_cast<int>(at + base.size() - simple.size()), collect);
        } else {
            collect({});
        }
    }
}

void RefactorIntegration::prepareMethods(const std::shared_ptr<Generation>& job) {
    const auto work = [target = job->target, sources = job->bases, implement = job->implement](const std::atomic_bool& stop) {
        return collectMethods(target, sources, implement, stop);
    };
    const auto ready = [this, job](const MethodChoices& result, bool cancelled) {
        if (cancelled || !job->current(hooks_)) {
            return;
        }
        job->choices = result;
        chooseMethods(job);
    };
    const auto task = refactorTask(this, hooks_.fileIndex, job->title, work, ready);
    task.observe(job->document.editor);
    for (const auto& source : std::as_const(job->dependencies)) {
        task.observe(source.editor);
    }
}

void RefactorIntegration::chooseMethods(const std::shared_ptr<Generation>& job) {
    if (job->choices.offered.isEmpty()) {
        emit message(job->implement ? tr("No abstract methods to implement") : tr("No methods to override"));
        return;
    }
    auto* dialog = new MethodChooserDialog(job->title, job->choices.offered, job->implement, window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    if (hooks_.fileIndex) {
        connect(hooks_.fileIndex, &FileIndex::projectChanged, dialog, &QDialog::reject);
    }
    connect(dialog, &QDialog::accepted, this, [this, job, dialog] {
        const auto chosen = dialog->chosen();
        if (!job->current(hooks_) || chosen.isEmpty()) {
            return;
        }
        const auto point = insertionPoint(job->document.editor, job->target);
        if (!point) {
            emit message(tr("Expand the class body before generating methods."));
            return;
        }
        const auto work = [point, chosen, implement = job->implement, versions = job->choices.versions](const std::atomic_bool& cancel) {
            return generateEdit(*point, chosen, implement, versions, cancel);
        };
        const auto ready = [this, job, count = static_cast<int>(chosen.size())](const std::optional<LspTextEdit>& edit, bool cancelled) {
            if (cancelled || !job->current(hooks_)) {
                return;
            }
            if (!edit) {
                emit message(tr("Check the base classes and the size of the generated code."));
                return;
            }
            job->document.editor->applyTextEdits({*edit});
            emit message(tr("Generated %n method(s)", nullptr, count));
        };
        refactorTask(this, hooks_.fileIndex, job->title, work, ready).observe(job->document.editor);
    });
    dialog->open();
}

}  // namespace je
