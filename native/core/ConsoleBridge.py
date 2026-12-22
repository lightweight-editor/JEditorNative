"""Python Console 的變數橋接：在使用者的直譯器裡執行，每個敘述跑完後把全域變數的摘要寫進另一個資料夾。
The Python Console variables bridge. It runs inside the user's interpreter and, after each statement,
writes a summary of the console's globals to a side-channel folder, never to the terminal, so nothing
the user prints can be mistaken for a snapshot.

用法 / Usage: python -i -c "__import__('runpy').run_path(__import__('sys').argv[1], run_name='_jeditor_console')" BRIDGE
保留 Python 自己的互動介面（3.13 起的新 REPL 也是），只換掉 sys.ps1：每次顯示主提示字元就代表上一個敘述跑完了。
Python's own interactive loop is kept (the new 3.13 REPL too); only sys.ps1 is replaced, because the
primary prompt is shown exactly when the previous statement has finished.

通道協定 1 / Channel protocol 1 (the folder comes from JEDITOR_CONSOLE_CHANNEL):
- `enabled` 存在時才計算摘要（變數窗格隱藏時不花時間）/ snapshots are computed only while `enabled` exists.
- 橋接寫 `snapshot-<seq>.json`，seq 遞增 / the bridge writes `snapshot-<seq>.json` with an increasing seq.
- 編輯器寫 `request-<id>.json` = {"id": id, "path": [name, index, ...]}，橋接回 `children-<id>.json`；
  空路徑代表重新送一份摘要 / the editor writes requests, answered by `children-<id>.json`; an empty
  path asks for a fresh snapshot.
- 設值協定 1 / Set protocol 1: a request with `"kind": "set"` also carries `value`, the source of a Python
  literal. The bridge reads it with `ast.literal_eval`, so nothing is run, and assigns it to a top-level name
  or to an item of a plain `list` or `dict`. Success publishes a fresh snapshot; a failure is answered by
  `children-<id>.json` with the path and an `error`.
- 資料檢視協定 1 / Data protocol 1: a request with `"kind": "data"` also carries `rows` and `columns`
  ([start, count]), `slice` (the leading indexes of an array above two dimensions), `header` and
  `maxChars`; it is answered by `data-<id>.json` with the shape, the column headers when asked and only
  that window of rows, under value-length, size and time limits (see data_window). The debugger runs the
  same code through `data_window_json` inside an evaluate request.
檔案都先寫到暫存名稱再改名，讀的一方永遠看不到寫到一半的檔案。
Every file is written under a temporary name and renamed, so a reader never sees half a file.
"""

import os
import sys

# 專案資料夾可能有自己的 json.py 等檔案；橋接自己的匯入只看標準函式庫，之後還原搜尋路徑。
# The project folder may hold its own json.py and the like: the bridge's own imports skip it, and the search
# path is restored afterwards.
_original_path = sys.path[:]
try:
    _here = os.path.normcase(os.getcwd())
    sys.path[:] = [entry for entry in sys.path if entry and os.path.normcase(os.path.abspath(entry)) != _here]
    import ast
    import atexit
    import json
    import math
    import reprlib
    import threading
    import time
    import traceback
    import types
finally:
    sys.path[:] = _original_path

PROTOCOL = 1
DATA_PROTOCOL = 1
CHANNEL_ENV = "JEDITOR_CONSOLE_CHANNEL"
IPYTHON_ENV = "JEDITOR_CONSOLE_IPYTHON"
ENABLED_FILE = "enabled"
SNAPSHOT_PREFIX = "snapshot-"
CHILDREN_PREFIX = "children-"
REQUEST_PREFIX = "request-"
DATA_PREFIX = "data-"
DATA_KIND = "data"
SET_KIND = "set"
JSON_SUFFIX = ".json"
MAX_VARIABLES = 300
MAX_CHILDREN = 100
MAX_VALUE_CHARS = 200
MAX_NAME_CHARS = 120
MAX_TYPE_CHARS = 80
MAX_PATH_DEPTH = 32
MAX_REQUEST_BYTES = 4096
MAX_REQUEST_DIGITS = 18
MAX_CONTAINER_ITEMS = 10
MAX_REPR_LEVEL = 3
VALUE_SECONDS = 0.1
SNAPSHOT_SECONDS = 1.0
POLL_SECONDS = 0.2
NEW_REPL_VERSION = (3, 13)
# 資料檢視的上限：一次最多這麼多列與欄、每格的字數、整份回覆的字數與時間。
# Data view limits: rows and columns per request, characters per cell, characters and time per answer.
DATA_PAGE_ROWS = 100
MAX_DATA_ROWS = 1000
MAX_DATA_COLUMNS = 200
MAX_CELL_CHARS = 100
MIN_DATA_CHARS = 1000
MAX_DATA_CHARS = 2000000
MAX_DIMENSIONS = 32
MAX_PROBE_ROWS = 1000
MAX_STATS_ITEMS = 100000
CELL_OVERHEAD = 3
NUMBER_CHARS = 24
DATA_SECONDS = 1.0
EXACT_INTEGER = 2**53
NUMERIC_KINDS = "iuf"
SKIPPED = "..."
TIMED_OUT = "<timed out>"
BANNER = 'Type "help", "copyright", "credits" or "license" for more information.'

