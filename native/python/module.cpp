// jeditor_native._core：把 C++ 編輯器包成 Python 擴充模組，Python 這一層只負責啟動。
// jeditor_native._core: the C++ editor as a Python extension module; the Python layer only starts it.
//
// 只用穩定 ABI（3.11 起），所以同一個 .pyd 可在 3.11 ～ 3.14 載入。
// Only the stable ABI (3.11 on) is used, so one .pyd loads on 3.11 to 3.14.
#ifndef Py_LIMITED_API
#define Py_LIMITED_API 0x030B0000
#endif
#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "app/Application.h"

#include <string>
#include <vector>

namespace {

// run(argv: list[str]) -> int
PyObject* run(PyObject* /*module*/, PyObject* args) {
    PyObject* sequence = nullptr;
    if (PyArg_ParseTuple(args, "O", &sequence) == 0) {
        return nullptr;
    }
    PyObject* list = PySequence_List(sequence);
    if (list == nullptr) {
        return nullptr;
    }
    std::vector<std::string> storage;
    const Py_ssize_t count = PyList_Size(list);
    storage.reserve(static_cast<std::size_t>(count));
    for (Py_ssize_t i = 0; i < count; ++i) {
        PyObject* item = PyList_GetItem(list, i);
        Py_ssize_t length = 0;
        const char* text = PyUnicode_AsUTF8AndSize(item, &length);
        if (text == nullptr) {
            Py_DECREF(list);
            return nullptr;
        }
        storage.emplace_back(text, static_cast<std::size_t>(length));
    }
    Py_DECREF(list);
    if (storage.empty()) {
        storage.emplace_back("jeditor_native");
    }
    std::vector<char*> argv;
    argv.reserve(storage.size() + 1);
    for (std::string& value : storage) {
        argv.push_back(value.data());
    }
    argv.push_back(nullptr);
    int argc = static_cast<int>(storage.size());
    int exitCode = 0;
    // 事件迴圈期間放開 GIL：編輯器不會呼叫回 Python
    // Release the GIL for the event loop: the editor never calls back into Python.
    Py_BEGIN_ALLOW_THREADS
    exitCode = je::runApplication(argc, argv.data(), je::ArgumentEncoding::Utf8);
    Py_END_ALLOW_THREADS
    return PyLong_FromLong(exitCode);
}

PyObject* version(PyObject* /*module*/, PyObject* /*unused*/) {
    return PyUnicode_FromString(je::applicationVersion());
}

PyMethodDef kMethods[] = {
    {"run", run, METH_VARARGS, "run(argv: list[str]) -> int\n\nStart the editor and return its exit code."},
    {"version", version, METH_NOARGS, "version() -> str\n\nThe version of the native editor."},
    {nullptr, nullptr, 0, nullptr},
};

PyModuleDef kModule = {
    PyModuleDef_HEAD_INIT, "_core", "The JEditor Native editor, written in C++.", -1, kMethods,
    nullptr, nullptr, nullptr, nullptr,
};

}  // namespace

PyMODINIT_FUNC PyInit__core(void) {
    return PyModule_Create(&kModule);
}
