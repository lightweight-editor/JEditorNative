"""
比較 JEditor Native、VS Code 與 PyCharm：多久看得見第一個差異、整個程序樹用多少記憶體（只支援 Windows）
Compare JEditor Native, VS Code and PyCharm: how soon the first difference is on screen and how much memory the whole process
tree uses (Windows only).

用法 / Usage::

    python exe/compare_editors.py --vscode D:\\...\\Code.exe --pycharm D:\\...\\bin\\pycharm64.exe [--runs 5] [--output FILE]

三個編輯器用同一套外部方法量，不用任何一方自己回報的數字：
All three are measured from the outside in the same way; no figure comes from an editor itself:

- 時間：從啟動程序到視窗畫面上讀得到那一行修改。每 50 毫秒擷取一次視窗，量完再用 Windows 內建的文字辨識找出第一張看得到的畫面。
  Time: from starting the process until the changed line can be read in the window. The window is captured every 50 ms, and
  Windows' own text recognition finds the first picture that shows it after the run is over.
- 記憶體：編輯器放進自己的 job object，加總裡面每個程序的私有記憶體，中途才啟動或父程序已結束的也算。
  Memory: the editor runs in a job object of its own, and the private memory of every process in it is added up, including those
  that started later or lost their parent.

每個編輯器用全新的設定資料夾，不會動到使用者原本的設定；先開一次暖身（建立索引與快取），不計入結果。
Every editor gets a new settings folder, so the user's own settings are untouched, and one warm-up launch that is not counted
builds its indexes and caches.
"""
from __future__ import annotations

import argparse
import ctypes
import json
import logging
import os
import shutil
import statistics
import struct
import subprocess
import sys
import tempfile
import time
from collections.abc import Callable
from ctypes import wintypes
from dataclasses import dataclass, field
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
MEBIBYTE = 1024 * 1024
# 這個字只出現在被改的那一行，辨識得到就代表差異看得見了
# The word is only on the changed line, so reading it means that the difference is visible.
MARKER = "WATERMELON"
# 游標會壓到第一個字母，所以只找後半段 / The caret can touch the first letter, so only the rest is looked for.
READABLE_PART = "TERMEL"
CHANGED_FILES = 20
WORKTREES = 3
CAPTURE_INTERVAL = 0.05
SMALLEST_WINDOW = 300
CREATE_SUSPENDED = 0x4
PROCESS_QUERY = 0x1000
JOB_PROCESS_LIST = 3
JOB_LIST_CAPACITY = 1024
RENDER_FULL_CONTENT = 2
BITMAP_HEADER_BYTES = 40
BITMAP_FILE_HEADER_BYTES = 14
BITS_PER_PIXEL = 32
WM_CLOSE = 0x0010

# 辨識程式由 Windows PowerShell 執行：標準輸入每行一張圖，逐張印出是否讀得到
# Windows PowerShell runs the recognition: one picture per line of standard input, one answer per picture.
OCR_SCRIPT = r"""
param([string]$Marker)
Add-Type -AssemblyName System.Runtime.WindowsRuntime
$null = [Windows.Media.Ocr.OcrEngine, Windows.Foundation, ContentType = WindowsRuntime]
$null = [Windows.Storage.StorageFile, Windows.Storage, ContentType = WindowsRuntime]
$null = [Windows.Graphics.Imaging.BitmapDecoder, Windows.Graphics, ContentType = WindowsRuntime]
$asTask = ([System.WindowsRuntimeSystemExtensions].GetMethods() | Where-Object {
    $_.Name -eq 'AsTask' -and $_.GetParameters().Count -eq 1 -and $_.GetParameters()[0].ParameterType.Name -eq 'IAsyncOperation`1' })[0]
function Wait-Result($Operation, $Type) { $task = $asTask.MakeGenericMethod($Type).Invoke($null, @($Operation)); $task.Wait(); $task.Result }
$engine = [Windows.Media.Ocr.OcrEngine]::TryCreateFromUserProfileLanguages()
while ($true) {
    $path = [Console]::In.ReadLine()
    if (-not $path) { break }
    $file = Wait-Result ([Windows.Storage.StorageFile]::GetFileFromPathAsync($path)) ([Windows.Storage.StorageFile])
    $stream = Wait-Result ($file.OpenAsync([Windows.Storage.FileAccessMode]::Read)) ([Windows.Storage.Streams.IRandomAccessStream])
    $decoder = Wait-Result ([Windows.Graphics.Imaging.BitmapDecoder]::CreateAsync($stream)) ([Windows.Graphics.Imaging.BitmapDecoder])
    # 放大一倍才讀得準小字 / Small text is read reliably only at twice its size.
    $transform = [Windows.Graphics.Imaging.BitmapTransform]::new()
    $transform.ScaledWidth = $decoder.PixelWidth * 2
    $transform.ScaledHeight = $decoder.PixelHeight * 2
    $transform.InterpolationMode = [Windows.Graphics.Imaging.BitmapInterpolationMode]::Cubic
    $bitmap = Wait-Result ($decoder.GetSoftwareBitmapAsync([Windows.Graphics.Imaging.BitmapPixelFormat]::Bgra8,
        [Windows.Graphics.Imaging.BitmapAlphaMode]::Premultiplied, $transform, [Windows.Graphics.Imaging.ExifOrientationMode]::IgnoreExifOrientation,
        [Windows.Graphics.Imaging.ColorManagementMode]::DoNotColorManage)) ([Windows.Graphics.Imaging.SoftwareBitmap])
    $text = (Wait-Result ($engine.RecognizeAsync($bitmap)) ([Windows.Media.Ocr.OcrResult])).Text
    $stream.Dispose()
    [Console]::Out.WriteLine([string](($text -replace '\s', '').ToUpper().Contains($Marker)))
}
"""