# 直接取型別上的 C 描述器，不經過可能被使用者覆寫的屬性查找（__getattr__、property、metaclass）。
# The C descriptors are taken straight from `type`, bypassing attribute lookup that user code may override
# (__getattr__, properties, metaclasses).
_TYPE_NAME = type.__dict__["__name__"]
_TYPE_MRO = type.__dict__["__mro__"]
_TYPE_DICT = type.__dict__["__dict__"]
_TYPE_MODULE = type.__dict__["__module__"]
_DESCRIPTOR_TYPES = (types.GetSetDescriptorType, types.MemberDescriptorType)
_CONTAINER_BASES = (dict, list, tuple, set, frozenset)
_PLAIN_REPRS = frozenset({list, tuple, dict, set, frozenset, str, bytes, bytearray, int})
_TRUSTED_FILES = frozenset(path for path in (globals().get("__file__"), reprlib.__file__) if path)


class Deadline(BaseException):
    """在時間預算用完的使用者程式碼裡拋出；不是 Exception，`except Exception` 攔不住。
    Raised inside user code that ran past its budget; not an Exception, so `except Exception` lets it through.
    """


def run_with_deadline(function, seconds):
    """執行 function，其中的 Python 程式碼超過 seconds 就中斷（C 迴圈無法中斷）。
    Run function, interrupting the Python code inside it after `seconds` (a C loop cannot be interrupted).
    """
    end = time.monotonic() + max(seconds, 0.0)

    def tracer(frame, event, arg):
        if time.monotonic() > end:
            raise Deadline
        # 自己與 reprlib 的程式碼有界，不逐行追蹤，只在呼叫時檢查 / Our own code and reprlib's are bounded: they are
        # checked on calls only, not traced line by line.
        return None if frame.f_code.co_filename in _TRUSTED_FILES else tracer

    previous = sys.gettrace()
    sys.settrace(tracer)
    try:
        return function()
    finally:
        sys.settrace(previous)


class Budget:
    """一份摘要的總時間；用完之後剩下的值不再計算。
    The total time of one snapshot; once spent, the remaining values are not computed.
    """

    def __init__(self, seconds):
        self.end = time.monotonic() + seconds

    def remaining(self):
        return self.end - time.monotonic()


def clip(text, limit):
    return text if len(text) <= limit else text[: max(limit - len(SKIPPED), 0)] + SKIPPED


def type_name(value):
    try:
        return clip(_TYPE_NAME.__get__(type(value)), MAX_TYPE_CHARS)
    except Exception:
        return "?"


class SafeRepr(reprlib.Repr):
    """reprlib 只處理內建型別；其他物件只呼叫型別上的 __repr__，不經過實例的屬性查找。
    reprlib handles only the built-in types; any other object gets its type's own __repr__, never an
    attribute looked up on the instance.
    """

    def __init__(self):
        super().__init__()
        self.maxlevel = MAX_REPR_LEVEL
        self.maxlist = self.maxtuple = self.maxset = self.maxfrozenset = MAX_CONTAINER_ITEMS
        self.maxdict = self.maxdeque = self.maxarray = MAX_CONTAINER_ITEMS
        self.maxstring = self.maxlong = self.maxother = MAX_VALUE_CHARS

    def repr1(self, x, level):
        # reprlib 依型別「名稱」分派，名叫 dict 的使用者類別會被當成 dict；只讓真正的內建型別走那條路。
        # reprlib dispatches on the type's *name*, so a user class called dict would pass as one; only the real
        # built-in types take that path.
        if type(x) in _PLAIN_REPRS:
            try:
                return super().repr1(x, level)
            except ValueError:
                # 超過 int 轉字串的位數上限 / Past the int-to-string digit limit.
                return "<%s with %d bits>" % (type_name(x), int.bit_length(x)) if type(x) is int else SKIPPED
        return self.repr_instance(x, level)

    def repr_instance(self, x, level):
        try:
            text = type(x).__repr__(x)
        except Deadline:
            raise
        except Exception:
            return "<%s object>" % type_name(x)
        return clip(text, self.maxother) if type(text) is str else "<%s object>" % type_name(x)


_SAFE_REPR = SafeRepr()


def safe_repr(value, limit=MAX_VALUE_CHARS):
    return clip(_SAFE_REPR.repr(value), limit)


def container_base(kind):
    for base in _CONTAINER_BASES:
        if issubclass(kind, base):
            return base
    return None


def find_on_type(kind, name):
    for klass in _TYPE_MRO.__get__(kind):
        namespace = _TYPE_DICT.__get__(klass)
        if name in namespace:
            return namespace[name]
    return None


def instance_namespace(value):
    """實例自己的 __dict__（類別則是類別的命名空間），只經過 C 描述器；沒有就回傳 None。
    The instance's own __dict__ (a class's namespace for a class), read through C descriptors only; None
    when there is none.
    """
    kind = type(value)
    if issubclass(kind, type):
        return _TYPE_DICT.__get__(value)
    descriptor = find_on_type(kind, "__dict__")
    if type(descriptor) not in _DESCRIPTOR_TYPES:
        return None
    try:
        namespace = descriptor.__get__(value, kind)
    except Exception:
        return None
    return namespace if type(namespace) is dict else None


def slot_items(value):
    for klass in _TYPE_MRO.__get__(type(value)):
        namespace = _TYPE_DICT.__get__(klass)
        slots = namespace.get("__slots__", ())
        slots = (slots,) if type(slots) is str else slots
        if type(slots) not in (tuple, list):
            continue
        for name in slots:
            descriptor = namespace.get(name) if type(name) is str else None
            if type(descriptor) is types.MemberDescriptorType:
                try:
                    yield name, descriptor.__get__(value, type(value))
                except AttributeError:
                    continue


