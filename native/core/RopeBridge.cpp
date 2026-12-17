#include "core/RopeBridge.h"

#include <QDir>
#include <QJsonDocument>
#include <QPointer>
#include <QProcess>
#include <QSaveFile>

namespace je {

namespace {

// 在專案的直譯器裡執行：從標準輸入讀 JSON 要求，用 rope 算出變更但不寫檔，把依序的檔案操作印成 JSON。
// 用 ropefolder=None，不在使用者的專案裡留下 .ropeproject 資料夾。
// Runs in the project's interpreter: reads a JSON request from standard input, computes the changes
// with rope without writing anything, and prints the ordered file operations as JSON.
// ropefolder=None keeps rope from leaving a .ropeproject folder in the user's project.
const char kHelperSource[] = R"py(# JEditor Native refactoring helper: rope computes the changes, the editor applies them.
import json
import os
import shutil
import sys
import tempfile


def operations(project, changes):
    from rope.base import change as rope_change

    result = []

    def visit(item):
        if isinstance(item, rope_change.ChangeSet):
            for child in item.changes:
                visit(child)
        elif isinstance(item, rope_change.ChangeContents):
            result.append({"op": "write", "path": item.resource.real_path, "text": item.new_contents})
        elif isinstance(item, rope_change.MoveResource):
            result.append({"op": "move", "path": item.resource.real_path, "target": item.new_resource.real_path})
        elif isinstance(item, rope_change.CreateFolder):
            result.append({"op": "mkdir", "path": item.resource.real_path})
        elif isinstance(item, rope_change.CreateResource):
            result.append({"op": "create", "path": item.resource.real_path, "text": ""})
        elif isinstance(item, rope_change.RemoveResource):
            result.append({"op": "remove", "path": item.resource.real_path})

    visit(changes)
    return result


def introduce_field(resource, start, end, name):
    from rope.base.project import Project
    from rope.refactor.extract import ExtractVariable
    from rope.refactor.localtofield import LocalToField

    folder = tempfile.mkdtemp(prefix="jeditor-field-")
    try:
        with open(os.path.join(folder, "module.py"), "w", encoding="utf-8", newline="\n") as handle:
            handle.write(resource.read())
        scratch = Project(folder, ropefolder=None)
        try:
            module = scratch.get_resource("module.py")
            offset = start
            if end > start:
                scratch.do(ExtractVariable(scratch, module, start, end).get_changes(name))
                offset = module.read().index(name + " = ")
            scratch.do(LocalToField(scratch, module, offset).get_changes())
            return [{"op": "write", "path": resource.real_path, "text": module.read()}]
        finally:
            scratch.close()
    finally:
        shutil.rmtree(folder, ignore_errors=True)


def signature_changers(request):
    from rope.refactor import change_signature as signature

    changers = []
    for item in request["extra"].get("changers", []):
        if item["type"] == "remove":
            changers.append(signature.ArgumentRemover(item["index"]))
        elif item["type"] == "add":
            changers.append(signature.ArgumentAdder(item["index"], item["name"], item.get("default") or None,
                                                    item.get("value") or None))
        elif item["type"] == "reorder":
            changers.append(signature.ArgumentReorderer(item["order"]))
    return changers


def build(project, resource, request):
    from rope.base import libutils

    kind, start, end, name = request["kind"], request["start"], request["end"], request["name"]
    similar = bool(request["extra"].get("similar", False))
    if kind in ("extract_method", "extract_variable", "introduce_constant"):
        from rope.refactor.extract import ExtractMethod, ExtractVariable

        factory = ExtractMethod if kind == "extract_method" else ExtractVariable
        return factory(project, resource, start, end).get_changes(name, similar=similar,
                                                                   global_=kind == "introduce_constant")
    if kind == "introduce_parameter":
        from rope.refactor.introduce_parameter import IntroduceParameter