_logger = logging.getLogger(__name__)


class ProcessMemory(ctypes.Structure):
    """PROCESS_MEMORY_COUNTERS_EX"""

    _fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [
        (name, ctypes.c_size_t) for name in ("peak_working_set", "working_set", "peak_paged_pool", "paged_pool", "peak_nonpaged_pool",
                                             "nonpaged_pool", "pagefile", "peak_pagefile", "private")]


class JobProcesses(ctypes.Structure):
    """JOBOBJECT_BASIC_PROCESS_ID_LIST"""

    _fields_ = [("assigned", wintypes.DWORD), ("listed", wintypes.DWORD), ("ids", ctypes.c_size_t * JOB_LIST_CAPACITY)]


def windows_api() -> tuple[ctypes.WinDLL, ctypes.WinDLL, ctypes.WinDLL]:
    """
    載入用到的系統程式庫並宣告型別，否則 64 位元的代碼會被截斷
    Load the system libraries in use with their types declared, or 64-bit handles would be cut off.

    :return: kernel32、user32 與 gdi32 / kernel32, user32 and gdi32
    """
    kernel, user, gdi = (ctypes.WinDLL(name, use_last_error=True) for name in ("kernel32", "user32", "gdi32"))
    kernel.CreateJobObjectW.restype = wintypes.HANDLE
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = [wintypes.HANDLE]
    kernel.AssignProcessToJobObject.argtypes = [wintypes.HANDLE, wintypes.HANDLE]
    kernel.TerminateJobObject.argtypes = [wintypes.HANDLE, wintypes.UINT]
    kernel.QueryInformationJobObject.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p]
    kernel.K32GetProcessMemoryInfo.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD]
    kernel.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
    user.GetWindowDC.argtypes = [wintypes.HWND]
    user.GetWindowDC.restype = wintypes.HDC
    user.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
    user.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
    user.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
    gdi.CreateCompatibleDC.argtypes = [wintypes.HDC]
    gdi.CreateCompatibleDC.restype = wintypes.HDC
    gdi.CreateDIBSection.argtypes = [wintypes.HDC, ctypes.c_void_p, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p), wintypes.HANDLE, wintypes.DWORD]
    gdi.CreateDIBSection.restype = wintypes.HBITMAP
    gdi.SelectObject.argtypes = [wintypes.HDC, wintypes.HANDLE]
    gdi.SelectObject.restype = wintypes.HANDLE
    gdi.DeleteObject.argtypes = [wintypes.HANDLE]
    gdi.DeleteDC.argtypes = [wintypes.HDC]
    return kernel, user, gdi