def attribute_items(value):
    """物件的屬性：__dict__ 與 __slots__ 裡的值。不讀 property，也不呼叫 __getattr__，所以不會執行使用者程式碼。
    An object's attributes: the values in __dict__ and __slots__. Properties are not read and __getattr__ is
    never called, so no user code runs.
    """
    namespace = instance_namespace(value)
    if namespace is not None:
        for name in list(namespace.keys()):
            if type(name) is str and not (name.startswith("__") and name.endswith("__")):
                try:
                    yield name, namespace[name]
                except KeyError:
                    continue
    yield from slot_items(value)


def child_pairs(value):
    """(標籤, 子值, 標籤是否為 dict 鍵) 的清單，最多 MAX_CHILDREN 個，以及是否還有更多。
    A list of (label, child, label-is-a-dict-key) of at most MAX_CHILDREN, and whether more were left out.
    """
    base = container_base(type(value))
    if base is dict:
        source = ((key, child, True) for key, child in dict.items(value))
    elif base is not None:
        source = ((index, child, False) for index, child in enumerate(base.__iter__(value)))
    else:
        source = ((name, child, False) for name, child in attribute_items(value))
    pairs = []
    for pair in source:
        if len(pairs) == MAX_CHILDREN:
            return pairs, True
        pairs.append(pair)
    return pairs, False


def has_children(value):
    kind = type(value)
    base = container_base(kind)
    if base is not None:
        return base.__len__(value) > 0
    if kind in _PLAIN_REPRS or kind in (bool, float, complex, type(None)):
        return False
    return next(iter(attribute_items(value)), None) is not None


def describe(name, value, budget):
    """一列變數：名稱、型別、值的預覽、長度與能否展開。
    One variable row: name, type, value preview, length and whether it expands.
    """
    entry = {"name": clip(name, MAX_NAME_CHARS), "type": type_name(value), "value": SKIPPED, "expandable": False}
    base = container_base(type(value))
    if base is not None:
        entry["count"] = base.__len__(value)
    if budget.remaining() <= 0:
        return entry
    # 值太慢也照樣判斷能不能展開：卡住的 __repr__ 不影響看屬性 / Expandability is decided even when the value
    # was too slow: a stuck __repr__ does not stop the attributes from being shown.
    entry["value"] = guarded(lambda: safe_repr(value), budget, TIMED_OUT)
    entry["expandable"] = guarded(lambda: has_children(value), budget, False) is True
    return entry


def guarded(function, budget, fallback):
    try:
        return run_with_deadline(function, min(VALUE_SECONDS, budget.remaining()))
    except Deadline:
        return fallback
    except Exception as error:
        return fallback if fallback is not TIMED_OUT else "<%s>" % type_name(error)


def label_text(label, is_key, budget):
    if not is_key:
        return str(label)
    return guarded(lambda: safe_repr(label, MAX_NAME_CHARS), budget, SKIPPED)


def ipython_internal(name):
    """IPython 自己的歷史變數：_、__、_i、_ii、_5、_i5、_oh、_ih、_dh。
    IPython's own history names: _, __, _i, _ii, _5, _i5, _oh, _ih, _dh.
    """
    rest = name[1:] if name.startswith("_") else None
    if rest is None:
        return False
    stripped = rest[1:] if rest.startswith("i") else rest
    return rest.strip("_") == "" or rest.strip("i") == "" or stripped.isdigit() or rest in ("oh", "ih", "dh")


def snapshot(namespace, hidden=lambda name: False):
    names = sorted(
        name for name in list(namespace.keys())
        if type(name) is str and not (name.startswith("__") and name.endswith("__")) and not hidden(name)
    )
    budget = Budget(SNAPSHOT_SECONDS)
    variables = []
    for name in names[:MAX_VARIABLES]:
        try:
            value = namespace[name]
        except KeyError:
            continue
        variables.append(describe(name, value, budget))
    return {"protocol": PROTOCOL, "variables": variables, "truncated": len(names) > MAX_VARIABLES}


def resolve(namespace, path):
    if not path or type(path[0]) is not str or len(path) > MAX_PATH_DEPTH:
        raise LookupError("bad path")
    value = namespace[path[0]]
    for index in path[1:]:
        if type(index) is not int or not 0 <= index < MAX_CHILDREN:
            raise LookupError("bad index")
        pairs, _ = run_with_deadline(lambda current=value: child_pairs(current), VALUE_SECONDS)
        value = pairs[index][1]
    return value


def assign(namespace, path, source):
    """把字面值 source 指定給 path：頂層名稱，或內建 list、dict 裡的一項；不執行任何程式碼。
    Assign the literal source to path: a top-level name, or one item of a built-in list or dict; no code runs.
    """
    if type(source) is not str:
        raise TypeError("the value must be text")
    value = ast.literal_eval(source)
    if not path or type(path[0]) is not str or len(path) > MAX_PATH_DEPTH:
        raise LookupError("bad path")
    if len(path) == 1:
        namespace[path[0]] = value
        return
    parent = resolve(namespace, path[:-1])
    index = path[-1]
    # 只接受確切的 list 與 dict：子類別的 __setitem__ 是使用者的程式碼 / Only exact lists and dicts: a subclass's
    # __setitem__ is user code.
    if type(parent) not in (list, dict) or type(index) is not int or not 0 <= index < MAX_CHILDREN:
        raise TypeError("only names and items of a list or dict can be set")
    pairs, _ = run_with_deadline(lambda: child_pairs(parent), VALUE_SECONDS)
    label = pairs[index][0]
    run_with_deadline(lambda: type(parent).__setitem__(parent, label, value), VALUE_SECONDS)