        return IntroduceParameter(project, resource, start).get_changes(name)
    if kind == "inline":
        from rope.refactor.inline import create_inline

        return create_inline(project, resource, start).get_changes()
    if kind in ("signature", "change_signature"):
        from rope.refactor.change_signature import ChangeSignature

        refactoring = ChangeSignature(project, resource, start)
        if kind == "signature":
            return {"name": refactoring.name, "arguments": [[n, d or ""] for n, d in refactoring.get_args()]}
        return refactoring.get_changes(signature_changers(request))
    if kind == "move":
        from rope.refactor.move import create_move

        destination = libutils.path_to_resource(project, request["extra"]["destination"])
        offset = start if start >= 0 else None
        return create_move(project, resource, offset).get_changes(destination)
    if kind == "rename_module":
        from rope.refactor.rename import Rename

        return Rename(project, resource).get_changes(name)
    raise ValueError("unknown refactoring: " + kind)


def method_targets(classes, owner, kind):
    import ast

    if kind == "make_function":
        return []
    if kind == "pull_up":
        if len(owner.bases) == 1 and isinstance(owner.bases[0], ast.Name):
            base = classes.get(owner.bases[0].id)
            if base and base.lineno < owner.lineno:
                return [base]
        raise ValueError("Use a single base class defined earlier in this file.")
    targets = [cls for cls in classes.values()
               if any(isinstance(b, ast.Name) and b.id == owner.name for b in cls.bases)]
    if not targets or any(len(cls.bases) != 1 for cls in targets):
        raise ValueError("Use direct, single-inheritance subclasses in this file.")
    return targets


def check_method(method, classes, table):
    import ast

    if method.decorator_list or method.name.startswith("__") or getattr(method, "type_params", []):
        raise ValueError("Select an ordinary undecorated method.")
    for default in method.args.defaults + method.args.kw_defaults:
        if default is not None and not isinstance(default, ast.Constant):
            raise ValueError("Moving this method could change the evaluation of a default argument.")
    for node in ast.walk(method):
        name = getattr(node, "id", "") or getattr(node, "attr", "")
        if name in ("super", "__class__") or (name.startswith("__") and not name.endswith("__")):
            raise ValueError("This method depends on its defining class.")
    scopes = {s.get_lineno(): s.get_identifiers() for s in table.get_children()}
    for cls in classes:
        if cls.decorator_list or cls.keywords or getattr(cls, "type_params", []):
            raise ValueError("Decorated, generic or customized classes are unsupported.")
        scope = scopes[cls.lineno]
        if cls != classes[0] and method.name in scope:
            raise ValueError("Name conflict in " + cls.name)
        for part in [method.args, method.returns]:
            if part and any(isinstance(n, ast.Name) and n.id in scope for n in ast.walk(part)):
                raise ValueError("Class-local defaults or annotations cannot be moved.")


def insert_method(lines, target, block, indent):
    import ast

    first = target.body[0]
    if first.lineno == target.lineno:
        if len(target.body) != 1 or not isinstance(first, ast.Pass):
            raise ValueError("Expand the destination class body onto separate lines first.")
        line = lines[first.lineno - 1]
        pos = len(line.encode()[:first.col_offset].decode())
        lines[first.lineno - 1] = line[:pos].rstrip() + line[pos + len("pass"):].rstrip() + "\n" + block
    elif lines[first.lineno - 1][:first.col_offset] != indent:
        raise ValueError("Use matching indentation in both classes.")
    elif len(target.body) == 1 and isinstance(first, ast.Pass) and lines[first.lineno - 1].strip() == "pass":
        lines[first.lineno - 1] = block
    else:
        lines[target.end_lineno - 1] += "\n" + block


def move_method(request):
    import ast
    import symtable
    import tokenize

