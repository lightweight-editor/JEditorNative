#include "core/ProjectLifecycle.h"

#include "core/LspTypes.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>

namespace je {

bool shouldOpenAsProject(const QString& root, const QString& applicationDir) {
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return false;
    }
    // 直接點兩下執行檔時，工作目錄是程式資料夾：那不是使用者的專案
    // Double-clicking the executable makes its own folder the working directory: not a user project.
    if (applicationDir.isEmpty()) {
        return true;
    }
    const QString key = pathKey(root);
    const QString application = pathKey(applicationDir);
    return key != application && !key.startsWith(application + u'/');
}

QString defaultProjectsDirectory(const QString& home) {
    return QDir(home).filePath(QStringLiteral("PycharmProjects"));
}

QString suggestProjectName(const QString& parent, const std::function<bool(const QString&)>& exists) {
    const QString base = QStringLiteral("pythonProject");
    QString name = base;
    for (int suffix = 1; exists(QDir(parent).filePath(name)); ++suffix) {
        name = base + QString::number(suffix);
    }
    return name;
}

QString welcomeScript() {
    return QStringLiteral(
        "# This is a sample Python script.\n"
        "\n"
        "# Press Shift+F10 to execute it or replace it with your code.\n"
        "# Press Double Shift to search everywhere for classes, files, tool windows, actions, and settings.\n"
        "\n"
        "\n"
        "def print_hi(name):\n"
        "    # Use a breakpoint in the code line below to debug your script.\n"
        "    print(f'Hi, {name}')  # Press Ctrl+F8 to toggle the breakpoint.\n"
        "\n"
        "\n"
        "# Press the green button in the gutter to run the script.\n"
        "if __name__ == '__main__':\n"
        "    print_hi('PyCharm')\n");
}

QStringList venvCommand(const QString& baseInterpreter, const QString& target, const QString& uv) {
    const QString native = QDir::toNativeSeparators(target);
    if (!uv.isEmpty()) {
        return {uv, QStringLiteral("venv"), native, QStringLiteral("--python"), baseInterpreter};
    }
    return {baseInterpreter, QStringLiteral("-m"), QStringLiteral("venv"), native};
}

QString expandFileTemplate(const QString& text, const TemplateContext& context) {
    const QHash<QString, QString> values = {
        {QStringLiteral("NAME"), context.name},
        {QStringLiteral("PROJECT_NAME"), context.projectName},
        {QStringLiteral("USER"), context.user},
        {QStringLiteral("DATE"), context.now.toString(QStringLiteral("yyyy/M/d"))},
        {QStringLiteral("TIME"), context.now.toString(QStringLiteral("HH:mm"))},
        {QStringLiteral("YEAR"), context.now.toString(QStringLiteral("yyyy"))},
        {QStringLiteral("MONTH"), context.now.toString(QStringLiteral("MM"))},
        {QStringLiteral("DAY"), context.now.toString(QStringLiteral("dd"))},
    };
    QString result;
    result.reserve(text.size());
    qsizetype i = 0;
    while (i < text.size()) {
        const qsizetype start = text.indexOf(QStringLiteral("${"), i);
        const qsizetype end = start < 0 ? -1 : text.indexOf(u'}', start);
        if (start < 0 || end < 0) {
            result += QStringView(text).mid(i);
            break;
        }
        result += QStringView(text).mid(i, start - i);
        const QString name = text.mid(start + 2, end - start - 2);
        result += values.contains(name) ? values.value(name) : text.mid(start, end - start + 1);
        i = end + 1;
    }
    return result;
}

TrailingSpaces trailingSpacesFromName(const QString& name) {
    if (name == QStringLiteral("all")) {
        return TrailingSpaces::All;
    }
    return name == QStringLiteral("none") ? TrailingSpaces::None : TrailingSpaces::Modified;
}

QString trailingSpacesName(TrailingSpaces mode) {
    switch (mode) {
    case TrailingSpaces::All:
        return QStringLiteral("all");
    case TrailingSpaces::None:
        return QStringLiteral("none");
    case TrailingSpaces::Modified:
        break;
    }
    return QStringLiteral("modified");
}

QSet<size_t> lineHashes(const QString& text) {
    QSet<size_t> hashes;
    for (const QStringView line : QStringView(text).split(u'\n')) {
        hashes.insert(qHash(line));
    }
    return hashes;
}

QString cleanUpForSave(const QString& text, TrailingSpaces mode, const QSet<size_t>& savedLines, int caretLine,
                       bool ensureFinalNewline) {
    QStringList lines = text.split(u'\n');
    if (mode != TrailingSpaces::None) {
        for (qsizetype i = 0; i < lines.size(); ++i) {
            QString& line = lines[i];
            // 沒改過的行（存檔時就有這一行）保留原樣 / Lines that already existed at the last save stay as they are.
            if (i == caretLine || (mode == TrailingSpaces::Modified && savedLines.contains(qHash(QStringView(line))))) {
                continue;
            }
            qsizetype end = line.size();
            while (end > 0 && (line[end - 1] == u' ' || line[end - 1] == u'\t')) {
                --end;
            }
            line.truncate(end);
        }
    }
    QString result = lines.join(u'\n');
    if (ensureFinalNewline && !result.isEmpty() && !result.endsWith(u'\n')) {
        result += u'\n';
    }
    return result;
}

}  // namespace je
