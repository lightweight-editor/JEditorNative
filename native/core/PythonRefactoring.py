"""Compute a bounded refactoring preview. Only the editor can commit the plan."""

# 只在需要 rope 的重構載入該套件。其他操作只需標準函式庫。
# Import rope only for operations that need it. The others work with the standard library alone.
# ruff: noqa: PLC0415

import ast
import base64
import hashlib
import io
import json
import os
import re
import shutil
import symtable
import sys
import tempfile
import tokenize
from pathlib import Path

MAX_FILE = 1024 * 1024
MAX_PLAN = 4 * MAX_FILE
MAX_OPERATIONS = 256
MAX_TRACKED = 4096
MAX_SOURCE_BYTES = 32 * MAX_FILE
IGNORED = {".git", ".hg", ".svn", ".idea", ".venv", ".tox", "__pycache__", "venv", "node_modules", "build", "dist"}


def fingerprint(data):
    return hashlib.sha256(data).hexdigest()


def normalize(text):
    return text.replace("\r\n", "\n").replace("\r", "\n")


def source_text(raw):
    encoding = tokenize.detect_encoding(io.BytesIO(raw).readline)[0]
    text = raw.decode(encoding)
    if text.encode(encoding) != raw or "\0" in text:
        raise ValueError("Source encoding does not round-trip.")
    return text, encoding


def with_endings(original, updated):
    endings = re.findall(r"\r\n|\r|\n", original)
    if not endings:
        return updated
    if len(set(endings)) == 1:
        return updated.replace("\n", endings[0])
    # 保留原有行號的換行，行數改變時從尾端對齊未動到的行。
    # Keep separators by line, aligning an unchanged suffix after insertions and deletions.
    old = normalize(original).split("\n")
    new = updated.split("\n")
    suffix = 0
    while suffix < min(len(old), len(new)) and old[-1 - suffix] == new[-1 - suffix]:
        suffix += 1
    result = []
    for index, line in enumerate(new[:-1]):
        position = index + len(old) - len(new) if index >= len(new) - suffix else index
        result.extend((line, endings[position] if position < len(endings) else endings[0]))
    return "".join(result) + new[-1]


class Sources:
    """Remember the bytes seen by the analyzer, including rope's reads."""

    def __init__(self, root):
        self.root = Path(root).resolve(strict=True)
        self.versions = {}
        self.total = 0

    def path(self, path, *, allow_root=False):
        absolute = Path(os.path.abspath(path))
        resolved = absolute.resolve()
        if not resolved.is_relative_to(self.root) or resolved != absolute or (not allow_root and resolved == self.root):
            raise ValueError(f"Choose a path inside the project without links: {absolute}")
        return resolved

    def read(self, path):
        path = self.path(path)
        with path.open("rb") as handle:
            data = handle.read(MAX_FILE + 1)
        if len(data) > MAX_FILE:
            raise ValueError(f"Source file exceeds 1 MiB: {path.name}")
        digest = fingerprint(data)
        if path not in self.versions:
            self.total += len(data)
            if len(self.versions) >= MAX_TRACKED or self.total > MAX_SOURCE_BYTES:
                raise ValueError("The refactoring exceeds the source scan limit.")
            self.versions[path] = digest
        elif self.versions[path] != digest:
            raise ValueError(f"File changed while calculating the preview: {path.name}")
        return data

    def text(self, path):
        return normalize(source_text(self.read(path))[0])

    def tree(self, path):
        entries = {}
        for directory, folders, files in os.walk(path, onerror=raise_io):
            for name in sorted(folders + files):
                target = self.path(Path(directory) / name)
                if len(entries) >= MAX_TRACKED:
                    raise ValueError("The directory exceeds the refactoring limit.")
                key = target.relative_to(path).as_posix()
                entries[key] = "" if target.is_dir() else fingerprint(self.read(target))
        return entries

    def check_request(self, request):
        path = self.path(request["path"])
        if "destination" in request["extra"]:
            self.path(request["extra"]["destination"], allow_root=True)
        if path.is_file():
            text = self.text(path)
            expected = request.get("sourceHash")
            if expected and fingerprint(text.encode()) != expected:
                raise ValueError("The source file changed. Run the refactoring again.")
        elif not path.is_dir():
            raise ValueError("The source does not exist.")

    def prepare(self, operation):
        path = self.path(operation["path"])
        if operation.get("target"):
            self.path(operation["target"])
        if operation["op"] in ("create", "mkdir"):
            if path.exists():
                raise ValueError(f"Destination already exists: {path.name}")
            return 0
        if operation["op"] == "move" and path.is_dir():
            operation["tree"] = self.tree(path)
            return 0
        raw = self.read(path)
        operation["version"] = self.versions[path]
        if operation["op"] != "write":
            return 0
        original, encoding = source_text(raw)
        updated = normalize(operation["text"])
        encoded = with_endings(original, updated).encode(encoding)
        if len(encoded) > MAX_FILE or "\0" in updated:
            raise ValueError("The replacement is too large or contains binary data.")
        operation.update(before=normalize(original), text=updated, bytes=base64.b64encode(encoded).decode("ascii"))
        return len(encoded) + len(raw)

    def finalize(self, result, request):
        edits = result.get("operations", [])
        if len(edits) > MAX_OPERATIONS:
            raise ValueError("The preview exceeds 256 operations.")
        size = 0
        for edit in edits:
            size += self.prepare(edit)
            if size > MAX_PLAN:
                raise ValueError("The preview exceeds 4 MiB.")
        source = self.path(request["path"])
        if source in self.versions:
            result["sourceVersion"] = self.versions[source]
        return result