    kind, path = request["kind"], request["path"]
    with tokenize.open(path) as source:
        text = source.read()
    module = ast.parse(text)
    table = symtable.symtable(text, path, "exec")
    definitions = [cls for cls in module.body if isinstance(cls, ast.ClassDef)]
    classes = {cls.name: cls for cls in definitions}
    if len(definitions) != len(classes):
        raise ValueError("Duplicate class definitions in this file.")
    line = text.count("\n", 0, request["start"]) + 1
    choices = [(cls, fn) for cls in definitions for fn in cls.body
               if isinstance(fn, (ast.FunctionDef, ast.AsyncFunctionDef)) and fn.lineno <= line <= fn.end_lineno]
    if len(choices) != 1:
        raise ValueError("Place the caret inside a method of a top-level class.")
    owner, method = choices[0]
    targets = method_targets(classes, owner, kind)
    check_method(method, [owner] + targets, table)
    if sum(getattr(node, "name", "") == method.name for node in owner.body) != 1:
        raise ValueError("The method is defined more than once.")
    lines = [s + "\n" for s in text.split("\n")]
    start, end = method.lineno - 1, method.end_lineno
    indent = lines[start][:method.col_offset]
    if targets:
        block = "".join(lines[start:end])
        for target in targets:
            insert_method(lines, target, block, indent)
        lines[start:end] = [indent + "pass\n"] if len(owner.body) == 1 else []
        description = "Move %s.%s to %s" % (owner.name, method.name, ", ".join(c.name for c in targets))
    else:
        if method.name in table.get_identifiers():
            raise ValueError("The function name is already used at module level.")
        function = "".join(s[len(indent):] if s.startswith(indent) else s for s in lines[start:end])
        if ast.dump(ast.parse(function).body[0]) != ast.dump(method):
            raise ValueError("Unindenting would change the method body.")
        # 保留既有的繫結呼叫 / Preserve existing calls through the descriptor.
        lines[start:end] = [indent + method.name + " = " + method.name + "\n"]
        lines.insert(owner.lineno - 1, function + "\n\n")
        description = "Extract %s and keep a binding on %s" % (method.name, owner.name)
    result = "".join(lines).rstrip("\n") + text[len(text.rstrip("\n")):]
    compile(result, path, "exec")
    return {"description": description, "data": {"original": text},
            "operations": [{"op": "write", "path": path, "text": result}]}


def run(request):
    if request["kind"] in ("pull_up", "push_down", "make_function"):
        return move_method(request)

    from rope.base import libutils
    from rope.base.project import Project

    project = Project(request["root"], ropefolder=None)
    try:
        resource = libutils.path_to_resource(project, request["path"])
        if request["kind"] == "introduce_field":
            ops = introduce_field(resource, request["start"], request["end"], request["name"])
            return {"description": "Introduce field", "operations": ops}
        changes = build(project, resource, request)
        if isinstance(changes, dict):
            return {"data": changes}
        return {"description": changes.description, "operations": operations(project, changes)}
    finally:
        project.close()


def main():
    request = json.loads(sys.stdin.buffer.read().decode("utf-8"))
    try:
        result = run(request)
    except ModuleNotFoundError as error:
        result = {"error": str(error), "missing": error.name or ""}
    except Exception as error:
        result = {"error": "%s: %s" % (type(error).__name__, error)}
    sys.stdout.buffer.write(json.dumps(result).encode("utf-8"))


if __name__ == "__main__":
    main()
)py";

RefactorOperation::Kind operationKind(const QString& name) {
    if (name == QStringLiteral("create")) {
        return RefactorOperation::Kind::Create;
    }
    if (name == QStringLiteral("mkdir")) {
        return RefactorOperation::Kind::MakeDirectory;
    }
    if (name == QStringLiteral("move")) {
        return RefactorOperation::Kind::Move;
    }
    return name == QStringLiteral("remove") ? RefactorOperation::Kind::Remove : RefactorOperation::Kind::Write;
}

}  // namespace

const char* ropeHelperSource() {
    return kHelperSource;
}

