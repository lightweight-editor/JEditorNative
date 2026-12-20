#include "core/ProjectLifecycle.h"

#include "core/LspTypes.h"
#include "core/PythonInstaller.h"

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

namespace {

QString gpioScript() {
    return QStringLiteral(
        "\"\"\"Blink an LED and light it while a button is held, with gpiozero on a Raspberry Pi.\n"
        "\n"
        "Wiring (BCM GPIO numbers, as printed on most pinout charts):\n"
        "  * LED:    GPIO17 -> 330 ohm resistor -> LED long leg; LED short leg -> GND\n"
        "  * Button: GPIO2 -> push button -> GND (gpiozero turns on the pull-up resistor)\n"
        "\n"
        "Run or debug it on the Pi: add the Pi in Settings > Remote Interpreters (Add Raspberry Pi...),\n"
        "upload with Tools > Deployment, then use Run > Debug on Remote Host.\n"
        "To try it on a PC without GPIO, set the environment variable GPIOZERO_PIN_FACTORY=mock.\n"
        "\"\"\"\n"
        "\n"
        "import time\n"
        "\n"
        "from gpiozero import LED, Button\n"
        "\n"
        "LED_PIN = 17\n"
        "BUTTON_PIN = 2\n"
        "BLINK_SECONDS = 0.5\n"
        "\n"
        "\n"
        "def main():\n"
        "    led = LED(LED_PIN)\n"
        "    button = Button(BUTTON_PIN)\n"
        "\n"
        "    def start_blinking():\n"
        "        # blink() runs in a background thread, so this returns at once.\n"
        "        led.blink(on_time=BLINK_SECONDS, off_time=BLINK_SECONDS)\n"
        "\n"
        "    # gpiozero calls these from its own thread whenever the button changes.\n"
        "    button.when_pressed = led.on  # steady light while the button is held\n"
        "    button.when_released = start_blinking\n"
        "    start_blinking()\n"
        "    print(f\"Blinking GPIO{LED_PIN}; hold the button on GPIO{BUTTON_PIN}. Press Ctrl+C to stop.\")\n"
        "    try:\n"
        "        while True:\n"
        "            time.sleep(1)  # keep the program alive; set a breakpoint in the callbacks to debug them\n"
        "    except KeyboardInterrupt:\n"
        "        pass\n"
        "    finally:\n"
        "        led.close()\n"
        "        button.close()\n"
        "\n"
        "\n"
        "if __name__ == \"__main__\":\n"
        "    main()\n");
}

QString gpioReadme() {
    return QStringLiteral(
        "# Raspberry Pi GPIO project\n"
        "\n"
        "`main.py` blinks an LED on GPIO17 and lights it while a button on GPIO2 is held, using\n"
        "[gpiozero](https://gpiozero.readthedocs.io/).\n"
        "\n"
        "## Develop from your PC\n"
        "\n"
        "1. On the Pi, turn on SSH (Raspberry Pi Imager or `sudo raspi-config`) and add your public key to\n"
        "   `~/.ssh/authorized_keys`. Connect once with `ssh pi@raspberrypi.local` to accept the host key.\n"
        "2. In JEditor Native open Settings > Remote Interpreters, choose **Add Raspberry Pi...** and\n"
        "   **Test Connection**. It shows the board model, the Python version and whether debugpy is installed.\n"
        "3. Upload the project with Tools > Deployment (or turn on upload on save).\n"
        "4. Use Run > Debug on Remote Host to run `main.py` on the Pi with breakpoints. If debugpy is missing\n"
        "   the editor offers to install it; on Raspberry Pi OS you can also run `sudo apt install python3-debugpy`.\n"
        "\n"
        "Tools > Remote Development > Open Remote Project opens a folder that lives on the Pi instead.\n"
        "\n"
        "## Packages\n"
        "\n"
        "Raspberry Pi OS ships gpiozero and its pin library. In a virtual environment on the Pi, create it with\n"
        "`python3 -m venv --system-site-packages .venv` so those stay visible, then `pip install -r requirements.txt`.\n"
        "\n"
        "## Without hardware\n"
        "\n"
        "Set `GPIOZERO_PIN_FACTORY=mock` to run the program on any computer with simulated pins.\n");
}

}  // namespace

