"""檔案只供靜態分析，絕不載入專案模組 / Inspect source without loading modules from the project."""

import ast
import io
import json
import re
import sys
import tokenize
from dataclasses import dataclass
from functools import lru_cache
from importlib import metadata
from pathlib import Path

MAX_FILES = 200000
MAX_DIAGNOSTICS = 3000
MAX_BYTES = 1024 * 1024
MAX_NOTEBOOK_BYTES = 8 * MAX_BYTES
MAX_DETAIL = 180
MAX_AST_NODES = 100000
REQUIREMENT = re.compile(r"([A-Za-z0-9][A-Za-z0-9_.-]*)(?:\[[\w., -]+\])?\s*(.*)")
SPECIFIER = re.compile(r"(==|!=|~=|<=|>=|<|>)\s*(\d+(?:\.\d+)*(?:\.\*)?)")
DEPENDENCY_LITERAL = re.compile(r"""(['"])([^'"#]+)\1|#.*""")
BUILTIN_TYPES = {"int", "float", "complex", "bool", "str", "bytes", "dict", "list", "tuple", "set"}
NUMERIC = {"int", "float", "complex", "bool"}
CLASS_DECORATORS = {"property", "staticmethod", "classmethod"}
ROLES = {
    "abbreviation", "acronym", "code", "emphasis", "literal", "math", "pep-reference", "rfc-reference",
    "strong", "subscript", "superscript", "title-reference", "abbr", "pep", "rfc", "sub", "sup", "title", "t",
    "ref", "doc", "download", "numref", "eq", "envvar", "command", "file", "guilabel", "kbd", "menuselection",
    "mimetype", "samp", "program", "regexp", "option", "term", "index", "any", "cite", "class", "func",
    "attr", "const", "data", "exc", "meth", "mod", "obj", "keyword", "token", "literal-emphasis", "dfn",
}
ROLE = re.compile(r"(?<![\w\\:]):([\w.-]+):(?=\x60[^\x60])")
TYPE_FIELD = re.compile(r"^\s*:(?:type\s+(\w+)|rtype):\s*(\w+)\s*$")
COOKIE = re.compile(r"^[ \t\f]*#.*?coding[:=][ \t]*[-\w.]+")


class FullReport(Exception):
    pass


def utf16(text):
    return len(text.encode("utf-16-le")) // 2


class Source:
    def __init__(self, report, path, text, rules, cell=-1):
        self.report = report
        self.path = path
        self.lines = text.split("\n")
        self.rules = rules
        self.cell = cell

    def emit(self, code, line, column, detail="", width=1):
        if code not in self.rules:
            return
        if len(self.report["diagnostics"]) >= self.report["limit"]:
            raise FullReport
        text = self.lines[line]
        start = utf16(text[:column])
        end = start + max(1, utf16(text[column:column + width]))
        self.report["diagnostics"].append({
            "rule": code, "path": self.path, "detail": str(detail)[:MAX_DETAIL], "cell": self.cell,
            "line": line, "character": start, "end": end,
        })

    def at(self, code, node, detail=""):
        if code not in self.rules:
            return
        # AST 欄位為 UTF-8 位元組位移，Qt 與 LSP 以 UTF-16 計算。
        # AST columns are UTF-8 byte offsets. Qt and LSP count UTF-16 code units.
        line = node.lineno - 1
        data = self.lines[line].encode("utf8")
        start = len(data[:node.col_offset].decode("utf8"))
        stop = len(data[:node.end_col_offset].decode("utf8")) if node.lineno == node.end_lineno else start + 1
        self.emit(code, line, start, detail, stop - start)


def package_key(name):
    return re.sub(r"[-_.]+", "-", name).lower()


