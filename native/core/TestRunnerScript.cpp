#include "core/TestRunnerScript.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>

namespace je {

namespace {

const char kRunnerSource[] = R"py(# JEditor Native test runner: runs unittest or doctest and writes JUnit XML like pytest.
import doctest
import importlib
import inspect
import os
import sys
import time
import unittest
import xml.etree.ElementTree as ElementTree


def parse_arguments(argv):
    mode, junit, targets, skip = "unittest", None, [], False
    for argument in argv:
        if skip:
            skip = False
        elif argument == "-o":
            skip = True
        elif argument.startswith("--junitxml="):
            junit = argument.split("=", 1)[1]
        elif argument.startswith("--jeditor-targets="):
            with open(argument.split("=", 1)[1], encoding="utf-8", newline="") as stream:
                targets.extend(stream.read().split("\0"))
        elif argument.startswith("--mode="):
            mode = argument.split("=", 1)[1]
        else:
            targets.append(argument)
    return mode, junit, targets


def module_name(path):
    relative = os.path.relpath(os.path.abspath(path), os.getcwd()).replace("\\", "/")
    if relative.endswith(".py"):
        relative = relative[:-3]
    if relative.endswith("/__init__"):
        relative = relative[: -len("/__init__")]
    return relative.strip("/").replace("/", ".")


def unittest_suite(targets):
    loader = unittest.TestLoader()
    if not targets:
        return loader.discover(".", top_level_dir=".")
    suite = unittest.TestSuite()
    for target in targets:
        path, _, rest = target.partition("::")
        if os.path.isdir(path):
            suite.addTests(loader.discover(path, top_level_dir="."))
            continue
        looks_like_path = path.endswith(".py") or "/" in path or "\\" in path
        name = module_name(path) if looks_like_path else path
        if rest:
            name += "." + rest.replace("::", ".")
        suite.addTests(loader.loadTestsFromName(name))
    return suite


def doctest_suite(targets):
    suite = unittest.TestSuite()
    for target in targets or ["."]:
        if os.path.isdir(target):
            for root, _, files in os.walk(target):
                for name in files:
                    if name.endswith(".py"):
                        suite.addTests(module_doctests(os.path.join(root, name)))
        elif target.endswith(".py"):
            suite.addTests(module_doctests(target))
        else:
            suite.addTests(doctest.DocFileSuite(target, module_relative=False))
    return suite


def module_doctests(path):
    try:
        return doctest.DocTestSuite(importlib.import_module(module_name(path)))
    except ValueError:
        return unittest.TestSuite()


class RecordingResult(unittest.TextTestResult):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.records = []
        self._started = 0.0

    def startTest(self, test):
        self._started = time.perf_counter()
        super().startTest(test)

    def _record(self, test, outcome, detail=""):
        self.records.append((test, outcome, detail, time.perf_counter() - self._started))

    def addSuccess(self, test):
        super().addSuccess(test)
        self._record(test, "passed")

    def addFailure(self, test, err):
        super().addFailure(test, err)
        self._record(test, "failure", self._exc_info_to_string(err, test))

    def addError(self, test, err):
        super().addError(test, err)
        self._record(test, "error", self._exc_info_to_string(err, test))

    def addSkip(self, test, reason):
        super().addSkip(test, reason)
        self._record(test, "skipped", reason)

    def addExpectedFailure(self, test, err):
        super().addExpectedFailure(test, err)
        self._record(test, "passed")

