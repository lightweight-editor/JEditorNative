#include "syntax/PytestFixtures.h"

#include "core/NavigationPreview.h"
#include "syntax/PythonIntentions.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMutexLocker>
#include <QRegularExpression>

#include <utility>

namespace je {

namespace {

constexpr int kMaxCachedFiles = 4000;
constexpr int kMaxConftestLevels = 32;
constexpr int kMaxScannedFiles = 20000;
constexpr qsizetype kMaxUsages = 2000;
constexpr qsizetype kMaxParsedChars = 1024 * 1024;

QString tr(const char* text) {
    return QCoreApplication::translate("PytestFixtures", text);
}

struct BuiltinRow {
    const char* name;
    const char* scope;
    const char* returns;
    const char* doc;
};

// pytest 內建 fixture 的說明取自 pytest 自己的 docstring（英文，和語言伺服器顯示的程式庫說明一樣不翻譯）
// The built-in fixtures' docs come from pytest's own docstrings (English, untranslated like library docs from the
// language server).
constexpr BuiltinRow kBuiltins[] = {
    {"tmp_path", "function", "pathlib.Path",
     "Return a temporary directory (as pathlib.Path) unique to each test function invocation, created as a sub "
     "directory of the base temporary directory."},
    {"tmp_path_factory", "session", "pytest.TempPathFactory",
     "Return a pytest.TempPathFactory instance for the test session, to create temporary directories from any scope."},
    {"monkeypatch", "function", "pytest.MonkeyPatch",
     "A convenient fixture for monkey-patching: setattr, delattr, setitem, delitem, setenv, delenv, syspath_prepend "
     "and chdir. All modifications are undone after the requesting test or fixture has finished."},
    {"capsys", "function", "pytest.CaptureFixture[str]",
     "Enable text capturing of writes to sys.stdout and sys.stderr. The captured output is available through "
     "capsys.readouterr(), which returns a (out, err) named tuple."},
    {"capfd", "function", "pytest.CaptureFixture[str]",
     "Enable text capturing of writes to file descriptors 1 and 2. The captured output is available through "
     "capfd.readouterr()."},
    {"caplog", "function", "pytest.LogCaptureFixture",
     "Access and control log capturing: caplog.messages, caplog.text, caplog.records, caplog.record_tuples, "
     "caplog.set_level() and caplog.clear()."},
    {"request", "function", "pytest.FixtureRequest",
     "Special fixture providing information about the requesting test or fixture: request.param, request.node, "
     "request.config and request.getfixturevalue()."},
    {"recwarn", "function", "pytest.WarningsRecorder",
     "Return a WarningsRecorder instance that records all warnings emitted by the test function."},
    {"pytestconfig", "session", "pytest.Config", "Session-scoped fixture that returns the session's pytest.Config object."},
    {"cache", "function", "pytest.Cache",
     "Return a cache object that persists state between testing sessions: cache.get(key, default) and "
     "cache.set(key, value)."},
    {"doctest_namespace", "session", "dict[str, Any]",
     "Fixture that returns a dict that will be injected into the namespace of doctests."},
    {"record_property", "function", "Callable[[str, object], None]",
     "Add extra properties to the calling test. They become part of the test report and are available to the "
     "configured reporters, like JUnit XML."},
    {"capsysbinary", "function", "pytest.CaptureFixture[bytes]", "Like capsys, but the captured output is bytes."},
    {"capfdbinary", "function", "pytest.CaptureFixture[bytes]", "Like capfd, but the captured output is bytes."},
    {"capteesys", "function", "pytest.CaptureFixture[str]",
     "Like capsys, but the output is also passed through to the terminal."},
    {"record_xml_attribute", "function", "Callable[[str, object], None]",
     "Add extra XML attributes to the tag of the calling test in the JUnit XML report."},
    {"record_testsuite_property", "session", "Callable[[str, object], None]",
     "Record a new property tag as a child of the root testsuite tag in the JUnit XML report."},
    {"pytester", "function", "pytest.Pytester",
     "Facilities to write test and configuration files, run pytest in isolation and match the output."},
    {"tmpdir", "function", "py.path.local", "Legacy py.path version of tmp_path; prefer tmp_path."},
    {"tmpdir_factory", "session", "pytest.TempdirFactory", "Legacy py.path version of tmp_path_factory."},
    {"testdir", "function", "pytest.Testdir", "Legacy py.path version of pytester; prefer pytester."},
    {"subtests", "function", "pytest.Subtests", "Run parts of a test as subtests: with subtests.test(msg=...)."},
};

// 常見外掛提供的 fixture：一律不警告 / Fixtures from common plugins: never reported.
const QSet<QString>& pluginFixtureNames() {
    static const QSet<QString> names{
        // pytest-mock
        "mocker", "class_mocker", "module_mocker", "package_mocker", "session_mocker",
        // pytest-asyncio、anyio、pytest-trio
        "event_loop", "event_loop_policy", "unused_tcp_port", "unused_tcp_port_factory", "unused_udp_port",
        "unused_udp_port_factory", "anyio_backend", "anyio_backend_name", "anyio_backend_options", "nursery",
        "autojump_clock", "mock_clock",
        // pytest-django、pytest-flask
        "db", "transactional_db", "django_db_reset_sequences", "django_db_serialized_rollback", "django_db_setup",
        "django_db_blocker", "client", "async_client", "admin_client", "admin_user", "django_user_model",
        "django_username_field", "rf", "async_rf", "settings", "live_server", "mailoutbox", "django_assert_num_queries",
        "django_assert_max_num_queries", "django_capture_on_commit_callbacks", "config", "request_ctx",
        // pytest-cov、pytest-xdist、pytest-benchmark
        "cov", "no_cover", "worker_id", "testrun_uid", "benchmark", "benchmark_weave",
        // HTTP 模擬、時間、資料夾、快照、假資料、Qt、aiohttp、pytest-check
        "httpx_mock", "requests_mock", "responses", "freezer", "datadir", "shared_datadir", "original_datadir",
        "snapshot", "faker", "qtbot", "qapp", "qtlog", "qtmodeltester", "aiohttp_client", "aiohttp_server",
        "aiohttp_raw_server", "aiohttp_unused_port", "loop", "check"};
    return names;
}

// 已知的外掛（不提供 fixture 或 fixture 已列在上面）/ Known plugins: no fixtures, or fixtures listed above.
const QSet<QString>& knownPlugins() {
    static const QSet<QString> plugins{
        "mock", "asyncio", "anyio", "trio", "django", "flask", "cov", "xdist", "benchmark", "httpx", "freezegun",
        "freezer", "datadir", "snapshot", "faker", "qt", "aiohttp", "check", "timeout", "randomly", "html", "sugar",
        "order", "ordering", "rerunfailures", "env", "dotenv", "instafail", "repeat", "forked", "runner", "clarity",
        "icdiff", "picked", "testmon", "socket", "mypy", "flake8", "black", "isort", "pylint", "ruff", "metadata",
        "json-report", "md", "emoji", "responses", "subtests"};
    return plugins;
}

// 依賴與設定檔裡提到的 pytest 外掛都認得時為真 / True when every pytest plugin the dependency and config files mention
// is known.
bool pluginsKnown(const QString& root) {
    if (root.isEmpty()) {
        return true;
    }
    const QDir dir(root);
    QStringList files{"pyproject.toml", "setup.cfg", "setup.py", "tox.ini", "pytest.ini", "Pipfile", "environment.yml"};
    files += dir.entryList({QStringLiteral("*requirements*.txt")}, QDir::Files);
    const QRegularExpression plugin(QStringLiteral("(?<![\\w.-])pytest[-_]([A-Za-z0-9][A-Za-z0-9_.-]*)"));
    const QRegularExpression option(QStringLiteral("addopts[^\\n]*\\s-p\\s"));
    for (const QString& name : std::as_const(files)) {
        const QString text = navigationText(dir.filePath(name), {});
        if (option.match(text).hasMatch()) {
            return false;
        }
        for (auto it = plugin.globalMatch(text); it.hasNext();) {
            QString id = it.next().captured(1).toLower().replace(u'_', u'-');
            while (id.endsWith(u'.') || id.endsWith(u'-')) {
                id.chop(1);
            }
            if (!knownPlugins().contains(id) && id != QLatin1String("plugins")) {
                return false;
            }
        }
    }
    return true;
}

void appendModule(PytestScope& scope, const PytestModule& module, bool current) {
    // 同一模組裡後定義的勝出 / Within one module the later definition wins.
    for (auto it = module.fixtures.crbegin(); it != module.fixtures.crend(); ++it) {
        if (current || it->className.isEmpty()) {
            scope.fixtures.append(*it);
        }
    }
    scope.imported.unite(module.imported);
    scope.opaque = scope.opaque || module.opaque;
}

bool sameFixture(const PytestFixture& left, const PytestFixture& right) {
    return left.line == right.line && left.name == right.name && pathKey(left.file) == pathKey(right.file);
}

LspLocation locationOf(const QString& path, const PytestParameter& parameter) {
    const int length = parameter.end - parameter.start;
    return {path, {{parameter.line, parameter.column}, {parameter.line, parameter.column + length}}};
}

// 一個檔案裡解析到 target 的參數 / The parameters in one file that resolve to target.
QList<LspLocation> usagesIn(const PytestFixture& target, const QString& path, const QString& text, const QString& root,
                            const QHash<QString, QString>& buffers, PytestFixtureCache& cache) {
    QList<LspLocation> found;
    const PythonTree tree = parsePython(text);
    if (!tree) {
        return found;
    }
    const PytestScope scope = pytestScope(path, root, readPytestModule(tree.get(), text, path), cache, buffers);
    for (const PytestFunction& function : pytestFunctions(tree.get(), text, path)) {
        if (!function.test && !function.fixture) {
            continue;
        }
        for (const PytestParameter& parameter : function.parameters) {
            if (parameter.name != target.name) {
                continue;
            }
            const auto resolved = resolvePytestFixture(scope, parameter.name, function.className,
                                                       function.fixture ? function.line : -1);
            if (resolved && sameFixture(*resolved, target)) {
                found.append(locationOf(path, parameter));
            }
        }
    }
    return found;
}

}  // namespace

const QList<PytestFixture>& builtinPytestFixtures() {
    static const QList<PytestFixture> fixtures = [] {
        QList<PytestFixture> list;
        for (const BuiltinRow& row : kBuiltins) {
            PytestFixture fixture;
            fixture.name = QString::fromLatin1(row.name);
            fixture.function = fixture.name;
            fixture.scope = QString::fromLatin1(row.scope);
            fixture.decorator = fixture.scope == QLatin1String("function")
                                    ? QStringLiteral("@pytest.fixture")
                                    : QStringLiteral("@pytest.fixture(scope=\"%1\")").arg(fixture.scope);
            fixture.signature = QStringLiteral("def %1() -> %2").arg(fixture.name, QString::fromLatin1(row.returns));
            fixture.doc = QString::fromLatin1(row.doc);
            list.append(fixture);
        }
        return list;
    }();
    return fixtures;
}

QStringList conftestChain(const QString& file, const QString& root) {
    QStringList chain;
    QDir dir = QFileInfo(file).absoluteDir();
    const QString rootKey = pathKey(root);
    // 專案外的檔案只看自己的資料夾 / A file outside the project sees only its own folder.
    const bool inside = !rootKey.isEmpty()
                        && (pathKey(dir.absolutePath()) == rootKey || pathKey(file).startsWith(rootKey + u'/'));
    for (int level = 0; level < kMaxConftestLevels; ++level) {
        const QString candidate = dir.filePath(QStringLiteral("conftest.py"));
        if (QFileInfo(candidate).isFile()) {
            chain.append(QDir::cleanPath(candidate));
        }
        if (!inside || pathKey(dir.absolutePath()) == rootKey || !dir.cdUp()) {
            break;
        }
    }
    return chain;
}

PytestFixtureCache& PytestFixtureCache::shared() {
    static PytestFixtureCache cache;
    return cache;
}

PytestModule PytestFixtureCache::module(const QString& path, const QHash<QString, QString>& buffers) {
    const QString key = pathKey(path);
    const auto buffer = buffers.constFind(key);
    if (buffer != buffers.cend()) {
        return readPytestModule(*buffer, path);
    }
    const QFileInfo info(path);
    if (!info.isFile()) {
        return {};
    }
    const QDateTime modified = info.lastModified();
    const qint64 size = info.size();
    {
        const QMutexLocker lock(&mutex_);
        const auto found = entries_.constFind(key);
        if (found != entries_.cend() && found->modified == modified && found->size == size) {
            return found->module;
        }
    }
    PytestModule parsed = readPytestModule(navigationText(path, {}), path);
    const QMutexLocker lock(&mutex_);
    if (entries_.size() >= kMaxCachedFiles) {
        entries_.clear();
    }
    entries_.insert(key, {modified, size, parsed});
    return parsed;
}

void PytestFixtureCache::clear() {
    const QMutexLocker lock(&mutex_);
    entries_.clear();
}

PytestScope pytestScope(const QString& file, const QString& root, const PytestModule& current, PytestFixtureCache& cache,
                        const QHash<QString, QString>& buffers) {
    PytestScope scope;
    scope.file = file;
    appendModule(scope, current, true);
    const QString own = pathKey(file);
    for (const QString& conftest : conftestChain(file, root)) {
        if (pathKey(conftest) != own) {
            appendModule(scope, cache.module(conftest, buffers), false);
        }
    }
    scope.fixtures += builtinPytestFixtures();
    return scope;
}

std::optional<PytestFixture> resolvePytestFixture(const PytestScope& scope, const QString& name, const QString& className,
                                                  int selfLine) {
    const QString own = pathKey(scope.file);
    const auto excluded = [&](const PytestFixture& fixture) {
        return fixture.name != name || (selfLine >= 0 && fixture.line == selfLine && pathKey(fixture.file) == own);
    };
    if (!className.isEmpty()) {
        for (const PytestFixture& fixture : scope.fixtures) {
            if (fixture.className == className && !excluded(fixture)) {
                return fixture;
            }
        }
    }
    for (const PytestFixture& fixture : scope.fixtures) {
        if (fixture.className.isEmpty() && !excluded(fixture)) {
            return fixture;
        }
    }
    return {};
}

QList<PytestFixture> pytestCandidates(const PytestScope& scope, const QString& className) {
    QList<PytestFixture> candidates;
    QSet<QString> seen;
    for (const bool classPass : {true, false}) {
        for (const PytestFixture& fixture : scope.fixtures) {
            const bool visible = classPass ? !className.isEmpty() && fixture.className == className
                                           : fixture.className.isEmpty();
            if (visible && !seen.contains(fixture.name)) {
                seen.insert(fixture.name);
                candidates.append(fixture);
            }
        }
    }
    return candidates;
}

QString describePytestFixture(const PytestFixture& fixture, const QString& root) {
    QStringList lines{fixture.decorator.isEmpty() ? QStringLiteral("@pytest.fixture") : fixture.decorator,
                      fixture.signature};
    QString facts = tr("Fixture scope: %1").arg(fixture.scope);
    if (fixture.autouse) {
        facts += QStringLiteral(", autouse");
    }
    lines.append(facts);
    if (fixture.isBuiltin()) {
        lines.append(tr("Built-in pytest fixture"));
    } else {
        const QString rootKey = pathKey(root);
        const QString shown = !rootKey.isEmpty() && pathKey(fixture.file).startsWith(rootKey + u'/')
                                  ? QDir(root).relativeFilePath(fixture.file)
                                  : QDir::toNativeSeparators(fixture.file);
        lines.append(tr("Defined in %1:%2").arg(shown).arg(fixture.line + 1));
    }
    if (!fixture.doc.isEmpty()) {
        lines << QString() << fixture.doc;
    }
    return lines.join(u'\n');
}

QList<LspLocation> pytestFixtureUsages(const PytestFixture& target, const QString& root, const QStringList& files,
                                       const QHash<QString, QString>& buffers, PytestFixtureCache& cache,
                                       const std::atomic_bool& cancel) {
    QList<LspLocation> usages;
    const QDir base(root);
    const QString targetKey = pathKey(target.file);
    int scanned = 0;
    for (const QString& relative : files) {
        if (cancel.load(std::memory_order_relaxed) || usages.size() >= kMaxUsages || scanned >= kMaxScannedFiles) {
            break;
        }
        const QString path = QDir::cleanPath(base.filePath(relative));
        // 只有測試檔、conftest.py 與定義所在的檔案會請求 fixture / Only test files, conftest.py files and the defining
        // file request fixtures.
        if (!isPytestTestFile(path) && !isPytestConftest(path) && pathKey(path) != targetKey) {
            continue;
        }
        ++scanned;
        const QString text = navigationText(path, buffers);
        if (text.size() > kMaxParsedChars || !text.contains(target.name)) {
            continue;
        }
        usages += usagesIn(target, path, text, root, buffers, cache);
    }
    return usages.mid(0, kMaxUsages);
}

QList<PytestProblem> unknownPytestFixtures(const QString& text, const QString& file, const QString& root,
                                           PytestFixtureCache& cache) {
    QList<PytestProblem> problems;
    if ((!isPytestTestFile(file) && !isPytestConftest(file)) || text.size() > kMaxParsedChars) {
        return problems;
    }
    const PythonTree tree = parsePython(text);
    if (!tree) {
        return problems;
    }
    const PytestScope scope = pytestScope(file, root, readPytestModule(tree.get(), text, file), cache);
    if (scope.opaque || !pluginsKnown(root)) {
        return problems;
    }
    for (const PytestFunction& function : pytestFunctions(tree.get(), text, file)) {
        if ((!function.test && !function.fixture) || !function.injectable) {
            continue;
        }
        for (const PytestParameter& parameter : function.parameters) {
            if (function.explained.contains(parameter.name) || scope.imported.contains(parameter.name)
                || pluginFixtureNames().contains(parameter.name)
                || resolvePytestFixture(scope, parameter.name, function.className, function.fixture ? function.line : -1)) {
                continue;
            }
            problems.append({parameter.name, parameter.line, parameter.column, parameter.end - parameter.start});
        }
    }
    return problems;
}

}  // namespace je
