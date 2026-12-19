#include "core/Requirements.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

namespace {

je::InstalledPackages installedSample() {
    je::InstalledPackages installed;
    installed.versions = {{"requests", "2.31.0"}, {"pyyaml", "6.0.1"}, {"torch", "2.1.0+cu118"}, {"black", "24.1.0"}};
    installed.names = {{"requests", "requests"}, {"pyyaml", "PyYAML"}, {"torch", "torch"}, {"black", "black"}};
    installed.environment = {{"python_version", "3.12"}, {"python_full_version", "3.12.1"}, {"sys_platform", "win32"},
                             {"platform_system", "Windows"}, {"os_name", "nt"}};
    installed.modules = {{"yaml", {"PyYAML"}}, {"requests", {"requests"}}, {"_black_version", {"black"}}};
    return installed;
}

bool writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

}  // namespace

class TestRequirements : public QObject {
    Q_OBJECT

private slots:
    void filesAreRecognised() {
        QCOMPARE(je::requirementsKindForPath("C:/p/requirements.txt"), je::RequirementsKind::Text);
        QCOMPARE(je::requirementsKindForPath("C:/p/requirements-dev.txt"), je::RequirementsKind::Text);
        QCOMPARE(je::requirementsKindForPath("C:/p/requirements.in"), je::RequirementsKind::Text);
        QCOMPARE(je::requirementsKindForPath("C:/p/requirements/base.txt"), je::RequirementsKind::Text);
        QCOMPARE(je::requirementsKindForPath("C:/p/pyproject.toml"), je::RequirementsKind::Pyproject);
        QCOMPARE(je::requirementsKindForPath("C:/p/MANIFEST.in"), je::RequirementsKind::None);
        QCOMPARE(je::requirementsKindForPath("C:/p/notes.txt"), je::RequirementsKind::None);
    }

    void requirementsAreParsed() {
        const auto full = je::parseRequirement("Django_Rest.Framework [socks, security] (>= 3.0 , <4) ; python_version < '3.9'");
        QVERIFY(full.has_value());
        QCOMPARE(full->name, QString("Django_Rest.Framework"));
        QCOMPARE(full->key, QString("django-rest-framework"));
        QCOMPARE(full->extras, (QStringList{"socks", "security"}));
        QCOMPARE(full->specifier, QString(">=3.0,<4"));
        QCOMPARE(full->marker, QString("python_version < '3.9'"));
        QCOMPARE(full->installSpec(), QString("Django_Rest.Framework[socks,security]>=3.0,<4"));
        const auto url = je::parseRequirement("pkg @ https://example.com/pkg-1.0.whl ; os_name == 'nt'");
        QVERIFY(url.has_value());
        QCOMPARE(url->url, QString("https://example.com/pkg-1.0.whl"));
        QCOMPARE(url->marker, QString("os_name == 'nt'"));
        QCOMPARE(url->installSpec(), QString("pkg @ https://example.com/pkg-1.0.whl"));
        QVERIFY(!je::parseRequirement("requests >> 2").has_value());
        QVERIFY(!je::parseRequirement("-e .").has_value());
    }

    void requirementsFilesSkipWhatPipSkips() {
        const QString text = "# comment\n"
                             "requests>=2.0  # trailing comment\n"
                             "-r dev.txt\n"
                             "--requirement=extra.txt\n"
                             "-e git+https://example.com/x.git#egg=x\n"
                             "--index-url https://pypi.org/simple\n"
                             "./local/package\n"
                             "https://example.com/archive.zip\n"
                             "dist/thing-1.0-py3-none-any.whl\n"
                             "numpy==1.26.4 \\\n"
                             "    --hash=sha256:abc\n"
                             "  PyYAML\r\n"
                             "attrs; python_version >= '3.8'\n";
        const je::ParsedRequirements parsed = je::parseRequirementsText(text);
        QCOMPARE(parsed.includes, (QStringList{"dev.txt", "extra.txt"}));
        QCOMPARE(parsed.requirements.size(), 4);
        QCOMPARE(parsed.requirements[0].key, QString("requests"));
        QCOMPARE(parsed.requirements[0].line, 1);
        QCOMPARE(parsed.requirements[0].column, 0);
        QCOMPARE(parsed.requirements[0].length, int(QString("requests>=2.0").size()));
        QCOMPARE(parsed.requirements[1].key, QString("numpy"));
        QCOMPARE(parsed.requirements[1].specifier, QString("==1.26.4"));
        QCOMPARE(parsed.requirements[1].line, 9);
        QCOMPARE(parsed.requirements[2].name, QString("PyYAML"));
        QCOMPARE(parsed.requirements[2].line, 11);
        QCOMPARE(parsed.requirements[2].column, 2);
        QCOMPARE(parsed.requirements[3].marker, QString("python_version >= '3.8'"));
    }