@lru_cache(maxsize=1)
def package_paths():
    # -S 會略過 .pth 及 sitecustomize。舊版 Python 在這個模式下也不會套用虛擬環境的 prefix。
    # -S skips .pth and sitecustomize. Older Pythons also skip the venv prefix in this mode.
    exe = Path(sys.executable).parent
    env = exe.parent if exe.name.lower() in {"bin", "scripts"} else exe
    config = env / "pyvenv.cfg"
    roots = [env]
    if not config.is_file() or re.search(r"(?im)^include-system-site-packages\s*=\s*true", config.read_text("utf8")):
        roots.append(Path(sys.base_prefix))
    version = f"python{sys.version_info.major}.{sys.version_info.minor}"
    return [str(root / folder) for root in dict.fromkeys(roots)
            for folder in ("Lib/site-packages", f"lib/{version}/site-packages", f"lib/{version}/dist-packages")]


@lru_cache(maxsize=2048)
def installed_version(name):
    # 一個需求只讀相符的套件，避免開啟整個環境的中繼資料。
    # Query only the named distribution, avoiding metadata reads for every installed package.
    for dist in metadata.distributions(name=name, path=package_paths()):
        info = dist.metadata
        if info and package_key(info.get("Name", "")) == name:
            return info.get("Version")
    return None


def specifiers(text):
    if not text:
        return []
    result = []
    for restriction in text.split(","):
        match = SPECIFIER.fullmatch(restriction.strip())
        if not match:
            return None
        op, number = match.groups()
        if number.endswith(".*") and op not in {"==", "!="}:
            return None
        if op == "~=" and "." not in number:
            return None
        result.append((op, number))
    return result


def compatible(version, restrictions):
    # 只判斷單純的發行版本。預發行、平台條件、網址及自訂版本交給套件管理器。
    # Compare numeric releases only. Leave prereleases, markers, URLs and custom versions to the resolver.
    if not re.fullmatch(r"\d+(?:\.\d+)*", version):
        return True
    actual = tuple(map(int, version.split(".")))
    for op, number in restrictions:
        expected = tuple(map(int, number.removesuffix(".*").split(".")))
        width = max(len(actual), len(expected))
        a = actual + (0,) * (width - len(actual))
        b = expected + (0,) * (width - len(expected))
        equal = a[:len(expected)] == expected if number.endswith(".*") else a == b
        if not {"==": equal, "!=": not equal, ">": a > b, "<": a < b, ">=": a >= b, "<=": a <= b,
                "~=": a >= b and a[:len(expected) - 1] == expected[:-1]}[op]:
            return False
    return True


def requirements(source, text):
    if Path(source.path).name.lower() != "pyproject.toml":
        for line, raw in enumerate(source.lines):
            value = raw.split("#", 1)[0].strip()
            if value and not value.startswith("-"):
                yield line, raw.index(value), value
        return
    import tomllib  # noqa: PLC0415

    data = tomllib.loads(text)
    deps = data.get("project", {}).get("dependencies", [])
    if not isinstance(deps, list):
        return
    # 只在相應的 dependencies 陣列找位置，套件名稱也可能出現在描述或其他欄位。
    # Locate literals inside the dependencies array, since names may also appear in descriptions.
    wanted = {dep for dep in deps if isinstance(dep, str)}
    project = False
    reading = False
    for line, raw in enumerate(source.lines):
        if not reading:
            if raw.lstrip().startswith("["):
                project = bool(re.match(r"\s*\[\s*project\s*\]", raw))
            key = "dependencies" if project else r"project\s*\.\s*dependencies"
            if not re.match(rf"\s*{key}\s*=\s*\[", raw):
                continue
            reading = True
        for literal in DEPENDENCY_LITERAL.finditer(raw):
            if literal[2] in wanted:
                yield line, literal.start(2), literal[2]
        if "]" in DEPENDENCY_LITERAL.sub("", raw):
            break