def children(namespace, path):
    budget = Budget(SNAPSHOT_SECONDS)
    value = resolve(namespace, path)
    pairs, truncated = run_with_deadline(lambda: child_pairs(value), VALUE_SECONDS)
    entries = [describe(label_text(label, is_key, budget), child, budget) for label, child, is_key in pairs]
    return {"protocol": PROTOCOL, "path": path, "children": entries, "truncated": truncated}


def class_from(module, name):
    """已載入模組裡的類別；沒載入就是 None。橋接自己絕不匯入 pandas、numpy 或 polars。
    A class from an already loaded module, None otherwise. The bridge never imports pandas, numpy or polars.
    """
    owner = sys.modules.get(module)
    found = getattr(owner, name, None) if owner is not None else None
    return found if isinstance(found, type) else None


def instance_of(value, module, name):
    klass = class_from(module, name)
    return klass is not None and issubclass(type(value), klass)


def dtype_kind(dtype):
    kind = getattr(dtype, "kind", "O")
    return kind if type(kind) is str and len(kind) == 1 else "O"


def int_list(raw, most):
    return [number for number in raw if type(number) is int and number >= 0][:most] if type(raw) is list else []


def finite_range(values):
    """數值欄最小與最大的有限值，給熱度圖用；沒有有限值時回傳 None。
    The smallest and largest finite values of a numeric column, for the heat map; None when there are none.
    """
    numpy = sys.modules.get("numpy")
    if numpy is None:
        return None
    flat = numpy.asarray(values, dtype="float64").ravel()
    finite = flat[numpy.isfinite(flat)]
    return [float(finite.min()), float(finite.max())] if finite.size else None


class FrameTable:
    """pandas DataFrame：只切出要的那一塊，不複製整個表 / Only the requested block is sliced, never the whole frame."""

    kind = "DataFrame"

    def __init__(self, frame):
        self.frame = frame
        self.rows, self.cols = len(frame.index), len(frame.columns)
        self.dims, self.slice = [self.rows, self.cols], []

    def columns(self, positions):
        dtypes, names = self.frame.dtypes, self.frame.columns
        return [(names[position], str(dtypes.iloc[position]), dtype_kind(dtypes.iloc[position])) for position in positions]

    def stats(self, position):
        return finite_range(self.frame.iloc[:, position].to_numpy(dtype="float64", na_value=math.nan))

    def window(self, rows, columns):
        part = self.frame.iloc[rows.start : rows.stop, columns.start : columns.stop]
        if not len(columns):
            return ((label, ()) for label in part.index)
        labels = part.index
        return ((labels[offset], cells) for offset, cells in enumerate(part.itertuples(index=False, name=None)))


class SeriesTable:
    """pandas Series：一欄，名稱是 Series 的名稱 / One column named after the series."""

    kind = "Series"

    def __init__(self, series):
        self.series = series
        self.rows, self.cols = len(series), 1
        self.dims, self.slice = [self.rows], []

    def columns(self, positions):
        name, dtype = self.series.name, self.series.dtype
        return [(0 if name is None else name, str(dtype), dtype_kind(dtype)) for _ in positions]

    def stats(self, position):
        return finite_range(self.series.to_numpy(dtype="float64", na_value=math.nan))

    def window(self, rows, columns):
        part = self.series.iloc[rows.start : rows.stop]
        labels, width = part.index, len(columns)
        return ((labels[offset], (item,)[:width]) for offset, item in enumerate(part))


def numbered(rows, block):
    # 不用 zip(strict=)：橋接也要在 3.10 以前的直譯器裡跑 / No zip(strict=): the bridge also runs on
    # interpreters older than 3.10.
    return ((rows.start + offset, cells) for offset, cells in enumerate(block))


class ArrayTable:
    """numpy 陣列：一維是一欄，超過二維時由 slice 選出前面各維的索引。
    A numpy array: one dimension is one column; above two, `slice` picks the index of each leading dimension.
    """

    kind = "ndarray"

    def __init__(self, array, leading):
        dims = [int(size) for size in array.shape]
        self.dims, self.slice, self.array = dims, [], None
        if len(dims) > 2:
            if len(dims) > MAX_DIMENSIONS or 0 in dims[:-2]:
                self.rows = self.cols = 0
                return
            wanted = (leading + [0] * len(dims))[: len(dims) - 2]
            self.slice = [min(wanted[axis], dims[axis] - 1) for axis in range(len(wanted))]
            array = array[tuple(self.slice)]
        elif len(dims) < 2:
            array = array.reshape(-1, 1) if dims else array.reshape(1, 1)
        self.array = array
        self.rows, self.cols = (int(size) for size in array.shape)

    def columns(self, positions):
        if self.array is None:
            return []
        dtype = self.array.dtype
        return [(position, str(dtype), dtype_kind(dtype)) for position in positions]

    def stats(self, position):
        return finite_range(self.array[:, position])

    def window(self, rows, columns):
        if self.array is None:
            return iter(())
        block = self.array[rows.start : rows.stop, columns.start : columns.stop]
        # 日期的 tolist 會變成奈秒整數，先轉成文字 / tolist turns dates into nanosecond integers: text first.
        if dtype_kind(block.dtype) in "Mm":
            block = block.astype(str)
        return numbered(rows, block.tolist())