    def addUnexpectedSuccess(self, test):
        super().addUnexpectedSuccess(test)
        self._record(test, "failure", "unexpected success")


def location(test):
    if isinstance(test, doctest.DocTestCase):
        example = test._dt_test
        return example.filename, (example.lineno or 0), example.name
    method = getattr(test, getattr(test, "_testMethodName", ""), None)
    try:
        return inspect.getsourcefile(method), inspect.getsourcelines(method)[1] - 1, None
    except (TypeError, OSError):
        return None, None, None


def write_junit(path, records):
    suite = ElementTree.Element("testsuite", name="unittest", tests=str(len(records)))
    for test, outcome, detail, seconds in records:
        filename, line, doctest_name = location(test)
        relative = os.path.relpath(filename, os.getcwd()).replace("\\", "/") if filename else ""
        class_path = type(test).__module__ + "." + type(test).__qualname__
        name = getattr(test, "_testMethodName", str(test))
        if doctest_name:
            class_path, name = module_name(relative) if relative else "doctest", doctest_name
        case = ElementTree.SubElement(suite, "testcase", classname=class_path, name=name,
                                      file=relative, time="%.3f" % seconds)
        if line is not None:
            case.set("line", str(line))
        if outcome != "passed":
            tag = "skipped" if outcome == "skipped" else outcome
            message = detail.strip().splitlines()[-1] if detail.strip() else outcome
            ElementTree.SubElement(case, tag, message=message).text = detail
    ElementTree.ElementTree(suite).write(path, encoding="utf-8", xml_declaration=True)


def main():
    mode, junit, targets = parse_arguments(sys.argv[1:])
    sys.path.insert(0, os.getcwd())
    suite = doctest_suite(targets) if mode == "doctest" else unittest_suite(targets)
    runner = unittest.TextTestRunner(stream=sys.stdout, verbosity=2, resultclass=RecordingResult)
    result = runner.run(suite)
    if junit:
        write_junit(junit, result.records)
    return 0 if result.wasSuccessful() else 1


if __name__ == "__main__":
    sys.exit(main())
)py";

}  // namespace

const char* testRunnerSource() {
    return kRunnerSource;
}

QString testRunnerPath() {
    return QDir::temp().filePath(QStringLiteral("jeditor-native-runner/") + QLatin1StringView(kTestRunnerFileName));
}

QString ensureTestRunner() {
    const QString path = testRunnerPath();
    QDir().mkpath(QFileInfo(path).absolutePath());
    const QByteArray source(kRunnerSource);
    QFile existing(path);
    if (existing.open(QIODevice::ReadOnly) && existing.readAll() == source) {
        return path;
    }
    existing.close();
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(source) != source.size() || !file.commit()) {
        return {};
    }
    return path;
}

bool interpreterHasPackage(const QString& python, const QString& package) {
    // 只有指令名稱（例如 python）時先在 PATH 上找到實際的直譯器，否則目錄會變成目前目錄而永遠找不到套件。
    // A bare command such as python is resolved on PATH first; otherwise its folder would be the current one and
    // the package would always look missing.
    const bool bare = !python.contains(u'/') && !python.contains(u'\\');
    const QString resolved = bare ? QStandardPaths::findExecutable(python) : QString();
    const QDir binDir = QFileInfo(resolved.isEmpty() ? python : resolved).absoluteDir();
    // 虛擬環境：<venv>/Scripts/python.exe 與 <venv>/Lib/site-packages；一般安裝：<prefix>/Lib/site-packages
    // A venv: <venv>/Scripts/python.exe with <venv>/Lib/site-packages; an install: <prefix>/Lib/site-packages.
    QStringList sites{binDir.filePath(QStringLiteral("../Lib/site-packages")), binDir.filePath(QStringLiteral("Lib/site-packages"))};
    // POSIX 的虛擬環境與安裝放在 <prefix>/lib/pythonX.Y/site-packages
    // POSIX venvs and installs keep packages in <prefix>/lib/pythonX.Y/site-packages.
    const QDir lib(binDir.filePath(QStringLiteral("../lib")));
    for (const QString& version : lib.entryList({QStringLiteral("python3*")}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        sites.append(lib.filePath(version + QStringLiteral("/site-packages")));
    }
    for (const QString& sitePackages : std::as_const(sites)) {
        const QDir site(sitePackages);
        if (QFileInfo(site.filePath(package)).isDir() || QFileInfo(site.filePath(package + QStringLiteral(".py"))).isFile()) {
            return true;
        }
    }
    return false;
}

}  // namespace je
