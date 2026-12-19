#include "core/FrameworkRun.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <optional>

namespace je {

namespace {

using Kind = RunConfig::Kind;

constexpr int kDjangoPort = 8000;
constexpr int kFlaskPort = 5000;
constexpr int kFastApiPort = 8000;
constexpr int kMaxPort = 65535;
// 根目錄加下兩層：涵蓋 src/套件/app.py 與 backend/專案/manage.py，又不會掃整棵樹。
// The root and two levels below: enough for src/package/app.py and backend/site/manage.py without walking the
// whole tree.
constexpr int kScanDepth = 2;
constexpr int kScanFileLimit = 2000;
// 應用程式多半在檔案開頭建立；只讀前面一段，大檔案不拖慢偵測 / Apps are usually created near the top of a file; reading
// only the start keeps large files from slowing detection down.
constexpr qint64 kScanFileBytes = 64 * 1024;
// 每種框架最多建議幾個應用程式 / How many apps of each framework are suggested at most.
constexpr qsizetype kAppLimit = 4;

constexpr char kLocalHost[] = "127.0.0.1";
constexpr char kManageScript[] = "manage.py";
constexpr char kDefaultFastApiApp[] = "main:app";
constexpr char kSettingsVariable[] = "DJANGO_SETTINGS_MODULE";
constexpr char kFlaskDebugVariable[] = "FLASK_DEBUG";
constexpr char kSourceFolder[] = "src/";
constexpr char kPackageInit[] = "/__init__";
constexpr char kPythonSuffix[] = ".py";

QString absoluteIn(const QString& base, const QString& path) {
    if (path.isEmpty() || QDir::isAbsolutePath(path)) {
        return path;
    }
    return QDir::cleanPath(QDir(base).filePath(path));
}

// 沒寫 manage.py 時用工作目錄裡的那一個（PyCharm 匯入的設定常只給工作目錄）。
// Without a manage.py path, use the one in the working directory (imported PyCharm configurations often give
// only that).
QString manageScript(const RunConfig& config, const QString& projectRoot) {
    if (!config.target.trimmed().isEmpty()) {
        return absoluteIn(projectRoot, config.target.trimmed());
    }
    const QString base = config.workingDirectory.isEmpty() ? projectRoot : absoluteIn(projectRoot, config.workingDirectory);
    return absoluteIn(base, QLatin1StringView(kManageScript));
}

QString djangoAddress(const QString& host, int port) {
    // IPv6 位址要加方括號，Django 才分得出埠號 / An IPv6 address needs brackets so Django can find the port.
    const bool ipv6 = host.contains(u':') && !host.startsWith(u'[');
    return (ipv6 ? QStringLiteral("[%1]").arg(host) : host) + u':' + QString::number(port);
}

QStringList djangoServerArguments(const RunConfig& config, const QString& projectRoot, const QStringList& parameters) {
    QStringList arguments{manageScript(config, projectRoot), QStringLiteral("runserver")};
    arguments << parameters;
    if (config.noReload && !parameters.contains(QStringLiteral("--noreload"))) {
        arguments << QStringLiteral("--noreload");
    }
    arguments << djangoAddress(frameworkHost(config), frameworkPort(config));
    return arguments;
}

QStringList flaskArguments(const RunConfig& config, const QString& projectRoot, QStringList parameters) {
    QStringList arguments{QStringLiteral("-m"), QStringLiteral("flask")};
    QString app = config.target.trimmed();
    if (app.endsWith(QLatin1StringView(kPythonSuffix), Qt::CaseInsensitive)) {
        app = absoluteIn(projectRoot, app);
    }
    // 空白時 Flask 自己找 app.py 或 wsgi.py / When empty, Flask looks for app.py or wsgi.py itself.
    if (!app.isEmpty()) {
        arguments << QStringLiteral("--app") << app;
    }
    // --debug 放在 run 之前：Flask 2.2 只在最上層接受它 / --debug goes before run: Flask 2.2 accepts it only there.
    if (config.frameworkDebug) {
        arguments << QStringLiteral("--debug");
    }
    arguments << QStringLiteral("run") << QStringLiteral("--host") << frameworkHost(config) << QStringLiteral("--port")
              << QString::number(frameworkPort(config));
    if (config.noReload) {
        parameters.removeAll(QStringLiteral("--reload"));
        if (!parameters.contains(QStringLiteral("--no-reload"))) {
            arguments << QStringLiteral("--no-reload");
        }
    }
    return arguments + parameters;
}

QStringList fastApiArguments(const RunConfig& config, QStringList parameters) {
    const QString app = config.target.trimmed();
    QStringList arguments{QStringLiteral("-m"), QStringLiteral("uvicorn"),
                          app.isEmpty() ? QString::fromLatin1(kDefaultFastApiApp) : app};
    if (config.noReload) {
        parameters.removeAll(QStringLiteral("--reload"));
    } else if (!parameters.contains(QStringLiteral("--reload"))) {
        arguments << QStringLiteral("--reload");
    }
    arguments << QStringLiteral("--host") << frameworkHost(config) << QStringLiteral("--port")
              << QString::number(frameworkPort(config));
    return arguments + parameters;
}

}  // namespace

bool isFrameworkKind(RunConfig::Kind kind) {
    return kind == Kind::DjangoServer || kind == Kind::DjangoManage || kind == Kind::Flask || kind == Kind::FastApi;
}

bool isServerKind(RunConfig::Kind kind) {
    return kind == Kind::DjangoServer || kind == Kind::Flask || kind == Kind::FastApi;
}

QString frameworkHost(const RunConfig& config) {
    const QString host = config.host.trimmed();
    return host.isEmpty() ? QString::fromLatin1(kLocalHost) : host;
}

int frameworkPort(const RunConfig& config) {
    if (config.port > 0 && config.port <= kMaxPort) {
        return config.port;
    }
    return config.kind == Kind::Flask ? kFlaskPort : config.kind == Kind::FastApi ? kFastApiPort : kDjangoPort;
}

QStringList frameworkArguments(const RunConfig& config, const QString& projectRoot) {
    const QStringList parameters = QProcess::splitCommand(config.parameters);
    switch (config.kind) {
    case Kind::DjangoServer:
        return djangoServerArguments(config, projectRoot, parameters);
    case Kind::DjangoManage:
        return QStringList{manageScript(config, projectRoot)} + parameters;
    case Kind::Flask:
        return flaskArguments(config, projectRoot, parameters);
    case Kind::FastApi:
        return fastApiArguments(config, parameters);
    default:
        return {};
    }
}

RunConfig configForDebugger(const RunConfig& config) {
    RunConfig result = config;
    if (!isServerKind(config.kind)) {
        return result;
    }
    result.noReload = true;
    // Werkzeug 的除錯頁會先攔下例外，偵錯器就停不下來 / Werkzeug's debugger page would catch exceptions first.
    if (config.kind == Kind::Flask && !QProcess::splitCommand(config.parameters).contains(QStringLiteral("--no-debugger"))) {
        result.parameters = (config.parameters.trimmed() + QStringLiteral(" --no-debugger")).trimmed();
    }
    return result;
}

RunConfig frameworkTemplate(RunConfig::Kind kind) {
    RunConfig config;
    config.kind = kind;
    switch (kind) {
    case Kind::DjangoServer:
        config.name = QStringLiteral("Django Server");
        break;
    case Kind::DjangoManage:
        config.name = QStringLiteral("manage.py migrate");
        config.parameters = QStringLiteral("migrate");
        break;
    case Kind::Flask:
        config.name = QStringLiteral("Flask Server");
        break;
    case Kind::FastApi:
        config.name = QStringLiteral("FastAPI");
        break;
    default:
        config.kind = Kind::Script;
        break;
    }
    return config;
}

RunConfig manageTaskConfig(const RunConfig& django, const QString& task) {
    RunConfig config = django;
    config.kind = Kind::DjangoManage;
    config.parameters = task.trimmed();
    config.name = QStringLiteral("manage.py %1").arg(config.parameters);
    // 工作本身不重跑伺服器的前置工作 / A task does not repeat the server's before-launch tasks.
    config.beforeLaunch.clear();
    config.activateToolWindow = true;
    return config;
}

const QStringList& manageTaskSuggestions() {
    static const QStringList tasks{
        QStringLiteral("migrate"),        QStringLiteral("makemigrations"), QStringLiteral("createsuperuser"),
        QStringLiteral("shell"),          QStringLiteral("test"),           QStringLiteral("collectstatic"),
        QStringLiteral("startapp"),       QStringLiteral("check"),          QStringLiteral("showmigrations"),
        QStringLiteral("sqlmigrate"),     QStringLiteral("changepassword"), QStringLiteral("dbshell"),
        QStringLiteral("dumpdata"),       QStringLiteral("loaddata"),       QStringLiteral("flush"),
        QStringLiteral("inspectdb"),      QStringLiteral("squashmigrations"), QStringLiteral("makemessages"),
        QStringLiteral("compilemessages"), QStringLiteral("clearsessions"), QStringLiteral("diffsettings"),
        QStringLiteral("runserver"),
    };
    return tasks;
}

QString consoleUrlAt(const QString& line, qsizetype column) {
    static const QRegularExpression url(QStringLiteral(R"re(https?://(?:\[[0-9A-Fa-f:.]+\]|[^\s/"'<>()\[\]]+)[^\s"'<>]*)re"));
    static const QString trailing = QStringLiteral(".,;:!?)'\"");
    for (auto it = url.globalMatch(line); it.hasNext();) {
        const QRegularExpressionMatch match = it.next();
        QString text = match.captured();
        // 句尾的標點不是網址的一部分 / Punctuation at the end of a sentence is not part of the URL.
        while (!text.isEmpty() && trailing.contains(text.back())) {
            text.chop(1);
        }
        if (column < match.capturedStart() || column >= match.capturedStart() + text.size()) {
            continue;
        }
        QUrl result(text, QUrl::StrictMode);
        if (!result.isValid() || result.host().isEmpty()) {
            return {};
        }
        // 伺服器聽 0.0.0.0 或 :: 時，瀏覽器要連本機 / A server listening on 0.0.0.0 or :: is reached locally.
        if (result.host() == QStringLiteral("0.0.0.0") || result.host() == QStringLiteral("::")) {
            result.setHost(QString::fromLatin1(kLocalHost));
        }
        return result.toString();
    }
    return {};
}

namespace {

// 偵測的進度與結果 / The progress and results of a detection.
struct ScanState {
    QString root;
    const std::atomic_bool* cancel = nullptr;
    int files = 0;
    bool limited = false;
    std::optional<RunConfig> django;
    QList<RunConfig> flask;
    QList<RunConfig> fastApi;