def polars_kind(dtype):
    try:
        if dtype.is_float():
            return "f"
        if dtype.is_integer():
            return "i"
    except Exception:
        return "O"
    return "O"


class PolarsTable:
    """polars DataFrame；索引就是列號 / A polars DataFrame, indexed by row number."""

    kind = "polars"

    def __init__(self, frame):
        self.frame = frame
        self.rows, self.cols = int(frame.height), int(frame.width)
        self.dims, self.slice = [self.rows, self.cols], []

    def columns(self, positions):
        names, dtypes = self.frame.columns, self.frame.dtypes
        return [(names[position], str(dtypes[position]), polars_kind(dtypes[position])) for position in positions]

    def stats(self, position):
        return finite_range(self.frame.to_series(position).to_numpy())

    def window(self, rows, columns):
        names = self.frame.columns[columns.start : columns.stop]
        if not names:
            return ((row, ()) for row in rows)
        return numbered(rows, self.frame.slice(rows.start, len(rows)).select(names).rows())


LIST_DTYPES = {"b": "bool", "i": "int", "f": "float", "U": "str"}


def python_kind(value):
    return {bool: "b", int: "i", float: "f", str: "U"}.get(type(value), "O")


class ListTable:
    """串列或元組：元素是串列或元組時是一列，否則是只有一格的列；只經過內建型別自己的方法。
    A list or tuple: an element that is a list or tuple is a row, anything else a one-cell row; only the
    built-in types' own methods are used.
    """

    kind = "list"

    def __init__(self, items, base):
        self.items, self.base = items, base
        self.rows = base.__len__(items)
        probe = range(min(self.rows, MAX_PROBE_ROWS))
        self.cols = max((self.width(self.item(row)) for row in probe), default=0)
        self.dims, self.slice = [self.rows, self.cols], []

    def item(self, row):
        return self.base.__getitem__(self.items, row)

    @staticmethod
    def width(item):
        base = container_base(type(item))
        return base.__len__(item) if base in (list, tuple) else 1

    @staticmethod
    def part(item, columns):
        base = container_base(type(item))
        if base in (list, tuple):
            return base.__getitem__(item, slice(columns.start, columns.stop))
        return (item,)[columns.start : columns.stop]

    def columns(self, positions):
        probe = [self.part(self.item(row), positions) for row in range(min(self.rows, MAX_PROBE_ROWS))]
        result = []
        for offset, position in enumerate(positions):
            kinds = {python_kind(cells[offset]) for cells in probe if offset < len(cells) and cells[offset] is not None}
            kind = next(iter(kinds)) if len(kinds) == 1 else "f" if kinds and kinds <= {"i", "f"} else "O"
            result.append((position, LIST_DTYPES.get(kind, "object"), kind))
        return result

    def stats(self, position):
        numbers = []
        for row in range(min(self.rows, MAX_STATS_ITEMS)):
            cells = self.part(self.item(row), range(position, position + 1))
            if cells and type(cells[0]) in (int, float):
                try:
                    number = float(cells[0])
                except OverflowError:
                    continue
                if math.isfinite(number):
                    numbers.append(number)
        return [min(numbers), max(numbers)] if numbers else None

    def window(self, rows, columns):
        return ((row, self.part(self.item(row), columns)) for row in rows)


def table_of(value, leading):
    if instance_of(value, "pandas", "DataFrame"):
        return FrameTable(value)
    if instance_of(value, "pandas", "Series"):
        return SeriesTable(value)
    if instance_of(value, "numpy", "ndarray"):
        return ArrayTable(value, leading)
    if instance_of(value, "polars", "DataFrame"):
        return PolarsTable(value)
    base = container_base(type(value))
    if base in (list, tuple):
        return ListTable(value, base)
    raise TypeError("%s cannot be shown as a table" % type_name(value))


def plain_text(item):
    if container_base(type(item)) is not None or type(item) in _PLAIN_REPRS:
        return safe_repr(item, MAX_CELL_CHARS)
    text = type(item).__str__(item)
    return clip(text, MAX_CELL_CHARS) if type(text) is str else "<%s object>" % type_name(item)


def plain_guard(function):
    """除錯器裡不能用 sys.settrace（除錯器自己在用），只攔例外 / In the debugger sys.settrace belongs to the
    debugger, so only exceptions are caught.
    """
    try:
        return function()
    except Exception as error:
        return "<%s>" % type_name(error)


class CellWriter:
    """一格的 JSON 值：有限的數字照原樣，其他都是截短的文字；使用者的 __str__ 經過 guard。
    One cell as JSON: finite numbers as they are, anything else as clipped text; user __str__ goes through guard.
    """

    def __init__(self, guard, budget):
        self.guard = guard
        self.budget = budget
        self.generic = class_from("numpy", "generic")

    def value(self, item):
        kind = type(item)
        if self.generic is not None and issubclass(kind, self.generic):
            if dtype_kind(item.dtype) not in "biuf":
                return clip(str(item), MAX_CELL_CHARS)
            item = item.item()
            kind = type(item)
        if kind is bool or item is None:
            return str(item)
        if kind is int:
            return item if -EXACT_INTEGER <= item <= EXACT_INTEGER else safe_repr(item, MAX_CELL_CHARS)
        if kind is float:
            return item if math.isfinite(item) else repr(item)
        if kind is str:
            return clip(item, MAX_CELL_CHARS)
        return self.guard(lambda: plain_text(item))

    def text(self, item):
        value = self.value(item)
        return value if type(value) is str else str(value)