def check_dependencies(source, text):
    for line, column, dep in requirements(source, text):
        match = REQUIREMENT.fullmatch(dep)
        if not match or not match[1][-1].isalnum():
            continue
        name = match[1]
        restrictions = specifiers(match[2])
        if restrictions is None:
            continue
        version = installed_version(package_key(name))
        if version is None:
            source.emit("JE001", line, column, dep, len(name))
        elif restrictions and not compatible(version, restrictions):
            source.emit("JE002", line, column, f"{dep} ({version})", len(dep))


def roles(source, text, first=0, offset=0):
    declared = set(re.findall(r"(?mi)^\s*\.\.\s+role::\s*([\w.-]+)", text))
    for i, line in enumerate(text.split("\n")):
        if i + first >= len(source.lines):
            break
        for match in ROLE.finditer(line):
            name = match[1]
            if name not in ROLES and name not in declared:
                source.emit("JE024", first + i, match.start(1) + (offset if i == 0 else 0), name, len(name))


def cell_names(body):
    names = {}
    for stmt in body:
        if isinstance(stmt, (ast.Assign, ast.AnnAssign)) and stmt.value is not None:
            targets = stmt.targets if isinstance(stmt, ast.Assign) else [stmt.target]
            for target in targets:
                for node in ast.walk(target):
                    if isinstance(node, ast.Name) and isinstance(node.ctx, ast.Store):
                        names.setdefault(node.id, node)
    return names


def notebook(source, text):
    doc = json.loads(text)
    if doc.get("nbformat", 4) != 4:
        return
    info = doc.get("metadata", {})
    language = info.get("language_info", {}).get("name") or info.get("kernelspec", {}).get("language", "python")
    if not language.lower().startswith("python"):
        return
    seen = set()
    for index, cell in enumerate(doc.get("cells", [])):
        if cell.get("cell_type") != "code":
            continue
        value = "".join(cell.get("source", "")).replace("\r\n", "\n")
        if value.lstrip().startswith("%%"):
            continue
        code = "\n".join("" if line.lstrip().startswith(("!", "%", "?")) else line for line in value.split("\n"))
        part = Source(source.report, source.path, value, source.rules, index)
        try:
            names = cell_names(ast.parse(code).body)
        except SyntaxError:
            source.report["skipped"] += 1
            continue
        for name, node in names.items():
            if name in seen and name != "_":
                part.at("JE012", node, name)
        seen.update(names)


def tokens(source, text):
    # 在舊版解析器上將 lazy 前綴換成等長空格，保留原本的位置與字串內容。
    # Hide lazy prefixes from older parsers, preserving positions and string literals.
    previous = None
    depth = 0
    lazy = set()
    lines = source.lines.copy()
    for token in tokenize.generate_tokens(io.StringIO(text).readline):
        row, col = token.start
        if previous and depth and previous.end[0] < row:
            line = previous.end[0] - 1
            if lines[line].endswith("\\") and previous.end[1] < len(lines[line]):
                source.emit("JE017", line, len(lines[line]) - 1)
        if (previous and previous.string == "lazy" and token.string in {"import", "from"}
                and row == previous.start[0]):
            start = previous.start[1]
            old = lines[row - 1]
            lazy.add((row, len(old[:start].encode("utf8"))))
            lines[row - 1] = old[:start] + token.string + " " * (col - start) + old[token.end[1]:]
        if token.type == tokenize.OP:
            depth += int(token.string in "([{") - int(token.string in ")]}")
        previous = token
    return "\n".join(lines), lazy


def literal_type(node):
    if isinstance(node, ast.Constant):
        return type(node.value).__name__
    for kind, name in ((ast.List, "list"), (ast.Dict, "dict"), (ast.Set, "set"), (ast.Tuple, "tuple")):
        if isinstance(node, kind):
            return name
    return None


def constant(node):
    if isinstance(node, ast.Constant):
        return type(node.value), node.value
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.USub, ast.UAdd)):
        if isinstance(node.operand, ast.Constant) and type(node.operand.value) in {int, float, complex}:
            value = node.operand.value
            return type(value), -value if isinstance(node.op, ast.USub) else value
    return None


