"""Compute a bounded refactoring preview. Only the editor can commit the plan."""

# 只在需要 rope 的重構載入該套件。其他操作只需標準函式庫。
# Import rope only for operations that need it. The others work with the standard library alone.
# ruff: noqa: PLC0415

import ast
import base64
import builtins
import importlib.util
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
from dataclasses import dataclass
from functools import cached_property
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
        # 專案資料夾本身可以在連結底下（macOS 的 /var 是 /private/var）；只有專案裡面的連結不行
        # The project folder itself may sit below a link (macOS /var is /private/var); only links inside it are refused.
        self.given = Path(os.path.abspath(root))
        self.versions = {}
        self.total = 0

    def path(self, path, *, allow_root=False):
        absolute = Path(os.path.abspath(path))
        resolved = absolute.resolve()
        base = self.given if absolute.is_relative_to(self.given) else self.root
        expected = self.root / absolute.relative_to(base) if absolute.is_relative_to(base) else absolute
        if not resolved.is_relative_to(self.root) or resolved != expected or (not allow_root and resolved == self.root):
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


FUNCTIONS = (ast.FunctionDef, ast.AsyncFunctionDef)
BUILTINS = frozenset(dir(builtins))


def module_name(root, path):
    parts = list(path.relative_to(root).with_suffix("").parts)
    if parts and parts[-1] == "__init__":
        parts.pop()
    if len(parts) > 1 and parts[0] == "src" and not (root / "src" / "__init__.py").exists():
        parts.pop(0)
    return ".".join(parts)


class Modules:
    """Index paths only. Parse one potential importer at a time, never import user code."""

    def __init__(self, request, sources):
        self.sources = sources
        self.current = Module(sources, sources.path(request["path"]))
        self.excluded = {sources.root / path for path in request["extra"].get("excluded", [])}

    @cached_property
    def paths(self):
        paths = {}
        for count, (directory, folders, files) in enumerate(os.walk(self.sources.root, onerror=raise_io)):
            if count >= MAX_TRACKED:
                raise ValueError("The project exceeds the directory scan limit.")
            parent = Path(directory)
            folders[:] = sorted(name for name in folders if self.include(parent / name))
            for file in sorted(files):
                path = parent / file
                if path.suffix != ".py" or not self.include(path):
                    continue
                if len(paths) >= MAX_TRACKED:
                    raise ValueError("The project exceeds the Python file scan limit.")
                name = module_name(self.sources.root, path)
                if name in paths:
                    raise ValueError(f"More than one project file defines module {name}.")
                paths[name] = path
        return paths

    def include(self, path):
        return (
            path.name not in IGNORED
            and path not in self.excluded
            and not path.is_symlink()
            and not getattr(path, "is_junction", lambda: False)()
        )

    def importers(self, identifier):
        yield self.current
        for path in self.paths.values():
            if path != self.current.path:
                text = self.sources.text(path)
                if identifier in text and "import" in text:
                    yield Module(self.sources, path, text)


def import_names(statement, package):
    if isinstance(statement, ast.Import):
        for item in statement.names:
            root = item.name.split(".", 1)[0]
            yield item.asname or root, item.name if item.asname else root
    if isinstance(statement, ast.ImportFrom) and statement.module != "__future__":
        path = "." * statement.level + (statement.module or "")
        if statement.level:
            path = importlib.util.resolve_name(path, package)
        for item in statement.names:
            yield item.asname or item.name, path + "." + item.name