    bool stopped() const { return limited || (cancel != nullptr && cancel->load()); }
};

bool skippedFolder(const QFileInfo& folder) {
    static const QSet<QString> names{QStringLiteral("node_modules"), QStringLiteral("__pycache__"),
                                     QStringLiteral("site-packages"), QStringLiteral("venv"), QStringLiteral("env"),
                                     QStringLiteral("build"), QStringLiteral("dist")};
    const QString name = folder.fileName();
    return name.startsWith(u'.') || names.contains(name.toLower()) || folder.isSymLink() || folder.isJunction()
           || QFileInfo::exists(QDir(folder.filePath()).filePath(QStringLiteral("pyvenv.cfg")));
}

// 相對路徑換成 import 用的模組名稱；src 會加進 PYTHONPATH，所以拿掉。不能 import 的名稱回傳空值。
// A relative path as the module name used to import it; src is put on PYTHONPATH, so it goes. Empty when the
// name cannot be imported.
QString moduleName(QString relative) {
    static const QRegularExpression valid(QStringLiteral(R"(^[A-Za-z_]\w*(\.[A-Za-z_]\w*)*$)"));
    relative.chop(QLatin1StringView(kPythonSuffix).size());
    if (relative.startsWith(QLatin1StringView(kSourceFolder))) {
        relative = relative.mid(QLatin1StringView(kSourceFolder).size());
    }
    if (relative.endsWith(QLatin1StringView(kPackageInit))) {
        relative.chop(QLatin1StringView(kPackageInit).size());
    }
    relative.replace(u'/', u'.');
    return valid.match(relative).hasMatch() ? relative : QString();
}

RunConfig djangoConfig(const QString& relative, const QString& text) {
    static const QRegularExpression settings(
        QStringLiteral(R"re(DJANGO_SETTINGS_MODULE["']\s*,\s*["']([\w.]+)["'])re"));
    RunConfig config = frameworkTemplate(Kind::DjangoServer);
    config.target = relative;
    const QString folder = QFileInfo(relative).path();
    if (folder != QStringLiteral(".")) {
        config.workingDirectory = folder;
    }
    config.settingsModule = settings.match(text).captured(1);
    return config;
}

// 模組層級的 app = Flask(...)；只在工廠函式裡建立時回傳空字串（Flask 會自己找 create_app）。
// A module-level app = Flask(...); an empty name when it is only created inside a factory (Flask finds
// create_app itself).
std::optional<QString> flaskApp(const QString& text) {
    static const QRegularExpression assigned(
        QStringLiteral(R"(^([A-Za-z_]\w*)\s*(?::[^=\n]+)?=\s*(?:flask\.)?Flask\s*\()"), QRegularExpression::MultilineOption);
    static const QRegularExpression created(QStringLiteral(R"(\bFlask\s*\(\s*(?:import_name\s*=\s*)?__name__)"));
    if (!text.contains(QStringLiteral("Flask"))) {
        return std::nullopt;
    }
    if (const auto match = assigned.match(text); match.hasMatch()) {
        return match.captured(1);
    }
    return created.match(text).hasMatch() ? std::optional<QString>(QString()) : std::nullopt;
}

std::optional<QString> fastApiApp(const QString& text) {
    static const QRegularExpression assigned(
        QStringLiteral(R"(^([A-Za-z_]\w*)\s*(?::[^=\n]+)?=\s*(?:fastapi\.)?FastAPI\s*\()"), QRegularExpression::MultilineOption);
    if (!text.contains(QStringLiteral("FastAPI"))) {
        return std::nullopt;
    }
    const auto match = assigned.match(text);
    return match.hasMatch() ? std::optional<QString>(match.captured(1)) : std::nullopt;
}

void scanPythonFile(ScanState& state, const QFileInfo& file) {
    QFile handle(file.filePath());
    if (!handle.open(QIODevice::ReadOnly)) {
        return;
    }
    const QString text = QString::fromUtf8(handle.read(kScanFileBytes));
    const QString relative = QDir(state.root).relativeFilePath(file.filePath());
    if (file.fileName() == QLatin1StringView(kManageScript)) {
        if (!state.django && text.contains(QStringLiteral("django"))) {
            state.django = djangoConfig(relative, text);
        }
        return;
    }
    const QString module = moduleName(relative);
    if (module.isEmpty()) {
        return;
    }
    if (state.flask.size() < kAppLimit) {
        if (const auto app = flaskApp(text)) {
            RunConfig config = frameworkTemplate(Kind::Flask);
            config.name = QStringLiteral("Flask (%1)").arg(relative);
            config.target = app->isEmpty() || *app == QStringLiteral("app") ? module : module + u':' + *app;
            state.flask.append(config);
        }
    }
    if (state.fastApi.size() < kAppLimit) {
        if (const auto app = fastApiApp(text)) {
            RunConfig config = frameworkTemplate(Kind::FastApi);
            config.target = module + u':' + *app;
            config.name = QStringLiteral("FastAPI (%1)").arg(config.target);
            state.fastApi.append(config);
        }
    }
}

void scanFolder(ScanState& state, const QString& folder, int depth) {
    const QDir dir(folder);
    const auto files = dir.entryInfoList({QStringLiteral("*.py")}, QDir::Files | QDir::NoSymLinks | QDir::Readable, QDir::Name);
    for (const QFileInfo& file : files) {
        if (state.stopped()) {
            return;
        }
        if (++state.files > kScanFileLimit) {
            state.limited = true;
            return;
        }
        scanPythonFile(state, file);
    }
    if (depth >= kScanDepth) {
        return;
    }
    for (const QFileInfo& child : dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks, QDir::Name)) {
        if (state.stopped()) {
            return;
        }
        if (!skippedFolder(child)) {
            scanFolder(state, child.filePath(), depth + 1);
        }
    }
}

}  // namespace