class Job:
    """
    一個編輯器與它啟動的所有程序 / One editor and every process it starts.
    """

    def __init__(self) -> None:
        self.kernel, self.user, self.gdi = windows_api()
        self.handle = self.kernel.CreateJobObjectW(None, None)

    def start(self, command: list[str], environment: dict[str, str]) -> int:
        """
        先暫停再放進 job，這樣它啟動的程序一個都不會漏掉
        Start it suspended and assign it first, so that no process it starts can escape the count.

        :param command: 程式與參數 / the program and its arguments
        :param environment: 額外的環境變數 / extra environment variables
        :return: 程序代號 / the process id
        """
        process = subprocess.Popen(command, env={**os.environ, **environment}, creationflags=CREATE_SUSPENDED, stdin=subprocess.DEVNULL,
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        handle = wintypes.HANDLE(int(process._handle))
        if not self.kernel.AssignProcessToJobObject(self.handle, handle):
            process.kill()
            raise ctypes.WinError(ctypes.get_last_error())
        ctypes.WinDLL("ntdll").NtResumeProcess(handle)
        return process.pid

    def processes(self) -> list[int]:
        """
        目前在裡面的程序
        The processes in it now.

        :return: 程序代號 / process ids
        """
        found = JobProcesses()
        self.kernel.QueryInformationJobObject(self.handle, JOB_PROCESS_LIST, ctypes.byref(found), ctypes.sizeof(found), None)
        return list(found.ids[:found.listed])

    def memory(self, without: int = 0) -> dict[str, list[float]]:
        """
        依程式名稱列出每個程序的私有記憶體
        The private memory of every process, by program name.

        :param without: 不算的程序 / a process to leave out
        :return: 名稱對到 MiB / names to MiB
        """
        result: dict[str, list[float]] = {}
        for pid in self.processes():
            if pid == without:
                continue
            handle = wintypes.HANDLE(self.kernel.OpenProcess(PROCESS_QUERY, False, pid))
            if not handle:
                continue
            counters = ProcessMemory(cb=ctypes.sizeof(ProcessMemory))
            name, size = ctypes.create_unicode_buffer(1024), wintypes.DWORD(1024)
            if (self.kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb)
                    and self.kernel.QueryFullProcessImageNameW(handle, 0, name, ctypes.byref(size))):
                result.setdefault(Path(name.value).name, []).append(counters.private / MEBIBYTE)
            self.kernel.CloseHandle(handle)
        return result

    def windows(self) -> list[int]:
        """
        這些程序看得見、大到放得下程式碼的視窗
        Their visible windows that are large enough to hold code.

        :return: 視窗代碼 / window handles
        """
        owned, found = set(self.processes()), []

        def visit(window: int, _: int) -> bool:
            owner, area = wintypes.DWORD(), wintypes.RECT()
            self.user.GetWindowThreadProcessId(wintypes.HWND(window), ctypes.byref(owner))
            if owner.value in owned and self.user.IsWindowVisible(wintypes.HWND(window)):
                self.user.GetWindowRect(wintypes.HWND(window), ctypes.byref(area))
                if min(area.right - area.left, area.bottom - area.top) >= SMALLEST_WINDOW:
                    found.append(window)
            return True

        self.user.EnumWindows(ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(visit), 0)
        return found

    def capture(self, window: int) -> bytes:
        """
        把一個視窗存成 BMP；被別的視窗蓋住也拍得到，而且不會拍到別人的內容
        One window as a BMP. It works behind other windows and never shows their content.

        :param window: 視窗代碼 / the window handle
        :return: BMP 檔案的內容 / the bytes of a BMP file
        """
        area = wintypes.RECT()
        self.user.GetWindowRect(wintypes.HWND(window), ctypes.byref(area))
        width, height = area.right - area.left, area.bottom - area.top
        header = struct.pack("<IiiHHIIiiII", BITMAP_HEADER_BYTES, width, -height, 1, BITS_PER_PIXEL, 0, width * height * 4, 0, 0, 0, 0)
        source, bits = self.user.GetWindowDC(window), ctypes.c_void_p()
        target = self.gdi.CreateCompatibleDC(source)
        bitmap = self.gdi.CreateDIBSection(target, header, 0, ctypes.byref(bits), None, 0)
        previous = self.gdi.SelectObject(target, bitmap)
        self.user.PrintWindow(window, target, RENDER_FULL_CONTENT)
        pixels = ctypes.string_at(bits, width * height * 4) if bits else b""
        self.gdi.SelectObject(target, previous)
        self.gdi.DeleteObject(bitmap)
        self.gdi.DeleteDC(target)
        self.user.ReleaseDC(window, source)
        offset = BITMAP_FILE_HEADER_BYTES + BITMAP_HEADER_BYTES
        return struct.pack("<2sIHHI", b"BM", offset + len(pixels), 0, 0, offset) + header + pixels

    def close(self, patience: float = 20) -> None:
        """
        先請視窗自己關閉，讓編輯器存好索引；逾時才結束整個 job
        Ask the windows to close, so that the editor saves its indexes, and end the job only when that takes too long.

        :param patience: 最多等幾秒 / how many seconds to wait
        """
        deadline = time.monotonic() + patience
        while self.processes() and time.monotonic() < deadline:
            for window in self.windows():
                self.user.PostMessageW(window, WM_CLOSE, 0, 0)
            time.sleep(1)
        self.kernel.TerminateJobObject(self.handle, 1)
        self.kernel.CloseHandle(self.handle)