class Module:
    def __init__(self, sources, path, text=None):
        self.path = path
        self.name = module_name(sources.root, path)
        self.package = self.name if path.name == "__init__.py" else self.name.rpartition(".")[0]
        self.text = sources.text(path) if text is None else text
        self.tree = ast.parse(self.text, str(path))
        self.imports = {}
        for statement in self.tree.body:
            for local, qualified in import_names(statement, self.package):
                self.imports[local] = (qualified, statement) if local not in self.imports else None

    @cached_property
    def line_starts(self):
        return [0] + [match.end() for match in re.finditer("\n", self.text)]

    def offset(self, line, column):
        start = self.line_starts[line - 1]
        # AST 欄位是 UTF-8 位元組偏移，編輯範圍是 Unicode 字元。
        # AST columns count UTF-8 bytes while edit ranges count Unicode code points.
        return start + len(self.text[start : start + column].encode()[:column].decode())

    def span(self, node):
        return self.offset(node.lineno, node.col_offset), self.offset(node.end_lineno, node.end_col_offset)

    def import_position(self):
        for index, node in enumerate(self.tree.body):
            if index == 0 and isinstance(node, ast.Expr) and forward_type(node.value):
                continue
            if not isinstance(node, (ast.Import, ast.ImportFrom)):
                first = (getattr(node, "decorator_list", None) or [node])[0]
                return self.line_starts[first.lineno - 1]
        raise ValueError("No insertion point for imports.")

    @cached_property
    def table(self):
        return symtable.symtable(self.text, str(self.path), "exec")

    @cached_property
    def locals(self):
        names = {}
        for top in self.table.get_children():
            for scope in [top, *top.get_children()]:
                names[(scope.get_name(), scope.get_lineno())] = {
                    symbol.get_name() for symbol in scope.get_symbols() if symbol.is_local()
                }
        return names

    @property
    def classes(self):
        return [node for node in self.tree.body if isinstance(node, ast.ClassDef)]

    def binding(self, name):
        entry = self.imports.get(name)
        if entry and not self.table.lookup(name).is_assigned():
            return entry
        return None

    def defines(self, name):
        if name not in self.table.get_identifiers():
            return False
        symbol = self.table.lookup(name)
        return symbol.is_assigned() or symbol.is_imported() or symbol.is_annotated()

    def qualified(self, node):
        if isinstance(node, ast.Name):
            binding = self.binding(node.id)
            if binding:
                return binding[0]
            if node.id not in self.imports:
                return self.name + "." + node.id
        if isinstance(node, ast.Attribute):
            return self.qualified(node.value) + "." + node.attr
        return ""

    def write(self, text):
        compile(text, str(self.path), "exec")
        return {"op": "write", "path": str(self.path), "text": text}

    def class_scope(self, cls):
        if cls.decorator_list or cls.keywords or getattr(cls, "type_params", []):
            raise ValueError("Decorated, generic or customized classes are unsupported.")
        if sum(node.name == cls.name for node in self.classes) != 1:
            raise ValueError(f"Multiple classes named {cls.name} in {self.path.name}.")
        return next(
            scope
            for scope in self.table.get_children()
            if isinstance(scope, symtable.Class) and scope.get_name() == cls.name and scope.get_lineno() == cls.lineno
        )


def direct_base(project, owner):
    source = project.current
    if len(owner.bases) != 1:
        raise ValueError("Use a single directly imported or local base class.")
    name, _, base = source.qualified(owner.bases[0]).rpartition(".")
    module = source if name == source.name else None
    if module is None and name in project.paths:
        module = Module(project.sources, project.paths[name])
    if module:
        for cls in module.classes:
            if cls.name == base and (module is not source or cls.lineno < owner.lineno):
                yield module, [cls]
                return
    raise ValueError("Could not resolve the base class inside the project.")


def method_destinations(project, owner, kind):
    source = project.current
    if kind == "pull_up":
        yield from direct_base(project, owner)
        return
    for module in project.importers(owner.name):
        if "*" in module.imports:
            raise ValueError(f"Resolve wildcard imports in {module.path.name} first.")
        targets = []
        for cls in module.classes:
            for base in cls.bases:
                plain = base.value if isinstance(base, ast.Subscript) else base
                if module.qualified(plain) == source.name + "." + owner.name:
                    if len(cls.bases) != 1 or base is not plain or (module is source and cls.lineno <= owner.lineno):
                        raise ValueError("Use direct, single-inheritance subclasses.")
                    targets.append(cls)
        if targets:
            yield module, targets