def direct_body_nodes(function):
    pending = list(function.body)
    while pending:
        item = pending.pop()
        if isinstance(item, (ast.FunctionDef, ast.AsyncFunctionDef, ast.ClassDef, ast.Lambda)):
            continue
        yield item
        pending.extend(ast.iter_child_nodes(item))


def no_result(function):
    if function.decorator_list or isinstance(function, ast.AsyncFunctionDef):
        return False
    for item in direct_body_nodes(function):
        if isinstance(item, (ast.Yield, ast.YieldFrom, ast.Raise)):
            return False
        if isinstance(item, ast.Constant) and item.value is Ellipsis:
            return False
        if isinstance(item, ast.Return) and item.value is not None and constant(item.value) != (type(None), None):
            return False
    return True


def parameter_defaults(function):
    args = function.args
    positions = args.posonlyargs + args.args
    paired = list(zip(positions[len(positions) - len(args.defaults):], args.defaults, strict=True))
    paired += list(zip(args.kwonlyargs, args.kw_defaults, strict=True))
    return {arg.arg: constant(default) for arg, default in paired if constant(default) is not None}


def named_type(node):
    if isinstance(node, ast.Name) and node.id in BUILTIN_TYPES:
        return node.id
    return literal_type(node)


def check_docstring(source, node):
    if not node.body or not isinstance(node.body[0], ast.Expr):
        return
    value = node.body[0].value
    if not isinstance(value, ast.Constant) or not isinstance(value.value, str):
        return
    start = value.lineno - 1
    line = source.lines[start]
    offset = max(0, line.find(value.value.split("\n", 1)[0]))
    if "JE024" in source.rules:
        roles(source, value.value, start, offset)
    if not isinstance(node, (ast.FunctionDef, ast.AsyncFunctionDef)):
        return
    args = node.args
    names = args.posonlyargs + args.args + args.kwonlyargs
    types = {a.arg: named_type(a.annotation) for a in names}
    types[None] = named_type(node.returns)
    for name, default in parameter_defaults(node).items():
        if not types.get(name):
            types[name] = default[0].__name__
    if not types[None]:
        returns = {literal_type(item.value) for item in direct_body_nodes(node) if isinstance(item, ast.Return)}
        if len(returns) == 1:
            types[None] = next(iter(returns))
    for i, field in enumerate(value.value.split("\n")):
        if start + i >= len(source.lines):
            break
        match = TYPE_FIELD.fullmatch(field)
        if match and match[2] in BUILTIN_TYPES:
            expected = types.get(match[1])
            if expected and expected in BUILTIN_TYPES and match[2] != expected:
                column = match.start(2) + (offset if not i else 0)
                source.emit("JE011", start + i, column, f"{match[2]} / {expected}", len(match[2]))


@dataclass
class Binding:
    imported: str = ""
    lazy: bool = False
    inferred: str = ""
    old_style: bool = False
    plain_class: bool = False
    function: ast.FunctionDef | None = None
    no_result: bool = False