@dataclass
class Sample:
    """
    示範用的倉庫：同一批修改放在每個工作樹裡 / The sample repository, with the same changes in every worktree.
    """

    folders: list[Path]
    changed: Path
    original: Path


@dataclass
class Editor:
    """
    一個要量的編輯器 / One editor to measure.
    """

    name: str
    executable: Path
    environment: dict[str, str]
    # 直接開到差異 / Straight to the difference.
    review: Callable[[Sample], list[str]]
    # 開啟專案 / Open a project.
    project: Callable[[Path], list[str]]
    # 在已經開著的專案裡叫出差異；None 表示開啟時就已經顯示
    # Bring up the difference in a project that is open; None when opening it shows it already.
    difference: Callable[[Sample], list[str]] | None
    # 開到差異看得見為止要錄多久、記憶體要等多久才穩定 / How long to record, and how long until memory has settled.
    seconds: float
    settle: float
    results: dict[str, object] = field(default_factory=dict)


def run_git(folder: Path, *arguments: str) -> None:
    """
    執行 git
    Run git.

    :param folder: 在哪個資料夾 / the folder to run in
    :param arguments: git 的參數 / the arguments for git
    """
    subprocess.run([shutil.which("git") or "git", *arguments], cwd=folder, check=True, capture_output=True)


def write_sample(folder: Path, commit: str) -> Sample:
    """
    從這個倉庫複製出三個工作樹，各改 20 個 Python 檔
    Make three worktrees from a copy of this repository and change 20 Python files in each.

    :param folder: 放在哪裡 / where to put them
    :param commit: 用哪一個提交 / the commit to use
    :return: 示範倉庫 / the sample
    """
    first = folder / "worktree-1"
    run_git(folder, "clone", "--quiet", "--no-hardlinks", str(REPO_ROOT), str(first))
    run_git(first, "switch", "--quiet", "--create", "sample-1", commit)
    folders = [first]
    for number in range(2, WORKTREES + 1):
        folders.append(folder / f"worktree-{number}")
        run_git(first, "worktree", "add", "--quiet", "-b", f"sample-{number}", str(folders[-1]), commit)
    names = sorted(str(path.relative_to(first)) for part in ("exe", "src", "tests") for path in (first / part).rglob("*.py"))
    names = [name for name in names if (first / name).stat().st_size > 0][:CHANGED_FILES]
    original = folder / "original.py"
    shutil.copyfile(first / names[0], original)
    for each in folders:
        for number, name in enumerate(names):
            text = (each / name).read_text(encoding="utf-8")
            added = f'CHANGED = "{MARKER}"\n' if number == 0 else f"added = {number}\n"
            (each / name).write_text(added + text, encoding="utf-8", newline="\n")
    return Sample(folders, first / names[0], original)


def readable(pictures: list[Path], recognizer: subprocess.Popen[str]) -> bool:
    """
    其中一張圖是否讀得到那一行修改
    Whether the changed line can be read in one of the pictures.

    :param pictures: 同一時刻的每個視窗 / every window at one moment
    :param recognizer: 執行中的辨識程式 / the running recognizer
    :return: 讀得到時為真 / true when it can
    """
    for picture in pictures:
        recognizer.stdin.write(f"{picture}\n")
        recognizer.stdin.flush()
        if recognizer.stdout.readline().strip() == "True":
            return True
    return False


