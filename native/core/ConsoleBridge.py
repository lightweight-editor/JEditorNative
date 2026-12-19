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
    import atexit
    import json
    import reprlib
    import threading
    import time
    import traceback
    import types
finally:
    sys.path[:] = _original_path

PROTOCOL = 1
CHANNEL_ENV = "JEDITOR_CONSOLE_CHANNEL"
IPYTHON_ENV = "JEDITOR_CONSOLE_IPYTHON"
ENABLED_FILE = "enabled"
SNAPSHOT_PREFIX = "snapshot-"
CHILDREN_PREFIX = "children-"
REQUEST_PREFIX = "request-"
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
SKIPPED = "..."
TIMED_OUT = "<timed out>"
BANNER = 'Type "help", "copyright", "credits" or "license" for more information.'

# 直接取型別上的 C 描述器，不經過可能被使用者覆寫的屬性查找（__getattr__、property、metaclass）。
# The C descriptors are taken straight from `type`, bypassing attribute lookup that user code may override
# (__getattr__, properties, metaclasses).
_TYPE_NAME = type.__dict__["__name__"]
_TYPE_MRO = type.__dict__["__mro__"]
_TYPE_DICT = type.__dict__["__dict__"]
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


def children(namespace, path):
    budget = Budget(SNAPSHOT_SECONDS)
    value = resolve(namespace, path)
    pairs, truncated = run_with_deadline(lambda: child_pairs(value), VALUE_SECONDS)
    entries = [describe(label_text(label, is_key, budget), child, budget) for label, child, is_key in pairs]
    return {"protocol": PROTOCOL, "path": path, "children": entries, "truncated": truncated}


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
        temporary = self.path("." + name + ".tmp")
        with open(temporary, "w", encoding="ascii") as stream:
            json.dump(payload, stream, ensure_ascii=True, separators=(",", ":"))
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
            request_path = data.get("path") if type(data) is dict else None
            if type(request_path) is list:
                result.append((number, request_path))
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

    def answer(self, number, path):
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
            for number, path in self.channel.requests():
                self.answer(number, path)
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