QByteArray refactorRequestJson(const RefactorRequest& request) {
    const QJsonObject object{
        {"kind", request.kind}, {"root", request.root}, {"path", request.path}, {"start", request.start},
        {"end", request.end},   {"name", request.name}, {"extra", request.extra},
    };
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

RefactorResult parseRefactorResult(const QByteArray& json) {
    RefactorResult result;
    QJsonParseError parseError;
    // 輸出前面可能夾著警告：從第一個 { 開始解析 / Warnings may come first: parse from the first {.
    const qsizetype start = json.indexOf('{');
    const QJsonDocument document = QJsonDocument::fromJson(start >= 0 ? json.mid(start) : json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        result.error = QString::fromUtf8(json).trimmed();
        if (result.error.isEmpty()) {
            result.error = QStringLiteral("The refactoring helper printed nothing");
        }
        return result;
    }
    const QJsonObject object = document.object();
    result.error = object.value("error").toString();
    result.missingModule = object.value("missing").toString();
    result.description = object.value("description").toString();
    result.data = object.value("data").toObject();
    for (const QJsonValue& value : object.value("operations").toArray()) {
        const QJsonObject item = value.toObject();
        RefactorOperation operation;
        operation.kind = operationKind(item.value("op").toString());
        operation.path = item.value("path").toString();
        operation.target = item.value("target").toString();
        operation.text = normalizeLineBreaks(item.value("text").toString());
        result.operations.append(operation);
    }
    return result;
}

int codePointOffset(const QString& text, int utf16Position) {
    const int limit = std::min(utf16Position, static_cast<int>(text.size()));
    int offset = 0;
    for (int i = 0; i < limit; ++i) {
        // 代理對的後半不算一個字元 / The low half of a surrogate pair is not a character of its own.
        if (!(text[i].isLowSurrogate() && i > 0 && text[i - 1].isHighSurrogate())) {
            ++offset;
        }
    }
    return offset;
}

int utf16Position(const QString& text, int codePointOffset) {
    int position = 0;
    for (int count = 0; count < codePointOffset && position < text.size(); ++count) {
        const bool pair = text[position].isHighSurrogate() && position + 1 < text.size() && text[position + 1].isLowSurrogate();
        position += pair ? 2 : 1;
    }
    return position;
}

QString normalizeLineBreaks(QString text) {
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(u'\r', u'\n');
    return text;
}

LspTextEdit minimalEdit(const QString& oldText, const QString& newText) {
    qsizetype prefix = 0;
    const qsizetype shorter = std::min(oldText.size(), newText.size());
    while (prefix < shorter && oldText[prefix] == newText[prefix]) {
        ++prefix;
    }
    qsizetype suffix = 0;
    while (suffix < shorter - prefix && oldText[oldText.size() - 1 - suffix] == newText[newText.size() - 1 - suffix]) {
        ++suffix;
    }
    // 位置換成行與欄（UTF-16），和 LSP 編輯一樣 / Positions become line and column (UTF-16), like LSP edits.
    const auto toPosition = [&oldText](qsizetype offset) {
        // lastIndexOf 的起點是 -1 時會從結尾找，所以開頭另外處理 / A start of -1 searches from the end, so offset 0 is special.
        const qsizetype lineStart = offset == 0 ? 0 : oldText.lastIndexOf(u'\n', offset - 1) + 1;
        return LspPosition{static_cast<int>(oldText.left(offset).count(u'\n')), static_cast<int>(offset - lineStart)};
    };
    LspTextEdit edit;
    edit.range = {toPosition(prefix), toPosition(oldText.size() - suffix)};
    edit.newText = newText.mid(prefix, newText.size() - prefix - suffix);
    return edit;
}

QJsonArray signatureChangers(int originalCount, const QList<SignatureParameter>& final) {
    QJsonArray changers;
    QList<bool> kept(originalCount, false);
    for (const SignatureParameter& parameter : final) {
        if (parameter.originalIndex >= 0 && parameter.originalIndex < originalCount) {
            kept[parameter.originalIndex] = true;
        }
    }
    // 由後往前刪，前面的位置才不會跑掉 / Remove from the back so earlier positions stay put.
    QList<int> current;
    for (int index = originalCount - 1; index >= 0; --index) {
        if (!kept[index]) {
            changers.append(QJsonObject{{"type", "remove"}, {"index", index}});
        }
    }
    for (int index = 0; index < originalCount; ++index) {
        if (kept[index]) {
            current.append(index);
        }
    }
    // 新參數先加在最後，用負數標記它在 final 裡的位置 / New parameters go last first, marked by their final position.
    for (qsizetype position = 0; position < final.size(); ++position) {
        const SignatureParameter& parameter = final[position];
        if (parameter.originalIndex < 0) {
            changers.append(QJsonObject{{"type", "add"}, {"index", static_cast<int>(current.size())}, {"name", parameter.name},
                                        {"default", parameter.defaultValue}, {"value", parameter.callValue}});
            current.append(-1 - static_cast<int>(position));
        }
    }
    // rope 要的是「每個新位置放原本第幾個」，不是「每個參數搬去哪」
    // rope wants, for each new position, which current argument goes there, not where each one moves.
    QJsonArray order;
    bool reordered = false;
    for (qsizetype position = 0; position < final.size(); ++position) {
        const int wanted = final[position].originalIndex >= 0 ? final[position].originalIndex : -1 - static_cast<int>(position);
        const int from = static_cast<int>(current.indexOf(wanted));
        order.append(from);
        reordered = reordered || from != position;
    }
    if (reordered) {
        changers.append(QJsonObject{{"type", "reorder"}, {"order", order}});
    }
    return changers;
}

RefactorRunner::RefactorRunner(QObject* parent) : QObject(parent) {}

RefactorRunner::~RefactorRunner() = default;

QString RefactorRunner::helperPath() {
    if (!directory_) {
        directory_ = std::make_unique<QTemporaryDir>(QDir::tempPath() + QStringLiteral("/jeditor-refactor-XXXXXX"));
        const QString path = directory_->filePath(QStringLiteral("jeditor_refactor.py"));
        QSaveFile file(path);
        const QByteArray source(kHelperSource);
        if (!directory_->isValid() || !file.open(QIODevice::WriteOnly) || file.write(source) != source.size() || !file.commit()) {
            directory_.reset();
            return {};
        }
    }
    return directory_->filePath(QStringLiteral("jeditor_refactor.py"));
}

void RefactorRunner::run(const QString& python, const RefactorRequest& request, QObject* context,
                         std::function<void(const RefactorResult&)> handler) {
    const QString helper = helperPath();
    auto* process = new QProcess(this);
    const QPointer<QObject> guard(context);
    const auto finish = [process, guard, handler](const RefactorResult& result) {
        process->deleteLater();
        if (guard != nullptr) {
            handler(result);
        }
    };
    connect(process, &QProcess::finished, this, [process, finish] {
        RefactorResult result = parseRefactorResult(process->readAllStandardOutput());
        const QString errors = QString::fromUtf8(process->readAllStandardError()).trimmed();
        if (!result.error.isEmpty() && result.missingModule.isEmpty() && !errors.isEmpty()) {
            result.error += u'\n' + errors;
        }
        finish(result);
    });
    connect(process, &QProcess::errorOccurred, this, [process, finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            RefactorResult result;
            result.error = process->errorString();
            finish(result);
        }
    });
    // 一律用 UTF-8 交換，避免 Windows 的主控台編碼弄亂中文 / Always UTF-8, so the Windows console code page cannot garble text.
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
    environment.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    process->setProcessEnvironment(environment);
    process->setWorkingDirectory(request.root);
    process->start(python, {QStringLiteral("-I"), helper});
    process->write(refactorRequestJson(request));
    process->closeWriteChannel();
}

}  // namespace je