def first_readable(moments: list[tuple[float, list[Path]]], recognizer: subprocess.Popen[str]) -> float | None:
    """
    二分搜尋第一個看得到差異的時刻；差異出現之後就不會再消失
    Find the first moment that shows the difference by bisection, as it stays on screen once it is there.

    :param moments: 秒數與當時的圖 / seconds and the pictures taken then
    :param recognizer: 執行中的辨識程式 / the running recognizer
    :return: 秒數，沒看到時為 None / seconds, or None when it never showed
    """
    if not moments or not readable(moments[-1][1], recognizer):
        return None
    low, high = 0, len(moments) - 1
    while low < high:
        middle = (low + high) // 2
        if readable(moments[middle][1], recognizer):
            high = middle
        else:
            low = middle + 1
    return moments[low][0]


def record(job: Job, began: float, seconds: float, folder: Path) -> list[tuple[float, list[Path]]]:
    """
    定時擷取每個視窗，之後才辨識，辨識的負擔就不會影響計時
    Capture every window at intervals and recognize later, so that recognition does not slow what is being timed.

    :param job: 執行中的編輯器 / the running editor
    :param began: 啟動的時刻 / when it was started
    :param seconds: 錄多久 / how long to record
    :param folder: 圖放在哪裡 / where the pictures go
    :return: 秒數與當時的圖 / seconds and the pictures taken then
    """
    moments = []
    while (now := time.perf_counter() - began) < seconds:
        pictures = []
        for index, window in enumerate(job.windows()):
            pictures.append(folder / f"{len(moments):05}-{index}.bmp")
            pictures[-1].write_bytes(job.capture(window))
        if pictures:
            moments.append((now, pictures))
        time.sleep(max(0.0, CAPTURE_INTERVAL - (time.perf_counter() - began - now)))
    return moments


def time_to_difference(editor: Editor, sample: Sample, folder: Path, recognizer: subprocess.Popen[str], keep: Path | None) -> float | None:
    """
    從沒有執行到看得見差異
    From not running to the difference on screen.

    :param editor: 要量的編輯器 / the editor
    :param sample: 示範倉庫 / the sample
    :param folder: 暫存資料夾 / a folder for the pictures
    :param recognizer: 執行中的辨識程式 / the running recognizer
    :param keep: 保留最後一張畫面的地方 / where to keep the last picture
    :return: 秒數，沒看到時為 None / seconds, or None when it never showed
    """
    job = Job()
    with tempfile.TemporaryDirectory(dir=folder, ignore_cleanup_errors=True) as pictures:
        began = time.perf_counter()
        job.start(editor.review(sample), editor.environment)
        moments = record(job, began, editor.seconds, Path(pictures))
        job.close()
        if keep is not None and moments:
            for index, picture in enumerate(moments[-1][1]):
                shutil.copyfile(picture, keep / f"{editor.name}-{index}.bmp")
        return first_readable(moments, recognizer)


def memory_with(editor: Editor, sample: Sample, count: int, keep: Path | None = None) -> dict[str, list[float]]:
    """
    開著幾個工作樹、第一個顯示差異時，整個程序樹的私有記憶體
    The private memory of the whole tree with a number of worktrees open and the difference shown in the first.

    :param editor: 要量的編輯器 / the editor
    :param sample: 示範倉庫 / the sample
    :param count: 開幾個 / how many to open
    :param keep: 保留每個視窗畫面的地方，用來核對真的都開著 / where to keep a picture of every window, to check that all are open
    :return: 程式名稱對到 MiB / program names to MiB
    """
    job = Job()
    for folder in sample.folders[:count]:
        job.start(editor.project(folder), editor.environment)
        time.sleep(editor.settle / 2)
    command = 0
    if editor.difference is not None:
        command = job.start(editor.difference(sample), editor.environment)
    time.sleep(editor.settle)
    # 叫出差異的指令可能一直等到視窗關閉，它不是編輯器的一部分
    # The command that brings up the difference may wait until the window closes, and is not part of the editor.
    result = job.memory(without=command)
    if keep is not None:
        for index, window in enumerate(job.windows()):
            (keep / f"{editor.name}-{count}-open-{index}.bmp").write_bytes(job.capture(window))
    job.close()
    return result