def validate_method(method, scope):
    decorators = method.decorator_list
    if decorators and (
        len(decorators) != 1
        or not isinstance(decorators[0], ast.Name)
        or decorators[0].id not in {"classmethod", "staticmethod"}
    ):
        raise ValueError("Only plain methods, static methods and class methods can be moved.")
    if method.name.startswith("__") or getattr(method, "type_params", []):
        raise ValueError("Select an ordinary method.")
    for default in method.args.defaults + method.args.kw_defaults:
        if default is not None and not isinstance(default, ast.Constant):
            raise ValueError("Moving this method could change the evaluation of a default argument.")
    for node in ast.walk(method):
        name = getattr(node, "id", "") or getattr(node, "attr", "")
        if name in ("super", "__class__") or (name.startswith("__") and not name.endswith("__")):
            raise ValueError("This method depends on its defining class.")
    if scope.lookup(method.name).is_imported():
        raise ValueError("The method is also an import.")
    validate_class_names(method, scope)


def validate_class_names(method, scope):
    for part in [method.args, method.returns, *method.decorator_list]:
        if part and any(
            isinstance(n, ast.Name) and n.id in scope.get_identifiers() and scope.lookup(n.id).is_local()
            for n in ast.walk(part)
        ):
            raise ValueError("Class-local defaults or annotations cannot be moved.")


def global_names(scope):
    for name in scope.get_identifiers():
        if scope.lookup(name).is_global():
            yield name
    for child in scope.get_children():
        yield from global_names(child)


def dependencies(source, scope, method, destination):
    # Python 3.14 會在方法同一行建立註記作用域，必須明確選取函式。
    # Python 3.14 creates an annotation scope on the same line. Select the actual function.
    method_scope = next(
        child
        for child in scope.get_children()
        if isinstance(child, symtable.Function)
        and child.get_name() == method.name
        and child.get_lineno() == method.lineno
    )
    names = set(global_names(method_scope))
    for part in [method.args, method.returns, *method.decorator_list]:
        if part:
            names.update(node.id for node in ast.walk(part) if isinstance(node, ast.Name))
    return required_imports(source, destination, names)


def required_imports(source, destination, names):
    imports = []
    for name in sorted(names):
        if name in BUILTINS and not source.defines(name) and not destination.defines(name):
            continue
        origin, local = source.binding(name), destination.binding(name)
        if origin and local and origin[0] == local[0]:
            continue
        if not origin or destination.defines(name) or len(origin[1].names) != 1:
            raise ValueError(f"Cannot safely resolve {name} in {destination.path.name}.")
        if getattr(origin[1], "level", 0) and source.package != destination.package:
            raise ValueError(f"Resolve the relative import of {name} in the destination first.")
        if origin[0] in (destination.name, source.name) or origin[0].rpartition(".")[0] == destination.name:
            raise ValueError(f"Moving {name} would introduce a circular import.")
        imports.append(ast.get_source_segment(source.text, origin[1]) + "\n")
    return "".join(imports)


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


def local_nodes(statements):
    for node in statements:
        yield node
        if not isinstance(
            node, (*FUNCTIONS, ast.ClassDef, ast.Lambda, ast.ListComp, ast.SetComp, ast.GeneratorExp, ast.DictComp)
        ):
            yield from local_nodes(ast.iter_child_nodes(node))


def binding_count(body, name):
    return sum(
        getattr(node, "name", None) == name
        or isinstance(node, ast.Name)
        and isinstance(node.ctx, (ast.Store, ast.Del))
        and node.id == name
        for node in local_nodes(body)
    )


def selected_method(source, offset):
    line = source.text.count("\n", 0, offset) + 1
    choices = [
        (cls, fn)
        for cls in source.classes
        for fn in cls.body
        if isinstance(fn, FUNCTIONS) and fn.lineno <= line <= fn.end_lineno
    ]
    if len(choices) != 1:
        raise ValueError("Place the caret inside a method of a top-level class.")
    owner, method = choices[0]
    scope = source.class_scope(owner)
    validate_method(method, scope)
    if binding_count(owner.body, method.name) != 1:
        raise ValueError("The method is defined more than once.")
    return owner, method, scope