    void pyprojectDependenciesAreFound() {
        const QString text = "[build-system]\n"
                             "requires = [\"setuptools>=61\"]\n"
                             "[project]\n"
                             "name = \"demo\"\n"
                             "description = \"\"\"\n"
                             "dependencies = [\"fake\"]\n"
                             "\"\"\"\n"
                             "classifiers = [\n"
                             "    \"Programming Language :: Python\",\n"
                             "]\n"
                             "dependencies = [\n"
                             "    \"requests>=2.0\",  # http\n"
                             "    'click',\n"
                             "]\n"
                             "[project.optional-dependencies]\n"
                             "dev = [\"pytest>=8; python_version >= '3.9'\"]\n"
                             "[tool.other]\n"
                             "dependencies = [\"not-this\"]\n";
        const QList<je::Requirement> found = je::parsePyprojectDependencies(text);
        QCOMPARE(found.size(), 3);
        QCOMPARE(found[0].key, QString("requests"));
        QCOMPARE(found[0].line, 11);
        QCOMPARE(found[0].column, 5);
        QCOMPARE(found[0].length, int(QString("requests>=2.0").size()));
        QCOMPARE(found[1].key, QString("click"));
        QCOMPARE(found[2].key, QString("pytest"));
        QCOMPARE(found[2].line, 15);
    }