def jeditor(executable: Path, settings: Path) -> Editor:
    """
    JEditor Native 的啟動方式
    How JEditor Native is started.

    :param executable: 執行檔 / the executable
    :param settings: 全新的設定資料夾 / its new settings folder
    :return: 要量的編輯器 / the editor
    """
    return Editor("JEditor Native", executable, {"JEDITOR_CONFIG_DIR": str(settings)},
                  review=lambda sample: [str(executable), "--review", str(sample.folders[0])],
                  project=lambda folder: [str(executable), "--review", str(folder)], difference=None, seconds=6, settle=30)


def vscode(executable: Path, settings: Path, extensions: Path | None, ai: bool = True) -> Editor:
    """
    VS Code 的啟動方式；除了遙測、更新與信任提示之外都是預設值
    How VS Code is started, with its defaults except for telemetry, updates and the trust prompt.

    :param executable: 執行檔 / the executable
    :param settings: 全新的設定資料夾 / its new settings folder
    :param extensions: 裝好 Python 擴充功能的資料夾，None 表示不裝 / a folder with the Python extension, or None for none
    :param ai: 保留內建的 AI 功能 / keep the built-in AI features
    :return: 要量的編輯器 / the editor
    """
    user = settings / "User"
    user.mkdir(parents=True)
    options = {"telemetry.telemetryLevel": "off", "update.mode": "none", "extensions.autoUpdate": False,
               "security.workspace.trust.enabled": False, "chat.disableAIFeatures": not ai}
    (user / "settings.json").write_text(json.dumps(options), encoding="utf-8")
    base = [str(executable), "--user-data-dir", str(settings), "--extensions-dir", str(extensions or settings / "no-extensions")]
    name = "VS Code with Python" if extensions else "VS Code" if ai else "VS Code without AI"
    return Editor(name, executable, {},
                  review=lambda sample: [*base, "--new-window", str(sample.folders[0]), "--diff", str(sample.original), str(sample.changed)],
                  project=lambda folder: [*base, "--new-window", str(folder)],
                  difference=lambda sample: [*base, "--reuse-window", "--diff", str(sample.original), str(sample.changed)],
                  seconds=20, settle=60)


def pycharm(executable: Path, settings: Path) -> Editor:
    """
    PyCharm 的啟動方式；設定、快取與紀錄都放在新資料夾
    How PyCharm is started, with its settings, caches and logs in a new folder.

    它仍會寫入目前使用者共用的 JetBrains 資料夾（識別碼、使用者條款的快取、背景服務），設定環境變數也擋不住
    It still writes to the JetBrains folders that the current user's products share (ids, a cached agreement, a background service),
    which environment variables do not prevent.

    :param executable: 執行檔 / the executable
    :param settings: 全新的設定資料夾 / its new settings folder
    :return: 要量的編輯器 / the editor
    """
    # 設定資料夾已經存在時，才不會停在「匯入設定」的對話框 / With a settings folder there already, it does not stop at its import dialog.
    options = settings / "config" / "options"
    options.mkdir(parents=True)
    # 專案一律開在新視窗，也不自動開啟 README 的預覽：那是一個瀏覽器，會多算好幾百 MB
    # Projects open in windows of their own, and no README preview opens by itself: that is a browser, which would add hundreds of megabytes.
    (options / "ide.general.xml").write_text(
        '<application><component name="GeneralSettings"><option name="confirmOpenNewProject2" value="0" /></component></application>', encoding="utf-8")
    (options / "advancedSettings.xml").write_text(
        '<application><component name="AdvancedSettings"><option name="settings"><map>'
        '<entry key="ide.open.readme.md.on.startup" value="false" /></map></option></component></application>', encoding="utf-8")
    properties = settings / "idea.properties"
    folders = {f"idea.{part}.path": (settings / part).as_posix() for part in ("config", "system", "plugins", "log")}
    lines = [f"{key}={value}" for key, value in folders.items()]
    properties.write_text("\n".join([*lines, "idea.trust.all.projects=true", "ide.show.tips.on.startup.default.value=false"]) + "\n", encoding="utf-8")
    return Editor("PyCharm", executable, {"PYCHARM_PROPERTIES": str(properties)},
                  review=lambda sample: [str(executable), "diff", str(sample.original), str(sample.changed)],
                  project=lambda folder: [str(executable), str(folder)],
                  difference=lambda sample: [str(executable), "diff", str(sample.original), str(sample.changed)],
                  seconds=45, settle=120)


def total(memory: dict[str, list[float]]) -> float:
    """
    加總整個程序樹
    Add up the whole tree.

    :param memory: 程式名稱對到 MiB / program names to MiB
    :return: MiB
    """
    return sum(sum(each) for each in memory.values())