def changed_lines(source, lines):
    return source.write("".join(lines).rstrip("\n") + source.text[len(source.text.rstrip("\n")) :])


def make_function(source, owner, method, lines, indent):
    if method.name in source.table.get_identifiers():
        raise ValueError("The function name is already used at module level.")
    start, end = method.lineno - 1, method.end_lineno
    function = "".join(s[len(indent) :] if s.startswith(indent) else s for s in lines[start:end])
    binding = method.name
    if method.decorator_list:
        decorator = method.decorator_list[0]
        if source.defines(decorator.id) or decorator.lineno != start:
            raise ValueError("Use an unshadowed built-in decorator directly above the method.")
        binding = f"{decorator.id}({method.name})"
        start = decorator.lineno - 1
        method.decorator_list = []
    if ast.dump(ast.parse(function).body[0]) != ast.dump(method):
        raise ValueError("Unindenting would change the method body.")
    # 保留既有的繫結呼叫 / Preserve existing calls through the descriptor.
    lines[start:end] = [indent + method.name + " = " + binding + "\n"]
    lines.insert(owner.lineno - 1, function + "\n\n")
    return {
        "description": f"Extract {method.name} and keep a binding on {owner.name}",
        "data": {"original": source.text},
        "operations": [changed_lines(source, lines)],
    }


def move_method(request, sources):
    project = Modules(request, sources)
    source = project.current
    owner, method, scope = selected_method(source, request["start"])
    lines = [s + "\n" for s in source.text.split("\n")]
    start = (method.decorator_list or [method])[0].lineno - 1
    end = method.end_lineno
    indent = lines[start][: method.col_offset]
    if request["kind"] == "make_function":
        return make_function(source, owner, method, lines, indent)
    block = "".join(lines[start:end])
    moved, edits = [], []
    block_bytes = len(block.encode())
    for module, targets in method_destinations(project, owner, request["kind"]):
        updated = lines if module is source else [s + "\n" for s in module.text.split("\n")]
        if len(targets) * block_bytes > MAX_FILE or len(moved) + len(targets) > MAX_OPERATIONS:
            raise ValueError("Too many destinations for this method.")
        for target in targets:
            destination = module.class_scope(target)
            if method.name in destination.get_identifiers():
                raise ValueError("Name conflict in " + target.name)
            validate_class_names(method, destination)
            insert_method(updated, target, block, indent)
            moved.append(module.name + "." + target.name)
        if module is not source:
            imports = dependencies(source, scope, method, module)
            updated[targets[0].lineno - 1] = imports + updated[targets[0].lineno - 1]
            edits.append(changed_lines(module, updated))
    if not moved:
        raise ValueError("No direct project subclasses found.")
    lines[start:end] = [indent + "pass\n"] if len(owner.body) == 1 else []
    edits.insert(0, changed_lines(source, lines))
    return {
        "description": f"Move {owner.name}.{method.name} to {', '.join(moved)}",
        "data": {"original": source.text},
        "operations": edits,
    }


@dataclass
class Declaration:
    scope: ast.AST
    node: ast.AST
    name: str
    annotation: ast.AST

    @property
    def symbol(self):
        return self.scope if isinstance(self.node, ast.arg) else self.node

    @property
    def symbol_name(self):
        return self.scope.name if isinstance(self.node, ast.arg) else self.name


def arguments(fn):
    return fn.args.posonlyargs + fn.args.args + fn.args.kwonlyargs


def declarations(module):
    for scope in ast.walk(module.tree):
        if not isinstance(scope, (*FUNCTIONS, ast.Module, ast.ClassDef)):
            continue
        if isinstance(scope, FUNCTIONS):
            for arg in arguments(scope):
                if arg.annotation:
                    yield Declaration(scope, arg, arg.arg, arg.annotation)
            if scope.returns:
                yield Declaration(scope, scope, scope.name, scope.returns)
        for node in local_nodes(scope.body):
            if isinstance(node, ast.AnnAssign) and isinstance(node.target, ast.Name):
                yield Declaration(scope, node, node.target.id, node.annotation)