    void includesStayInsideTheProject() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QDir root(dir.path());
        QVERIFY(root.mkpath("project/reqs"));
        QVERIFY(writeFile(root.filePath("project/reqs/dev.txt"), "pytest\n-r nested.txt\n"));
        QVERIFY(writeFile(root.filePath("outside.txt"), "evil\n"));
        const QString file = root.filePath("project/requirements.txt");
        const QList<je::Requirement> found =
            je::readIncludedRequirements(file, {"reqs/dev.txt", "../outside.txt", "missing.txt"}, root.filePath("project"));
        QCOMPARE(found.size(), 1);
        QCOMPARE(found[0].key, QString("pytest"));
        QCOMPARE(found[0].line, -1);
    }

    void versionClausesFollowPep440() {
        bool ok = false;
        QCOMPARE(je::parseVersionSpecifiers(">=1.0, <2.0", &ok).size(), 2);
        QVERIFY(ok);
        je::parseVersionSpecifiers(">=1.0,,", &ok);
        QVERIFY(!ok);
        const auto satisfies = [](const QString& version, const QString& specifier) {
            return je::versionSatisfies(version, je::parseVersionSpecifiers(specifier));
        };
        QVERIFY(satisfies("2.31.0", ">=2.0,<3"));
        QVERIFY(!satisfies("1.9", ">=2.0"));
        QVERIFY(satisfies("1.0.0", "==1.0"));
        QVERIFY(satisfies("1.4.2", "==1.4.*"));
        QVERIFY(!satisfies("1.5", "==1.4.*"));
        QVERIFY(satisfies("1.5", "!=1.4.*"));
        QVERIFY(satisfies("2.2.1", "~=2.2"));
        QVERIFY(!satisfies("3.0", "~=2.2"));
        QVERIFY(satisfies("1.4.9", "~=1.4.5"));
        QVERIFY(!satisfies("1.5.0", "~=1.4.5"));
        QVERIFY(!satisfies("2.0rc1", "<2.0"));
        QVERIFY(satisfies("2.0rc1", ">=1.0"));
        QVERIFY(satisfies("1.0b2", "<1.0rc1"));
        QVERIFY(!satisfies("1.7.post1", ">1.7"));
        QVERIFY(satisfies("1.7.1", ">1.7"));
        QVERIFY(satisfies("2.1.0+cu118", "==2.1.0"));
        QVERIFY(!satisfies("2.1.0+cu118", "==2.1.0+cu121"));
        QVERIFY(!satisfies("1.0.dev1", "<1.0"));
        QVERIFY(satisfies("0.9.dev1", "<1.0"));
        QVERIFY(satisfies("1.0.post2", ">=1.0"));
        QVERIFY(satisfies("foo", "===foo"));
        QVERIFY(satisfies("anything", ""));
    }

    void markersAreEvaluated() {
        const je::MarkerEnvironment environment{{"python_version", "3.12"},
                                                {"sys_platform", "win32"},
                                                {"platform_system", "Windows"},
                                                {"os_name", "nt"}};
        QVERIFY(je::evaluateMarker("python_version >= '3.8'", environment));
        QVERIFY(!je::evaluateMarker("python_version < \"3.10\"", environment));
        QVERIFY(je::evaluateMarker("sys_platform == 'win32' and os_name == 'nt'", environment));
        QVERIFY(!je::evaluateMarker("sys_platform == 'linux' or platform_system == 'Darwin'", environment));
        QVERIFY(je::evaluateMarker("(sys_platform == 'linux' or os_name == 'nt') and python_version > '3.9'", environment));
        QVERIFY(je::evaluateMarker("'3.8' <= python_version", environment));
        QVERIFY(je::evaluateMarker("sys_platform not in 'linux darwin'", environment));
        QVERIFY(!je::evaluateMarker("sys_platform in 'linux darwin'", environment));
        QVERIFY(je::evaluateMarker("os.name == 'nt'", environment));
        // 不認得的變數或解析失敗都當作符合 / Unknown variables and parse failures count as satisfied.
        QVERIFY(je::evaluateMarker("extra == 'dev'", environment));
        QVERIFY(je::evaluateMarker("platform_machine == 'arm64'", environment));
        QVERIFY(je::evaluateMarker("python_version >< 'x'", environment));
        QVERIFY(je::evaluateMarker("", environment));
    }

    void unsatisfiedRequirementsAreReported() {
        const je::InstalledPackages installed = installedSample();
        const je::ParsedRequirements parsed = je::parseRequirementsText("requests>=3\n"
                                                                        "pyyaml\n"
                                                                        "flask\n"
                                                                        "colorama; sys_platform == 'linux'\n"
                                                                        "torch==2.1.0\n"
                                                                        "black @ https://example.com/black.whl\n"
                                                                        "missing-but-ignored\n");
        const auto problems = je::unsatisfiedRequirements(parsed.requirements, installed, {"missing-but-ignored"});
        QCOMPARE(problems.size(), 2);
        QCOMPARE(problems[0].requirement.key, QString("requests"));
        QCOMPARE(problems[0].installed, QString("2.31.0"));
        QCOMPARE(problems[1].requirement.key, QString("flask"));
        QVERIFY(problems[1].installed.isEmpty());
    }

    void installedPackagesAreParsed() {
        QVERIFY(!je::parseInstalledPackages("no marker").has_value());
        const QByteArray output = "noise from sitecustomize\r\nJEDITOR-PACKAGES\r\n"
                                  "{\"versions\": {\"PyYAML\": \"6.0.1\", \"pyyaml\": \"5.0\"}, "
                                  "\"environment\": {\"python_version\": \"3.12\"}, \"modules\": {\"yaml\": [\"PyYAML\"]}}";
        const auto installed = je::parseInstalledPackages(output);
        QVERIFY(installed.has_value());
        QCOMPARE(installed->versions.size(), 1);
        QVERIFY(installed->versions.value("pyyaml") == "6.0.1" || installed->versions.value("pyyaml") == "5.0");
        QCOMPARE(installed->environment.value("python_version"), QString("3.12"));
        QCOMPARE(installed->modules.value("yaml"), QStringList{"PyYAML"});
        const QStringList command = je::installedPackagesCommand("py.exe", true);
        QCOMPARE(command.first(), QString("py.exe"));
        QCOMPARE(command.last(), QString("modules"));
        QVERIFY(!je::installedPackagesCommand("py.exe", false).contains("modules"));
    }

    void requirementLinesFollowThePolicy() {
        QCOMPARE(je::requirementLine("requests", "2.31.0", je::VersionPolicy::Exact), QString("requests==2.31.0"));
        QCOMPARE(je::requirementLine("requests", "2.31.0", je::VersionPolicy::Minimum), QString("requests>=2.31.0"));
        QCOMPARE(je::requirementLine("requests", "2.31.0", je::VersionPolicy::Compatible), QString("requests~=2.31.0"));
        QCOMPARE(je::requirementLine("requests", "2.31.0", je::VersionPolicy::None), QString("requests"));
        QCOMPARE(je::requirementLine("torch", "2.1.0+cu118", je::VersionPolicy::Exact), QString("torch==2.1.0+cu118"));
        QCOMPARE(je::requirementLine("torch", "2.1.0+cu118", je::VersionPolicy::Minimum), QString("torch>=2.1.0"));
        // ~= 至少要兩段 / ~= needs at least two release segments.
        QCOMPARE(je::requirementLine("pkg", "5", je::VersionPolicy::Compatible), QString("pkg>=5"));
    }

    void syncUpdatesKeepsAndRemoves() {
        const QList<je::PackageInfo> used{{"requests", "2.31.0"}, {"PyYAML", "6.0.1"}, {"black", "24.1.0"}};
        const QString existing = "# project requirements\n"
                                 "requests[socks]>=2.0; python_version >= '3.8'  # http\n"
                                 "pyyaml==5.0\n"
                                 "flask==3.0\n"
                                 "-r dev.txt\n"
                                 "\n";
        je::SyncOptions options;
        options.policy = je::VersionPolicy::Exact;
        options.keepExisting = true;
        options.removeUnused = false;
        QCOMPARE(je::syncRequirementsText(existing, used, options),
                 QString("# project requirements\n"
                         "requests[socks]>=2.0; python_version >= '3.8'  # http\n"
                         "pyyaml==6.0.1\n"
                         "flask==3.0\n"
                         "-r dev.txt\n"
                         "black==24.1.0\n"));
        options.keepExisting = false;
        options.removeUnused = true;
        options.policy = je::VersionPolicy::Minimum;
        QCOMPARE(je::syncRequirementsText(existing, used, options),
                 QString("# project requirements\n"
                         "requests[socks]>=2.31.0; python_version >= '3.8' # http\n"
                         "pyyaml>=6.0.1\n"
                         "-r dev.txt\n"
                         "black>=24.1.0\n"));
        QCOMPARE(je::syncRequirementsText({}, used, {je::VersionPolicy::None, false, true}), QString("black\nPyYAML\nrequests\n"));
        QCOMPARE(je::syncRequirementsText({}, {}, {}), QString());
    }

    void importsMapToDistributions() {
        const QString source = "\"\"\"Docstring\n"
                               "import fake_in_docstring\n"
                               "\"\"\"\n"
                               "import os, requests as r\n"
                               "import yaml.loader\n"
                               "from black import format_str\n"
                               "from . import sibling\n"
                               "from .pkg import thing\n"
                               "from mypackage.sub import helper  # local\n"
                               "    import json\n";
        const QSet<QString> imports = je::importedTopLevelModules(source);
        QCOMPARE(imports, (QSet<QString>{"os", "requests", "yaml", "black", "mypackage", "json"}));
        const QSet<QString> local = je::localModuleNames({"mypackage/__init__.py", "src/other/x.py", "main.py"});
        QCOMPARE(local, (QSet<QString>{"mypackage", "other", "main"}));
        QSet<QString> external = imports;
        external.subtract(local);
        const QList<je::PackageInfo> used = je::usedDistributions(external, installedSample());
        // black 不在對照表裡，靠名稱找到；os 與 json 是標準函式庫 / black is not in the map and is found by name;
        // os and json are the standard library.
        QCOMPARE(used, (QList<je::PackageInfo>{{"black", "24.1.0"}, {"PyYAML", "6.0.1"}, {"requests", "2.31.0"}}));
    }
};

QTEST_GUILESS_MAIN(TestRequirements)
#include "test_requirements.moc"