def measure(editor: Editor, sample: Sample, folder: Path, runs: int, keep: Path | None) -> None:
    """
    量一個編輯器的時間與記憶體，結果放進 editor.results
    Measure the time and memory of one editor into editor.results.

    :param editor: 要量的編輯器 / the editor
    :param sample: 示範倉庫 / the sample
    :param folder: 暫存資料夾 / a folder for temporary files
    :param runs: 計時幾次 / how many launches to time
    :param keep: 保留最後一張畫面的地方 / where to keep the last picture
    """
    _logger.info("%s: warming up", editor.name)
    memory_with(editor, sample, WORKTREES)
    script = folder / "recognize.ps1"
    script.write_text(OCR_SCRIPT, encoding="utf-8")
    with subprocess.Popen([shutil.which("powershell.exe") or "powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(script), "-Marker", READABLE_PART],
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as recognizer:
        times = [time_to_difference(editor, sample, folder, recognizer, keep if run == 0 else None) for run in range(runs)]
        recognizer.stdin.close()
    editor.results["seconds"] = times
    _logger.info("%s: first difference after %s s", editor.name, times)
    for name, count in (("one", 1), ("three", WORKTREES)):
        memory = memory_with(editor, sample, count, keep)
        editor.results[name] = {"total": total(memory), "processes": memory}
        _logger.info("%s: %d worktree(s) open: %.0f MiB private in %d processes", editor.name, count, total(memory), sum(map(len, memory.values())))


def main() -> int:
    """
    命令列進入點
    The command line entry point.

    :return: 每一次都看得到差異時為 0 / 0 when every launch showed the difference
    """
    logging.basicConfig(level=logging.INFO, format="%(message)s")
    parser = argparse.ArgumentParser(description="Compare how soon a difference shows and how much memory it takes")
    parser.add_argument("--jeditor", type=Path, default=REPO_ROOT / "dist" / "launcher.dist" / "JEditorNative.exe")
    parser.add_argument("--vscode", type=Path, help="Code.exe")
    parser.add_argument("--vscode-extensions", type=Path, help="an extensions folder with the Python extension")
    parser.add_argument("--pycharm", type=Path, help="pycharm64.exe")
    parser.add_argument("--commit", default="HEAD", help="the commit of this repository to open")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--only", nargs="*", default=[], help="measure only the editors with these names")
    parser.add_argument("--folder", type=Path, help="where the temporary files go")
    parser.add_argument("--pictures", type=Path, help="keep the last picture of the first launch here")
    parser.add_argument("--output", type=Path, help="write the results as JSON")
    arguments = parser.parse_args()
    if sys.platform != "win32":
        parser.error("this comparison runs on Windows only")
    with tempfile.TemporaryDirectory(prefix="jeditor-compare-", dir=arguments.folder, ignore_cleanup_errors=True) as temporary:
        folder = Path(temporary)
        sample = write_sample(folder, arguments.commit)
        editors = [jeditor(arguments.jeditor, folder / "jeditor")]
        if arguments.vscode:
            editors.append(vscode(arguments.vscode, folder / "vscode", None))
            editors.append(vscode(arguments.vscode, folder / "vscode-plain", None, ai=False))
        if arguments.vscode and arguments.vscode_extensions:
            editors.append(vscode(arguments.vscode, folder / "vscode-python", arguments.vscode_extensions))
        if arguments.pycharm:
            editors.append(pycharm(arguments.pycharm, folder / "pycharm"))
        editors = [editor for editor in editors if not arguments.only or editor.name in arguments.only]
        for editor in editors:
            measure(editor, sample, folder, arguments.runs, arguments.pictures)
    for editor in editors:
        seen = [each for each in editor.results["seconds"] if each is not None]
        _logger.info("%-20s %s s   one: %6.0f MiB   three: %6.0f MiB", editor.name, f"{statistics.median(seen):5.2f}" if seen else "never",
                     editor.results["one"]["total"], editor.results["three"]["total"])
    if arguments.output:
        arguments.output.write_text(json.dumps({editor.name: editor.results for editor in editors}, indent=2), encoding="utf-8")
    return 0 if all(None not in editor.results["seconds"] for editor in editors) else 1


if __name__ == "__main__":
    sys.exit(main())
