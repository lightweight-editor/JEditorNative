#include "core/LanguageServers.h"

#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>

namespace je {

namespace {

const QHash<QString, QString>& suffixTable() {
    static const QHash<QString, QString> table = {
        {"py", "python"},       {"pyi", "python"},     {"pyw", "python"},
        {"js", "javascript"},   {"mjs", "javascript"}, {"jsx", "javascriptreact"},
        {"ts", "typescript"},   {"tsx", "typescriptreact"},
        {"json", "json"},       {"rs", "rust"},        {"go", "go"},
        {"c", "c"},             {"h", "c"},            {"cpp", "cpp"},
        {"cc", "cpp"},          {"cxx", "cpp"},        {"hpp", "cpp"},
        {"lua", "lua"},         {"toml", "toml"},      {"md", "markdown"},
    };
    return table;
}

}  // namespace

QString languageIdForPath(const QString& path) {
    return suffixTable().value(QFileInfo(path).suffix().toLower());
}

QList<QStringList> defaultServerCandidates(const QString& languageId) {
    // Python：型別推論最完整的優先，最後退到純 Python 的伺服器
    // Python: the most complete type inference first, falling back to pure-Python servers.
    if (languageId == "python") {
        return {
            {"basedpyright-langserver", "--stdio"},
            {"pyright-langserver", "--stdio"},
            {"pylsp"},
            {"jedi-language-server"},
        };
    }
    if (languageId == "javascript" || languageId == "typescript" || languageId == "javascriptreact"
        || languageId == "typescriptreact") {
        return {{"typescript-language-server", "--stdio"}};
    }
    if (languageId == "c" || languageId == "cpp") {
        return {{"clangd"}};
    }
    if (languageId == "rust") {
        return {{"rust-analyzer"}};
    }
    if (languageId == "go") {
        return {{"gopls"}};
    }
    if (languageId == "json") {
        return {{"vscode-json-language-server", "--stdio"}};
    }
    if (languageId == "lua") {
        return {{"lua-language-server"}};
    }
    if (languageId == "toml") {
        return {{"taplo", "lsp", "stdio"}};
    }
    return {};
}

QStringList resolveServerCommand(const QList<QStringList>& candidates, const ProgramFinder& finder) {
    for (const QStringList& candidate : candidates) {
        if (candidate.isEmpty()) {
            continue;
        }
        const QString program = finder(candidate.first());
        if (program.isEmpty()) {
            continue;
        }
        QStringList command = candidate;
        command[0] = program;
        return command;
    }
    return {};
}

QString findProgram(const QString& program, const QStringList& extraDirs) {
    if (QFileInfo(program).isAbsolute()) {
        return QFileInfo(program).isExecutable() ? program : QString();
    }
    if (!extraDirs.isEmpty()) {
        const QString found = QStandardPaths::findExecutable(program, extraDirs);
        if (!found.isEmpty()) {
            return found;
        }
    }
    return QStandardPaths::findExecutable(program);
}

}  // namespace je