def locate_declaration(module, offset):
    for decl in declarations(module):
        start, end = module.span(decl.annotation)
        if start <= offset <= end:
            return decl
        if isinstance(decl.node, ast.AnnAssign):
            start, end = module.span(decl.node.target)
        else:
            start, _ = module.span(decl.node)
            if isinstance(decl.node, FUNCTIONS):
                start = module.text.index(decl.name, module.text.index("def", start) + len("def "))
            end = start + len(decl.name)
        if start <= offset <= end:
            return decl
    raise ValueError("Place the caret on an annotated variable, parameter, or function return type.")


def forward_type(node):
    return isinstance(node, ast.Constant) and isinstance(node.value, str)


def type_key(module, node):
    if forward_type(node):
        try:
            node = ast.parse(node.value, mode="eval").body
        except SyntaxError:
            return None
    bindings = []
    for name in (part for part in ast.walk(node) if isinstance(part, ast.Name)):
        if name.id in BUILTINS and not module.defines(name.id):
            bindings.append("builtins." + name.id)
        else:
            bindings.append(module.qualified(name))
    return ast.dump(node), tuple(bindings)


def type_names(module, replacement):
    if len(replacement) > 512 or any(c in replacement for c in "\r\n#"):
        raise ValueError("Enter a single Python type expression.")
    tree = ast.parse(replacement, mode="eval").body
    allowed = (
        ast.Name,
        ast.Load,
        ast.Attribute,
        ast.Tuple,
        ast.List,
        ast.Subscript,
        ast.Constant,
        ast.BinOp,
        ast.BitOr,
    )
    if not isinstance(tree, (ast.Name, ast.Attribute, ast.Subscript, ast.BinOp)) and not (
        isinstance(tree, ast.Constant) and tree.value is None
    ):
        raise ValueError("Enter a Python type expression.")
    names = set()
    for node in ast.walk(tree):
        if not isinstance(node, allowed) or isinstance(node, ast.BinOp) and not isinstance(node.op, ast.BitOr):
            raise ValueError("Unsupported type expression.")
        if isinstance(node, ast.Name):
            if node.id not in BUILTINS and not module.defines(node.id):
                raise ValueError(f"Import or define {node.id} first.")
            names.add(node.id)
    return names


def callers(module):
    yield module.tree
    for node in module.tree.body:
        if isinstance(node, FUNCTIONS):
            yield node
        elif isinstance(node, ast.ClassDef):
            yield from (fn for fn in node.body if isinstance(fn, FUNCTIONS))


def matches_reference(node, module, qualified, shadowed):
    root = node
    while isinstance(root, ast.Attribute):
        root = root.value
    return isinstance(root, ast.Name) and root.id not in shadowed and module.qualified(node) == qualified


def passed_argument(call, declaration):
    if declaration.node not in declaration.scope.args.posonlyargs:
        for keyword in call.keywords:
            if keyword.arg == declaration.name:
                return keyword.value
    positional = declaration.scope.args.posonlyargs + declaration.scope.args.args
    if declaration.node in positional:
        index = positional.index(declaration.node)
        if index < len(call.args) and not any(isinstance(arg, ast.Starred) for arg in call.args[: index + 1]):
            return call.args[index]
    return None


def argument_types(scope, declaration, matches):
    passed = set()
    for node in local_nodes(scope.body):
        if isinstance(node, ast.Call) and matches(node.func):
            value = passed_argument(node, declaration)
            if isinstance(value, ast.Name):
                passed.add(value.id)
    if not passed:
        return
    if isinstance(scope, FUNCTIONS):
        for arg in arguments(scope):
            if arg.arg in passed and arg.annotation and not binding_count(scope.body, arg.arg):
                yield arg.annotation
    for node in local_nodes(scope.body):
        if (
            isinstance(node, ast.AnnAssign)
            and isinstance(node.target, ast.Name)
            and node.target.id in passed
            and binding_count(scope.body, node.target.id) == 1
        ):
            yield node.annotation