FrameworkScan detectWebFrameworks(const QString& root, const std::atomic_bool* cancel) {
    FrameworkScan scan;
    if (root.isEmpty() || !QFileInfo(root).isDir()) {
        return scan;
    }
    ScanState state;
    state.root = root;
    state.cancel = cancel;
    scanFolder(state, root, 0);
    if (cancel != nullptr && cancel->load()) {
        return {};
    }
    if (state.django) {
        scan.configs.append(*state.django);
    }
    scan.configs << state.flask << state.fastApi;
    scan.limited = state.limited;
    return scan;
}

namespace {

// 參數加回一行：有空白的用雙引號包起來，QProcess::splitCommand 會再拆回同樣的參數。
// Join arguments back into one line, quoting those with spaces, so QProcess::splitCommand splits them the same.
QString joinArguments(const QStringList& arguments) {
    QStringList quoted;
    for (const QString& argument : arguments) {
        quoted.append(argument.contains(u' ') ? u'"' + argument + u'"' : argument);
    }
    return quoted.join(u' ');
}

// 「python -m uvicorn main:app --reload --host h --port p」拆成目標、位址與其餘參數。
// Split "python -m uvicorn main:app --reload --host h --port p" into the target, the address and the rest.
void readUvicornParameters(const QString& parameters, RunConfig& config) {
    const QStringList tokens = QProcess::splitCommand(parameters);
    QStringList rest;
    bool reload = false;
    for (qsizetype i = 0; i < tokens.size(); ++i) {
        const QString& token = tokens.at(i);
        if (token == QStringLiteral("--reload")) {
            reload = true;
        } else if (token == QStringLiteral("--host") && i + 1 < tokens.size()) {
            config.host = tokens.at(++i);
        } else if (token == QStringLiteral("--port") && i + 1 < tokens.size()) {
            config.port = tokens.at(++i).toInt();
        } else if (token.startsWith(QStringLiteral("--host="))) {
            config.host = token.section(u'=', 1);
        } else if (token.startsWith(QStringLiteral("--port="))) {
            config.port = token.section(u'=', 1).toInt();
        } else if (config.target.isEmpty() && !token.startsWith(u'-')) {
            config.target = token;
        } else {
            rest.append(token);
        }
    }
    config.noReload = !reload;
    config.parameters = joinArguments(rest);
}

// 取出某個環境變數（找到時從清單移除）/ Take one variable out of the list (removed when found).
QString takeVariable(QStringList& environment, const char* name) {
    const QString prefix = QString::fromLatin1(name) + u'=';
    for (qsizetype i = 0; i < environment.size(); ++i) {
        if (environment.at(i).startsWith(prefix)) {
            return environment.takeAt(i).mid(prefix.size());
        }
    }
    return {};
}

void readDjangoServer(const std::function<QString(const char*)>& option, QStringList environment, RunConfig& config) {
    config.kind = Kind::DjangoServer;
    config.target.clear();
    config.host = option("host");
    config.port = option("port").toInt();
    config.parameters = option("additionalOptions");
    config.noReload = option("runNoReload") == QStringLiteral("true");
    config.settingsModule = takeVariable(environment, kSettingsVariable);
    config.environment = environment.join(u';');
    const QString custom = option("customRunCommand").trimmed();
    // 自訂指令（例如 runserver_plus）改成 manage.py 工作，位址照樣放最後。
    // A custom command (runserver_plus, say) becomes a manage.py task with the address still last.
    if (option("useCustomRunCommand") == QStringLiteral("true") && !custom.isEmpty() && custom != QStringLiteral("runserver")) {
        QStringList parts{custom, config.parameters.trimmed(), djangoAddress(frameworkHost(config), frameworkPort(config))};
        parts.removeAll(QString());
        config.kind = Kind::DjangoManage;
        config.parameters = parts.join(u' ');
    }
}

void readFlaskServer(const std::function<QString(const char*)>& option, QStringList environment, RunConfig& config) {
    config.kind = Kind::Flask;
    config.target = option("target");
    config.parameters = option("additionalOptions");
    const QString debug = takeVariable(environment, kFlaskDebugVariable);
    config.frameworkDebug = option("flaskDebug") == QStringLiteral("true") || debug == QStringLiteral("1")
                            || debug.compare(QStringLiteral("true"), Qt::CaseInsensitive) == 0;
    config.environment = environment.join(u';');
}

}  // namespace