def cell_size(value):
    return (len(value) if type(value) is str else NUMBER_CHARS) + CELL_OVERHEAD


def window_range(raw, total, limit, default):
    values = int_list(raw, 2)
    start = min(values[0], total) if values else 0
    count = values[1] if len(values) == 2 else default
    return range(start, start + max(0, min(count, limit, total - start)))


def column_entries(table, columns, writer):
    entries = []
    for offset, (name, dtype, kind) in enumerate(table.columns(columns)):
        position = columns[offset]
        entry = {"name": clip(writer.text(name), MAX_NAME_CHARS), "dtype": clip(dtype, MAX_TYPE_CHARS), "kind": kind}
        # 熱度圖的範圍看整欄；pandas 與 numpy 的程式碼有界，不必逐行追蹤 / The heat map's range covers the
        # whole column; pandas and numpy code is bounded and needs no line tracing.
        if kind in NUMERIC_KINDS and writer.budget.remaining() > 0:
            try:
                found = table.stats(position)
            except Exception:
                found = None
            if found is not None:
                entry["min"], entry["max"] = found
        entries.append(entry)
    return entries


def data_rows(table, rows, columns, writer, chars):
    """視窗裡的列，直到列數、字數或時間用完；至少一列，每次回覆才一定有進展。
    The window's rows until the rows, characters or time run out; at least one row, so every answer makes progress.
    """
    labels, data, used = [], [], 0
    for label, items in table.window(rows, columns):
        cells = [writer.value(item) for item in items]
        text = clip(writer.text(label), MAX_NAME_CHARS)
        size = sum(cell_size(cell) for cell in cells) + cell_size(text)
        if data and (used + size > chars or writer.budget.remaining() <= 0):
            break
        used += size
        labels.append(text)
        data.append(cells)
    return labels, data


def data_window(value, request, guard, budget):
    """表格資料的一個視窗：形狀、要求時附上欄位標題，以及 rows × columns 那一塊。
    One window of tabular data: the shape, the column headers when asked, and the rows × columns block.
    """
    table = table_of(value, int_list(request.get("slice"), MAX_DIMENSIONS))
    rows = window_range(request.get("rows"), table.rows, MAX_DATA_ROWS, DATA_PAGE_ROWS)
    columns = window_range(request.get("columns"), table.cols, MAX_DATA_COLUMNS, MAX_DATA_COLUMNS)
    writer = CellWriter(guard, budget)
    payload = {"protocol": DATA_PROTOCOL, "kind": table.kind, "type": type_name(value), "shape": [table.rows, table.cols],
               "dims": table.dims, "slice": table.slice, "rowStart": rows.start, "columnStart": columns.start}
    if request.get("header") is True:
        payload["columns"] = column_entries(table, columns, writer)
    raw_chars = request.get("maxChars")
    chars = min(max(raw_chars, MIN_DATA_CHARS), MAX_DATA_CHARS) if type(raw_chars) is int else MAX_DATA_CHARS
    chars -= len(compact_json(payload))
    payload["index"], payload["data"] = data_rows(table, rows, columns, writer, chars)
    return payload


def data_error(error):
    return {"protocol": DATA_PROTOCOL, "error": clip("%s: %s" % (type_name(error), error), MAX_VALUE_CHARS)}


def compact_json(payload):
    return json.dumps(payload, ensure_ascii=True, separators=(",", ":"), allow_nan=False)


def data_window_json(value, request_text):
    """除錯器的入口：在 evaluate 裡呼叫，回傳 JSON 文字。只靠時間預算，因為 sys.settrace 屬於除錯器。
    The debugger's entry, called inside an evaluate request; it returns JSON text. Only the time budget
    applies, because sys.settrace belongs to the debugger.
    """
    try:
        request = json.loads(request_text) if type(request_text) is str else None
        return compact_json(data_window(value, request if type(request) is dict else {}, plain_guard, Budget(DATA_SECONDS)))
    except Exception as error:
        return compact_json(data_error(error))


def parse_request_name(name):
    if not (name.startswith(REQUEST_PREFIX) and name.endswith(JSON_SUFFIX)):
        return None
    digits = name[len(REQUEST_PREFIX) : -len(JSON_SUFFIX)]
    return int(digits) if digits.isdigit() and len(digits) <= MAX_REQUEST_DIGITS else None


class Channel:
    """和編輯器共用的資料夾 / The folder shared with the editor."""

    def __init__(self, folder):
        self.folder = folder

    def path(self, name):
        return os.path.join(self.folder, name)

    def alive(self):
        return os.path.isdir(self.folder)

    def enabled(self):
        return os.path.exists(self.path(ENABLED_FILE))

    def write(self, name, payload):
        self.write_text(name, json.dumps(payload, ensure_ascii=True, separators=(",", ":")))

    def write_text(self, name, text):
        temporary = self.path("." + name + ".tmp")
        with open(temporary, "w", encoding="ascii") as stream:
            stream.write(text)
        os.replace(temporary, self.path(name))

    def remove(self, name):
        try:
            os.remove(self.path(name))
        except OSError:
            return

    def requests(self):
        """讀進並刪掉等著的要求，依編號排序 / Read and delete the pending requests, in id order."""
        found = []
        with os.scandir(self.folder) as entries:
            for entry in entries:
                number = parse_request_name(entry.name)
                if number is not None:
                    found.append((number, entry.path))
        result = []
        for number, path in sorted(found):
            try:
                with open(path, "rb") as stream:
                    raw = stream.read(MAX_REQUEST_BYTES + 1)
                os.remove(path)
            except OSError:
                continue
            try:
                data = json.loads(raw.decode("utf-8")) if len(raw) <= MAX_REQUEST_BYTES else None
            except ValueError:
                data = None
            if type(data) is dict and type(data.get("path")) is list:
                result.append((number, data))
        return result