class Checker(ast.NodeVisitor):
    def __init__(self, source, lazy, parent=None, scope="module"):
        self.source = source
        self.lazy = lazy
        self.parent = parent
        self.scope = scope
        self.bound = {}
        self.shared = set()
        self.statement = None
        self.global_declarations = parent.global_declarations if parent else []

    def lookup(self, name):
        current = self
        while current:
            if name in current.bound:
                return current.bound[name]
            current = current.parent
        return None

    def bind(self, name, node, binding=None):
        if (name not in self.bound and self.scope == "function" and name not in self.shared
                and name != "_" and self.parent.lookup(name)):
            self.source.at("JE023", node, name)
        self.bound[name] = binding or Binding()

    def visit_Global(self, node):
        self.shared.update(node.names)
        if self.scope != "module" and "JE025" in self.source.rules:
            self.global_declarations.append(node)

    def visit_Nonlocal(self, node):
        self.shared.update(node.names)

    def visit_Name(self, node):
        if isinstance(node.ctx, ast.Store):
            self.bind(node.id, node)

    def qualified(self, node):
        if isinstance(node, ast.Name):
            binding = self.lookup(node.id)
            return binding.imported if binding else node.id
        if isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name):
            binding = self.lookup(node.value.id)
            if binding and binding.imported:
                return f"{binding.imported}.{node.attr}"
        return ""

    def infer(self, node):
        if isinstance(node, ast.Name):
            binding = self.lookup(node.id)
            return binding.inferred if binding else ""
        if isinstance(node, ast.Call):
            qualified = self.qualified(node.func)
            if qualified in {"pandas.Series", "pandas.DataFrame"}:
                return qualified
            if qualified in {"pandas.read_csv", "pandas.read_table"} and not any(
                arg.arg in {None, "chunksize", "iterator"} for arg in node.keywords
            ):
                return "pandas.DataFrame"
            if qualified in BUILTIN_TYPES:
                return qualified
            if isinstance(node.func, ast.Name):
                binding = self.lookup(node.func.id)
                if binding and binding.plain_class:
                    return f"class:{node.func.id}"
        return literal_type(node) or ""

    def visit_Import(self, node):
        lazy = (node.lineno, node.col_offset) in self.lazy
        if lazy and (self.scope != "module" or self.statement is not node
                     or getattr(node, "module", None) == "__future__" or any(a.name == "*" for a in node.names)):
            self.source.at("JE008", node)
        for alias in node.names:
            local = alias.asname or alias.name.split(".")[0]
            imported = alias.name
            if isinstance(node, ast.ImportFrom):
                imported = f"{node.module}.{alias.name}"
            elif not alias.asname:
                imported = local
            previous = self.bound.get(local)
            if lazy and previous and previous.imported == imported:
                self.source.at("JE009", node, local)
            self.bind(local, alias, Binding(imported=imported, lazy=lazy))

    visit_ImportFrom = visit_Import

    def visit_Subscript(self, node):
        if (isinstance(node.value, ast.Call) and self.qualified(node.value.func) in {"globals", "locals", "vars"}
                and not node.value.args and isinstance(node.slice, ast.Constant) and isinstance(node.slice.value, str)):
            binding = self.lookup(node.slice.value)
            if binding and binding.lazy:
                self.source.at("JE010", node, node.slice.value)
        self.generic_visit(node)

    def visit_Assign(self, node):
        self.visit(node.value)
        inferred = self.infer(node.value)
        for target in node.targets:
            if isinstance(target, ast.Name):
                self.bind(target.id, target, Binding(inferred=inferred))
            else:
                self.visit(target)

    def visit_AnnAssign(self, node):
        if node.value is not None:
            self.visit(node.value)
        if isinstance(node.target, ast.Name):
            inferred = self.qualified(node.annotation) or self.infer(node.value)
            self.bind(node.target.id, node.target, Binding(inferred=inferred))

    def visit_ClassDef(self, node):
        members = {f.name for f in node.body if isinstance(f, (ast.FunctionDef, ast.AsyncFunctionDef))}
        plain = not node.decorator_list and not node.bases and not node.keywords
        inherited = any(b and b.old_style for b in (self.lookup(base.id) for base in node.bases if isinstance(base, ast.Name)))
        if plain:
            self.source.at("JE013", node, node.name)
        elif inherited and all(isinstance(base, ast.Name) and self.lookup(base.id)
                               and self.lookup(base.id).old_style for base in node.bases):
            self.source.at("JE014", node, node.name)
        if plain and "__init__" not in members:
            self.source.at("JE015", node, node.name)
        binding = Binding(old_style=plain or inherited, plain_class=plain and not members & {"__str__", "__repr__"})
        self.bind(node.name, node, binding)
        child = Checker(self.source, self.lazy, self, "class")
        child.check_body(node)

    def visit_FunctionDef(self, node):
        decorators = {self.qualified(d) for d in node.decorator_list} & CLASS_DECORATORS
        if len(decorators) > 1:
            self.source.at("JE016", node, node.name)
        if decorators and self.scope != "class":
            self.source.at("JE018", node, ", ".join(sorted(decorators)))
        for value in node.args.defaults + node.args.kw_defaults:
            if value is not None:
                self.visit(value)
        binding = Binding(function=node, no_result="JE020" in self.source.rules and no_result(node))
        self.bind(node.name, node, binding)
        parent = self.parent if self.scope == "class" else self
        child = Checker(self.source, self.lazy, parent, "function")
        args = node.args
        for arg in args.posonlyargs + args.args + args.kwonlyargs + [args.vararg, args.kwarg]:
            if arg:
                child.bind(arg.arg, arg, Binding(inferred=self.qualified(arg.annotation)))
        child.check_body(node)

    visit_AsyncFunctionDef = visit_FunctionDef

    def visit_Lambda(self, node):
        # 作用域不明時略過推斷，避免把外層繫結帶進區域變數。
        # Skip uncertain scopes instead of carrying outer bindings into unrelated local variables.
        pass

    visit_ListComp = visit_Lambda
    visit_SetComp = visit_Lambda
    visit_DictComp = visit_Lambda
    visit_GeneratorExp = visit_Lambda

    def check_body(self, node):
        if self.source.rules & {"JE011", "JE024"}:
            check_docstring(self.source, node)
        for self.statement in node.body:
            self.visit(self.statement)

    def visit_BinOp(self, node):
        if isinstance(node.op, (ast.Div, ast.FloorDiv, ast.Mod)):
            right = constant(node.right)
            formatted = isinstance(node.op, ast.Mod) and self.infer(node.left) not in NUMERIC
            if not formatted and right and right[0].__name__ in NUMERIC and right[1] == 0:
                self.source.at("JE005", node.right)
        self.generic_visit(node)

    def truth(self, expr):
        if self.infer(expr) in {"pandas.Series", "pandas.DataFrame"}:
            self.source.at("JE004", expr)

    def visit_If(self, node):
        self.truth(node.test)
        self.generic_visit(node)

    visit_While = visit_If
    visit_Assert = visit_If
    visit_IfExp = visit_If

    def visit_UnaryOp(self, node):
        if isinstance(node.op, ast.Not):
            self.truth(node.operand)
        self.generic_visit(node)

    def visit_BoolOp(self, node):
        for value in node.values[:-1]:
            self.truth(value)
        self.generic_visit(node)

    def visit_Expr(self, node):
        if isinstance(node.value, ast.Call):
            self.call(node.value, used=False)
        else:
            self.generic_visit(node)

    def visit_Call(self, node):
        self.call(node, used=True)

    def call(self, node, used):
        name = self.qualified(node.func)
        if isinstance(node.func, ast.Attribute) and node.func.attr == "tolist":
            if self.infer(node.func.value) == "pandas.Series":
                self.source.at("JE003", node.func, "Series.to_list()")
        if name == "bool" and len(node.args) == 1:
            self.truth(node.args[0])
        if name == "str" and len(node.args) == 1 and self.infer(node.args[0]).startswith("class:"):
            self.source.at("JE007", node)
        if name in {"typing.cast", "typing_extensions.cast"} and len(node.args) == 2:
            wanted, actual = self.qualified(node.args[0]), self.infer(node.args[1])
            if wanted in BUILTIN_TYPES and actual in BUILTIN_TYPES:
                if wanted == actual:
                    self.source.at("JE022", node, wanted)
                elif not {wanted, actual} <= NUMERIC:
                    self.source.at("JE021", node, f"{actual} → {wanted}")
        binding = self.lookup(node.func.id) if isinstance(node.func, ast.Name) else None
        if binding and binding.function and not binding.function.decorator_list:
            if used and binding.no_result:
                self.source.at("JE020", node, node.func.id)
            if "JE006" in self.source.rules:
                self.check_defaults(binding.function, node)
        self.generic_visit(node)

    def check_defaults(self, function, node):
        if any(isinstance(a, ast.Starred) for a in node.args) or any(k.arg is None for k in node.keywords):
            return
        args = function.args
        positions = args.posonlyargs + args.args
        defaults = parameter_defaults(function)
        given = {a.arg: value for a, value in zip(positions, node.args, strict=False)}
        positional_only = {arg.arg for arg in args.posonlyargs}
        given.update({k.arg: k.value for k in node.keywords if k.arg not in positional_only})
        for name, value in given.items():
            if name in defaults and defaults[name] == constant(value):
                self.source.at("JE006", value, name)