bool applyPyCharmFramework(const QString& type, const std::function<QString(const char*)>& option,
                           const QStringList& environment, const QString& projectRoot, RunConfig& config) {
    if (type == QStringLiteral("Python.DjangoServer")) {
        readDjangoServer(option, environment, config);
        return true;
    }
    if (type == QStringLiteral("Python.FlaskServer")) {
        readFlaskServer(option, environment, config);
        return true;
    }
    if (type == QStringLiteral("Python.FastAPI")) {
        // PyCharm 的 FastAPI 設定只記應用程式檔；模組名稱由相對路徑換算，應用物件照慣例是 app。
        // PyCharm's FastAPI configuration records only the application file; the module comes from its relative
        // path and the object is app by convention.
        const QString file = option("file");
        const QString module = file.isEmpty() ? QString() : moduleName(QDir(projectRoot).relativeFilePath(file));
        if (module.isEmpty()) {
            return false;
        }
        config.kind = Kind::FastApi;
        config.target = module + QStringLiteral(":app");
        config.parameters = option("additionalOptions");
        return true;
    }
    const bool uvicorn = type == QStringLiteral("PythonConfigurationType") && option("MODULE_MODE") == QStringLiteral("true")
                         && option("SCRIPT_NAME") == QStringLiteral("uvicorn");
    if (!uvicorn) {
        return false;
    }
    config.kind = Kind::FastApi;
    config.target.clear();
    readUvicornParameters(option("PARAMETERS"), config);
    return true;
}

}  // namespace je