class Bridge:
    """把命名空間的摘要寫進通道，並回答展開的要求。
    Writes the namespace's snapshots to the channel and answers expansion requests.
    """

    def __init__(self, channel, namespace, hidden, shell):
        self.channel = channel
        self.namespace = namespace
        self.hidden = hidden
        self.shell = shell
        self.sequence = 0
        self.lock = threading.Lock()
        self.busy = False
        self.written = []
        self.prompt = None

    def publish(self):
        if not self.channel.enabled():
            return
        with self.lock:
            self.busy = True
            try:
                self.sequence += 1
                payload = snapshot(self.namespace(), self.hidden)
                payload["seq"] = self.sequence
                payload["shell"] = self.shell
                name = "%s%d%s" % (SNAPSHOT_PREFIX, self.sequence, JSON_SUFFIX)
                self.channel.write(name, payload)
                self.written.append(name)
                # 編輯器讀完就刪；它沒在讀時只留最近兩份 / The editor deletes what it read; when it is not reading,
                # only the last two remain.
                for old in self.written[:-2]:
                    self.channel.remove(old)
                self.written = self.written[-2:]
            finally:
                self.busy = False

    def publish_quietly(self, *_):
        try:
            self.publish()
        except Exception:
            return

    def answer(self, number, request):
        path = request["path"]
        if request.get("kind") == DATA_KIND:
            self.answer_data(number, request)
            return
        if request.get("kind") == SET_KIND:
            self.answer_set(number, request)
            return
        if not path:
            self.publish()
            return
        with self.lock:
            self.busy = True
            try:
                payload = children(self.namespace(), path)
            except (Exception, Deadline) as error:
                payload = {"protocol": PROTOCOL, "path": path, "children": [], "truncated": False,
                           "error": clip("%s: %s" % (type_name(error), error), MAX_VALUE_CHARS)}
            finally:
                self.busy = False
        payload["id"] = number
        self.channel.write("%s%d%s" % (CHILDREN_PREFIX, number, JSON_SUFFIX), payload)

    def answer_set(self, number, request):
        """設定一個值；成功送出新摘要，失敗回覆錯誤 / Set one value: a fresh snapshot on success, an error otherwise."""
        path = request["path"]
        with self.lock:
            self.busy = True
            try:
                assign(self.namespace(), path, request.get("value"))
                error = None
            except (Exception, Deadline) as problem:
                error = clip("%s: %s" % (type_name(problem), problem), MAX_VALUE_CHARS)
            finally:
                self.busy = False
        if error is None:
            self.publish()
            return
        payload = {"protocol": PROTOCOL, "path": path, "children": [], "truncated": False, "error": error, "id": number}
        self.channel.write("%s%d%s" % (CHILDREN_PREFIX, number, JSON_SUFFIX), payload)

    def answer_data(self, number, request):
        """一個資料檢視視窗；使用者的 __str__ 與整份回覆都有時間上限 / One data view window; user __str__
        and the whole answer are both time-limited.
        """
        with self.lock:
            self.busy = True
            try:
                budget = Budget(DATA_SECONDS)
                value = resolve(self.namespace(), request["path"])
                payload = data_window(value, request, lambda function: guarded(function, budget, TIMED_OUT), budget)
                payload["id"] = number
                text = compact_json(payload)
            except (Exception, Deadline) as error:
                payload = data_error(error)
                payload["id"] = number
                text = compact_json(payload)
            finally:
                self.busy = False
        self.channel.write_text("%s%d%s" % (DATA_PREFIX, number, JSON_SUFFIX), text)

    def serve(self):
        """背景執行緒：通道資料夾還在就定時看有沒有要求 / Background thread: poll for requests while the channel exists."""
        main = threading.main_thread().ident
        while self.channel.alive():
            time.sleep(POLL_SECONDS)
            self.answer_pending()
            prompt = self.prompt
            if prompt is None or not (prompt.audited and prompt.dirty):
                continue
            if prompt.waiting_in_new_repl(sys._current_frames().get(main)):
                self.publish_quietly()

    def answer_pending(self):
        try:
            for number, request in self.channel.requests():
                self.answer(number, request)
        except Exception:
            # 通道被刪或寫不進去：下一輪再試，執行緒不能因此結束 / The channel vanished or refused a write: try
            # again next round; the thread must not end over it.
            return

    def start_serving(self):
        threading.Thread(target=self.serve, name="jeditor-console-variables", daemon=True).start()