def raise_io(error):
    raise error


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
            changers.append(
                signature.ArgumentAdder(
                    item["index"], item["name"], item.get("default") or None, item.get("value") or None
                )
            )
        elif item["type"] == "reorder":
            changers.append(signature.ArgumentReorderer(item["order"]))
    return changers


def signature_request(project, resource, request):
    from rope.refactor.change_signature import ChangeSignature

    refactoring = ChangeSignature(project, resource, request["start"])
    if request["kind"] == "signature":
        return {"name": refactoring.name, "arguments": [[n, d or ""] for n, d in refactoring.get_args()]}
    return refactoring.get_changes(signature_changers(request))


def build(project, resource, request):
    from rope.base import libutils

    kind, start, end, name = request["kind"], request["start"], request["end"], request["name"]
    similar = bool(request["extra"].get("similar", False))
    if kind in ("extract_method", "extract_variable", "introduce_constant"):
        from rope.refactor.extract import ExtractMethod, ExtractVariable

        factory = ExtractMethod if kind == "extract_method" else ExtractVariable
        return factory(project, resource, start, end).get_changes(
            name, similar=similar, global_=kind == "introduce_constant"
        )
    if kind == "introduce_parameter":
        from rope.refactor.introduce_parameter import IntroduceParameter

        return IntroduceParameter(project, resource, start).get_changes(name)
    if kind == "inline":
        from rope.refactor.inline import create_inline

        return create_inline(project, resource, start).get_changes()
    if kind in ("signature", "change_signature"):
        return signature_request(project, resource, request)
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

    if kind == "make_function":
        return []
    if kind == "pull_up":
        if len(owner.bases) == 1 and isinstance(owner.bases[0], ast.Name):
            base = classes.get(owner.bases[0].id)
            if base and base.lineno < owner.lineno:
                return [base]
        raise ValueError("Use a single base class defined earlier in this file.")
    targets = [
        cls for cls in classes.values() if any(isinstance(b, ast.Name) and b.id == owner.name for b in cls.bases)
    ]
    if not targets or any(len(cls.bases) != 1 for cls in targets):
        raise ValueError("Use direct, single-inheritance subclasses in this file.")
    return targets