def python_source(source, text):
    if "JE019" in source.rules and not text.isascii():
        header = source.lines[:2] if re.match(r"\s*(?:#|$)", source.lines[0]) else source.lines[:1]
        if not any(COOKIE.search(row) for row in header):
            source.emit("JE019", 0, 0)
    lazy = set()
    if "JE017" in source.rules or "lazy" in text:
        text, lazy = tokens(source, text)
    tree = ast.parse(text)
    if any(index == MAX_AST_NODES for index, _ in enumerate(ast.walk(tree))):
        raise ValueError("too many nodes")
    checker = Checker(source, lazy)
    checker.check_body(tree)
    # 模組層級的繫結可能在函式之後才宣告。
    # A global may be declared at module scope after the function that refers to it.
    if "*" not in checker.bound:
        for statement in checker.global_declarations:
            for name in statement.names:
                if name not in checker.bound:
                    source.at("JE025", statement, name)


def check_file(report, path, rules, documents):
    if not rules:
        return
    filename = Path(path)
    ext = filename.suffix.lower()
    size = MAX_BYTES
    if ext in {".py", ".pyi", ".pyw"}:
        check = python_source
    elif ext == ".ipynb" and "JE012" in rules:
        check, size = notebook, MAX_NOTEBOOK_BYTES
    elif ext in {".rst", ".rest"} and "JE024" in rules:
        check = roles
    elif (filename.name.lower() == "pyproject.toml" or ext == ".txt") and rules & {"JE001", "JE002"}:
        check = check_dependencies
    else:
        return
    if path in documents:
        text = documents[path]
    else:
        with filename.open("rb") as stream:
            data = stream.read(size + 1)
        if len(data) > size:
            raise ValueError("file too large")
        text = data.decode("utf-8")
    if text.startswith("\ufeff"):
        text = text[1:]
        rules = rules - {"JE019"}
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    check(Source(report, path, text, rules), text)


def analyze(request):
    report = {"diagnostics": [], "skipped": 0, "truncated": False,
              "limit": min(request.get("limit", MAX_DIAGNOSTICS), MAX_DIAGNOSTICS)}
    defaults = set(request["rules"])
    profiles = request.get("profiles", {})
    documents = request.get("documents", {})
    for index, path in enumerate(request["files"]):
        if index >= MAX_FILES:
            report["truncated"] = True
            break
        try:
            rules = set(profiles[path]) if path in profiles else defaults
            check_file(report, path, rules, documents)
        except FullReport:
            report["truncated"] = True
            break
        except (OSError, ValueError, RecursionError, SyntaxError, tokenize.TokenError, OverflowError,
                KeyError, TypeError, AttributeError, IndexError):
            report["skipped"] += 1
    return report


if __name__ == "__main__":
    result = analyze(json.load(sys.stdin.buffer))
    sys.stdout.buffer.write(json.dumps(result, ensure_ascii=False).encode("utf8"))