QList<ProjectFile> projectTemplateFiles(ProjectTemplate kind, bool welcome) {
    if (kind == ProjectTemplate::RaspberryPiGpio) {
        return {{QStringLiteral("main.py"), gpioScript()},
                {QStringLiteral("requirements.txt"), QStringLiteral("gpiozero\n")},
                {QStringLiteral("README.md"), gpioReadme()}};
    }
    if (kind != ProjectTemplate::PurePython) {
        return frameworkTemplateFiles(kind);
    }
    return welcome ? QList<ProjectFile>{{QStringLiteral("main.py"), welcomeScript()}} : QList<ProjectFile>();
}

QStringList venvCommand(const QString& baseInterpreter, const QString& target, const QString& uv) {
    const QString native = QDir::toNativeSeparators(target);
    if (!uv.isEmpty()) {
        return {uv, QStringLiteral("venv"), native, QStringLiteral("--python"), baseInterpreter};
    }
    return {baseInterpreter, QStringLiteral("-m"), QStringLiteral("venv"), native};
}

namespace {

using FileCheck = std::function<bool(const QString&)>;

#ifdef Q_OS_WIN
constexpr QLatin1StringView kProgramSuffix(".exe");
constexpr QLatin1StringView kEnvironmentBin("Scripts");
#else
constexpr QLatin1StringView kProgramSuffix("");
constexpr QLatin1StringView kEnvironmentBin("bin");
#endif

// conda 與 mamba 的常見安裝資料夾（使用者資料夾或 ProgramData 底下）
// The usual conda and mamba installation folders, under the user's folder or ProgramData.
const QStringList& condaDistributions() {
    static const QStringList names = {"miniconda3", "anaconda3", "miniforge3", "mambaforge"};
    return names;
}

QString programIn(const QString& directory, const QString& name) {
    return QDir::cleanPath(QDir(QDir::fromNativeSeparators(directory)).filePath(name + kProgramSuffix));
}

bool insideProject(const QString& path, const QString& projectRoot) {
    if (projectRoot.isEmpty()) {
        return false;
    }
    const QString root = pathKey(projectRoot);
    const QString key = pathKey(path);
    return key == root || key.startsWith(root + u'/');
}

// 相對路徑（PATH 裡的 "."）會依工作目錄而變，一律不用 / Relative paths ("." on PATH) depend on the working
// directory and are never used.
QString firstUsable(const QStringList& candidates, const QString& projectRoot, const FileCheck& exists) {
    for (const QString& candidate : candidates) {
        if (!candidate.isEmpty() && !QDir::isRelativePath(candidate) && !insideProject(candidate, projectRoot)
            && exists(candidate)) {
            return candidate;
        }
    }
    return {};
}

QStringList pathDirectories(const QProcessEnvironment& environment) {
    return environment.value(QStringLiteral("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
}

QStringList condaCandidates(const QProcessEnvironment& environment) {
    QStringList candidates;
    const QString condaExe = environment.value(QStringLiteral("CONDA_EXE"));
    if (!condaExe.isEmpty()) {
        candidates.append(QDir::cleanPath(QDir::fromNativeSeparators(condaExe)));
    }
    for (const QString& directory : pathDirectories(environment)) {
        candidates.append(programIn(directory, QStringLiteral("conda")));
        candidates.append(programIn(directory, QStringLiteral("mamba")));
        // Windows 的 condabin 只有 conda.bat（要經過 cmd）：改用旁邊 Scripts 裡的 conda.exe
        // On Windows condabin holds only conda.bat, which needs cmd: use conda.exe in the sibling Scripts.
        const QString cleaned = QDir::cleanPath(QDir::fromNativeSeparators(directory));
        if (QFileInfo(cleaned).fileName().compare(QStringLiteral("condabin"), Qt::CaseInsensitive) == 0) {
            candidates.append(programIn(QFileInfo(cleaned).path() + u'/' + kEnvironmentBin, QStringLiteral("conda")));
        }
    }
    const QStringList roots = {environment.value(QStringLiteral("USERPROFILE"), environment.value(QStringLiteral("HOME"))),
                               environment.value(QStringLiteral("ProgramData"))};
    for (const QString& root : roots) {
        for (const QString& distribution : root.isEmpty() ? QStringList() : condaDistributions()) {
            candidates.append(programIn(QDir(root).filePath(distribution + u'/' + kEnvironmentBin),
                                        QStringLiteral("conda")));
        }
    }
    return candidates;
}

}  // namespace

const QList<EnvironmentTool>& environmentTools() {
    static const QList<EnvironmentTool> tools = {EnvironmentTool::Automatic, EnvironmentTool::Venv, EnvironmentTool::Uv,
                                                 EnvironmentTool::Virtualenv, EnvironmentTool::Conda};
    return tools;
}

QString environmentToolName(EnvironmentTool tool) {
    switch (tool) {
    case EnvironmentTool::Venv:
        return QStringLiteral("venv");
    case EnvironmentTool::Uv:
        return QStringLiteral("uv");
    case EnvironmentTool::Virtualenv:
        return QStringLiteral("virtualenv");
    case EnvironmentTool::Conda:
        return QStringLiteral("conda");
    case EnvironmentTool::Automatic:
        break;
    }
    return QStringLiteral("auto");
}

EnvironmentTool environmentToolFromName(const QString& name) {
    for (const EnvironmentTool tool : environmentTools()) {
        if (environmentToolName(tool) == name) {
            return tool;
        }
    }
    return EnvironmentTool::Automatic;
}

EnvironmentPrograms findEnvironmentPrograms(const QProcessEnvironment& environment, const QString& projectRoot,
                                            const std::function<bool(const QString&)>& exists) {
    EnvironmentPrograms programs;
    programs.uv = firstUsable(uvCandidates(environment, QString()), projectRoot, exists);
    QStringList virtualenv;
    for (const QString& directory : pathDirectories(environment)) {
        virtualenv.append(programIn(directory, QStringLiteral("virtualenv")));
    }
    programs.virtualenv = firstUsable(virtualenv, projectRoot, exists);
    programs.conda = firstUsable(condaCandidates(environment), projectRoot, exists);
    return programs;
}

bool environmentToolAvailable(EnvironmentTool tool, const EnvironmentPrograms& programs) {
    switch (tool) {
    case EnvironmentTool::Uv:
        return !programs.uv.isEmpty();
    case EnvironmentTool::Conda:
        return !programs.conda.isEmpty();
    case EnvironmentTool::Automatic:
    case EnvironmentTool::Venv:
    case EnvironmentTool::Virtualenv:
        break;
    }
    return true;
}

QStringList environmentCommand(const EnvironmentRequest& request, const EnvironmentPrograms& programs) {
    const QString native = QDir::toNativeSeparators(request.target);
    const QString& base = request.baseInterpreter;
    switch (request.tool) {
    case EnvironmentTool::Automatic:
        return base.isEmpty() ? QStringList() : venvCommand(base, request.target, programs.uv);
    case EnvironmentTool::Venv:
        return base.isEmpty() ? QStringList() : venvCommand(base, request.target, QString());
    case EnvironmentTool::Uv:
        return base.isEmpty() || programs.uv.isEmpty() ? QStringList() : venvCommand(base, request.target, programs.uv);
    case EnvironmentTool::Virtualenv:
        if (base.isEmpty()) {
            return {};
        }
        if (!programs.virtualenv.isEmpty()) {
            return {programs.virtualenv, native, QStringLiteral("--python"), base};
        }
        return {base, QStringLiteral("-m"), QStringLiteral("virtualenv"), native};
    case EnvironmentTool::Conda:
        break;
    }
    if (programs.conda.isEmpty()) {
        return {};
    }
    const QString python = request.pythonVersion.isEmpty() ? QStringLiteral("python")
                                                           : QStringLiteral("python=") + request.pythonVersion;
    return {programs.conda, QStringLiteral("create"), QStringLiteral("-y"), QStringLiteral("-p"), native, python};
}

QString pythonVersionForConda(const QString& versionOutput) {
    const int minor = pythonMinorFromVersionText(versionOutput);
    return minor > 0 ? QStringLiteral("3.") + QString::number(minor) : QString();
}

QString environmentInterpreter(const QString& environmentDir, EnvironmentTool tool) {
    const QDir root(environmentDir);
#ifdef Q_OS_WIN
    if (tool == EnvironmentTool::Conda) {
        return QDir::cleanPath(root.filePath(QStringLiteral("python.exe")));
    }
    return QDir::cleanPath(root.filePath(QStringLiteral("Scripts/python.exe")));
#else
    (void)tool;
    return QDir::cleanPath(root.filePath(QStringLiteral("bin/python")));
#endif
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