def check_method(method, classes, table):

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

    first = target.body[0]
    if first.lineno == target.lineno:
        if len(target.body) != 1 or not isinstance(first, ast.Pass):
            raise ValueError("Expand the destination class body onto separate lines first.")
        line = lines[first.lineno - 1]
        pos = len(line.encode()[: first.col_offset].decode())
        lines[first.lineno - 1] = line[:pos].rstrip() + line[pos + len("pass") :].rstrip() + "\n" + block
    elif lines[first.lineno - 1][: first.col_offset] != indent:
        raise ValueError("Use matching indentation in both classes.")
    elif len(target.body) == 1 and isinstance(first, ast.Pass) and lines[first.lineno - 1].strip() == "pass":
        lines[first.lineno - 1] = block
    else:
        lines[target.end_lineno - 1] += "\n" + block


def move_method(request, sources):

    kind, path = request["kind"], request["path"]
    text = sources.text(path)
    module = ast.parse(text)
    table = symtable.symtable(text, path, "exec")
    definitions = [cls for cls in module.body if isinstance(cls, ast.ClassDef)]
    classes = {cls.name: cls for cls in definitions}
    if len(definitions) != len(classes):
        raise ValueError("Duplicate class definitions in this file.")
    line = text.count("\n", 0, request["start"]) + 1
    choices = [
        (cls, fn)
        for cls in definitions
        for fn in cls.body
        if isinstance(fn, (ast.FunctionDef, ast.AsyncFunctionDef)) and fn.lineno <= line <= fn.end_lineno
    ]
    if len(choices) != 1:
        raise ValueError("Place the caret inside a method of a top-level class.")
    owner, method = choices[0]
    targets = method_targets(classes, owner, kind)
    check_method(method, [owner] + targets, table)
    if sum(getattr(node, "name", "") == method.name for node in owner.body) != 1:
        raise ValueError("The method is defined more than once.")
    lines = [s + "\n" for s in text.split("\n")]
    start, end = method.lineno - 1, method.end_lineno
    indent = lines[start][: method.col_offset]
    if targets:
        block = "".join(lines[start:end])
        for target in targets:
            insert_method(lines, target, block, indent)
        lines[start:end] = [indent + "pass\n"] if len(owner.body) == 1 else []
        description = "Move %s.%s to %s" % (owner.name, method.name, ", ".join(c.name for c in targets))
    else:
        if method.name in table.get_identifiers():
            raise ValueError("The function name is already used at module level.")
        function = "".join(s[len(indent) :] if s.startswith(indent) else s for s in lines[start:end])
        if ast.dump(ast.parse(function).body[0]) != ast.dump(method):
            raise ValueError("Unindenting would change the method body.")
        # 保留既有的繫結呼叫 / Preserve existing calls through the descriptor.
        lines[start:end] = [indent + method.name + " = " + method.name + "\n"]
        lines.insert(owner.lineno - 1, function + "\n\n")
        description = "Extract %s and keep a binding on %s" % (method.name, owner.name)
    result = "".join(lines).rstrip("\n") + text[len(text.rstrip("\n")) :]
    compile(result, path, "exec")
    return {
        "description": description,
        "data": {"original": text},
        "operations": [{"op": "write", "path": path, "text": result}],
    }


def analyze(request, sources):
    if request["kind"] in ("pull_up", "push_down", "make_function"):
        return move_method(request, sources)

    from rope.base import libutils
    from rope.base.project import Project

    from rope.base.fscommands import FileSystemCommands

    class ReadTracker(FileSystemCommands):
        def read(self, path):
            data = sources.read(path)
            return data.removeprefix(b"\xef\xbb\xbf")

    project = Project(request["root"], ropefolder=None, fscommands=ReadTracker(), ignored_resources=sorted(IGNORED))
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


def run(request):
    sources = Sources(request["root"])
    sources.check_request(request)
    return sources.finalize(analyze(request, sources), request)


def main():
    request = json.loads(sys.stdin.buffer.read().decode("utf-8"))
    try:
        result = run(request)
    except ModuleNotFoundError as error:
        result = {"error": str(error), "missing": error.name or ""}
    except Exception as error:
        result = {"error": "%s: %s" % (type(error).__name__, error)}
    sys.stdout.buffer.write(json.dumps(result, ensure_ascii=False).encode("utf-8"))


if __name__ == "__main__":
    main()