def consuming_types(scope, matches):
    returns = []
    for node in local_nodes(scope.body):
        if isinstance(node, ast.AnnAssign) and matches(node.value):
            yield node.annotation
        elif isinstance(node, ast.Return):
            returns.append(node.value)
    if isinstance(scope, FUNCTIONS) and scope.returns and returns and all(matches(value) for value in returns):
        yield scope.returns


def related_types(source, module, decl):
    if module is source and not isinstance(decl.node, FUNCTIONS):
        count = binding_count(decl.scope.body, decl.name)
        if count == int(isinstance(decl.node, ast.AnnAssign)):
            yield from consuming_types(decl.scope, lambda value: isinstance(value, ast.Name) and value.id == decl.name)
    if decl.symbol not in source.tree.body or binding_count(source.tree.body, decl.symbol_name) != 1:
        return
    qualified = source.name + "." + decl.symbol_name
    for scope in callers(module):
        shadowed = module.locals.get((getattr(scope, "name", ""), getattr(scope, "lineno", 0)), set())

        def matches(node, hidden=shadowed):
            return matches_reference(node, module, qualified, hidden)

        if isinstance(decl.node, ast.arg):
            yield from argument_types(scope, decl, matches)
        elif isinstance(decl.node, FUNCTIONS):
            yield from consuming_types(
                scope, lambda value, is_match=matches: isinstance(value, ast.Call) and is_match(value.func)
            )
        else:
            yield from consuming_types(scope, matches)


@dataclass
class Migration:
    source: Module
    declaration: Declaration
    replacement: str
    names: set[str]
    related: bool


def migration_imports(source, module, names):
    imports = []
    unresolved = set(names)
    for cls in source.classes:
        if cls.name not in names or binding_count(source.tree.body, cls.name) != 1:
            continue
        current = module.binding(cls.name)
        if current and current[0] == source.name + "." + cls.name:
            unresolved.discard(cls.name)
        elif not module.defines(cls.name) and "*" not in module.imports:
            imports.append(f"from {source.name} import {cls.name}\n")
            unresolved.discard(cls.name)
    return "".join(imports) + required_imports(source, module, unresolved)


def type_edit(module, migration):
    source, decl, replacement = migration.source, migration.declaration, migration.replacement
    annotations = {decl.annotation} if module is source else set()
    if migration.related:
        old = type_key(source, decl.annotation)
        annotations.update(
            annotation
            for annotation in related_types(source, module, decl)
            if old and type_key(module, annotation) == old
        )
    if not annotations:
        return None
    text = module.text
    changes = []
    for annotation in annotations:
        start, end = module.span(annotation)
        if "#" in text[start:end]:
            raise ValueError("Keep comments outside the type annotation before migrating it.")
        changes.append((start, end, repr(replacement) if forward_type(annotation) else replacement))
    if module is not source:
        imports = migration_imports(source, module, migration.names)
        if imports:
            position = module.import_position()
            changes.append((position, position, imports))
    if len(changes) * len(replacement) > MAX_FILE:
        raise ValueError("Too many related annotations.")
    updated, position = [], 0
    for start, end, value in sorted(changes):
        updated.extend((text[position:start], value))
        position = end
    updated.append(text[position:])
    result = "".join(updated)
    return module.write(result) if result != text else None


def migrate_type(request, sources):
    project = Modules(request, sources)
    source = project.current
    decl = locate_declaration(source, request["start"])
    start, end = source.span(decl.annotation)
    original = decl.annotation.value if forward_type(decl.annotation) else source.text[start:end]
    if request["kind"] == "type_at":
        return {"data": {"name": decl.name, "type": original}}
    replacement = request["name"].strip()
    names = type_names(source, replacement)
    related = request["extra"].get("related", False)
    modules = project.importers(decl.symbol_name) if related and decl.symbol in source.tree.body else [source]
    migration = Migration(source, decl, replacement, names, related)
    edits = []
    for module in modules:
        edit = type_edit(module, migration)
        if edit:
            edits.append(edit)
    return {"description": f"Migrate {decl.name}: {original} → {replacement}", "operations": edits}


def analyze(request, sources):
    if request["kind"] in ("type_at", "migrate_type"):
        return migrate_type(request, sources)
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