class PromptHook(str):
    """當作 sys.ps1：每次顯示主提示字元時送出一份摘要。是 str 的子類別，新 REPL 對它做字串運算也不會出錯。
    Installed as sys.ps1: each time the primary prompt is shown, a snapshot is published. It subclasses str, so
    the new REPL's string operations on it keep working.

    傳統 REPL 從 C 直接呼叫 str(sys.ps1)，一個提示字元一次；3.13 起的新 REPL 從 Python 呼叫，而且每次重畫
    都會呼叫（不上色時完全不呼叫），所以那裡改由 exec 的稽核事件標記「有敘述跑過」，背景執行緒再補上。
    The classic REPL calls str(sys.ps1) straight from C, once per prompt; the 3.13 REPL calls it from Python on
    every redraw (and not at all without colours), so there an `exec` audit event marks that a statement ran and
    the background thread fills in.
    """

    def __new__(cls, text, bridge):
        hook = super().__new__(cls, text)
        hook.bridge = bridge
        hook.dirty = True
        hook.audited = False
        hook.started = False
        bridge.prompt = hook
        return hook

    def __init__(self, text, bridge):
        super().__init__()

    def audit(self, event, args):
        if event == "exec" and not self.bridge.busy:
            self.dirty = True

    def __str__(self):
        if not self.started:
            # runpy 結束時把 sys.argv[0] 還原成 "-c"；到第一個提示字元才改成 `python -i` 的 [""]
            # runpy restores sys.argv[0] to "-c" when it ends, so `python -i`'s [""] is set at the first prompt.
            self.started = True
            sys.argv[:] = [""]
        try:
            sys._getframe(1)
            from_python = True
        except ValueError:
            from_python = False
        if from_python and not self.audited and hasattr(sys, "addaudithook"):
            self.audited = True
            sys.addaudithook(self.audit)
        if not from_python or self.dirty:
            self.dirty = False
            self.bridge.publish_quietly()
        return str.__str__(self)

    def waiting_in_new_repl(self, frame):
        """新 REPL 跑完敘述、回到它自己的程式碼等輸入了嗎？是的話由背景執行緒送出摘要。
        Has the new REPL finished a statement and gone back to its own code to wait for input? If so, the
        background thread publishes the snapshot.
        """
        if not (self.audited and self.dirty) or frame is None or "_pyrepl" not in frame.f_code.co_filename:
            return False
        self.dirty = False
        return True


def run_startup_file(namespace):
    """`python -i -c` 不讀 PYTHONSTARTUP，這裡照 `python -i` 的樣子補上。
    `python -i -c` skips PYTHONSTARTUP; run it here as `python -i` would.
    """
    startup = os.environ.get("PYTHONSTARTUP", "")
    if not startup or sys.flags.ignore_environment or not os.path.isfile(startup):
        return
    try:
        with open(startup, "rb") as stream:
            code = compile(stream.read(), startup, "exec")
        exec(code, namespace)  # noqa: S102
    except Exception:
        traceback.print_exc()


def start_standard(folder):
    namespace = sys.modules["__main__"].__dict__
    sys.stderr.write("Python %s on %s\n%s\n" % (sys.version, sys.platform, BANNER))
    run_startup_file(namespace)
    if folder:
        bridge = Bridge(Channel(folder), lambda: namespace, lambda name: False, "python")
        hook = PromptHook(str(getattr(sys, "ps1", ">>> ")), bridge)
        sys.ps1 = hook
        # 3.13 起的新 REPL 不上色時根本不碰 sys.ps1，稽核鉤子要一開始就裝好
        # Without colours the 3.13 REPL never touches sys.ps1, so the audit hook goes in from the start.
        if sys.version_info >= NEW_REPL_VERSION and not os.environ.get("PYTHON_BASIC_REPL"):
            hook.audited = True
            sys.addaudithook(hook.audit)
        bridge.start_serving()


def leave(code):
    """`-i` 讓 SystemExit 回到 REPL；IPython 結束時要真的結束程序。
    `-i` turns SystemExit into a return to the REPL; when IPython ends, the process really has to end.
    """
    try:
        atexit._run_exitfuncs()
    finally:
        for stream in (sys.stdout, sys.stderr):
            flush_quietly(stream)
        os._exit(code)


def flush_quietly(stream):
    try:
        stream.flush()
    except Exception:
        return


def start_ipython(folder):
    """有 IPython 就用它的簡單提示字元模式（不用 prompt_toolkit）；沒有就回傳 False。
    Start IPython's simple-prompt mode (no prompt_toolkit) when it is installed; False otherwise.
    """
    try:
        from IPython.terminal.ipapp import TerminalIPythonApp  # noqa: PLC0415

        app = TerminalIPythonApp.instance()
        app.initialize(["--simple-prompt"])
    except Exception:
        return False
    shell = app.shell
    if folder:
        hidden_names = shell.user_ns_hidden
        bridge = Bridge(Channel(folder), lambda: shell.user_ns,
                        lambda name: name in hidden_names or ipython_internal(name), "ipython")
        shell.events.register("post_run_cell", bridge.publish_quietly)
        bridge.publish_quietly()
        bridge.start_serving()
    try:
        app.start()
    finally:
        leave(0)
    return True


def main():
    # 不讓 Console 裡啟動的其他 Python 繼承通道 / Pythons started from the console do not inherit the channel.
    folder = os.environ.pop(CHANNEL_ENV, "")
    use_ipython = os.environ.pop(IPYTHON_ENV, "") == "1"
    sys.argv[:] = [""]
    if use_ipython and start_ipython(folder):
        return
    start_standard(folder)


if __name__ == "_jeditor_console":
    main()
