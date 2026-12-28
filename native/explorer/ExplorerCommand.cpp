#include <windows.h>
#include <shobjidl.h>
#include <shlwapi.h>
#pragma warning(push)
#pragma warning(disable : 4324)
#include <wrl.h>
#pragma warning(pop)

#include <memory>
#include <string>

namespace je {

namespace {

constexpr wchar_t kVerb[] = L"Software\\Classes\\*\\shell\\JEditorNative";
constexpr wchar_t kCommand[] = L"Software\\Classes\\*\\shell\\JEditorNative\\command";

std::wstring readText(PCWSTR key, PCWSTR name) {
    DWORD bytes = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, nullptr, &bytes) != ERROR_SUCCESS) {
        return {};
    }
    std::wstring value(bytes / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key, name, RRF_RT_REG_SZ, nullptr, value.data(), &bytes) != ERROR_SUCCESS) {
        return {};
    }
    value.resize(wcslen(value.c_str()));
    return value;
}

std::wstring registeredEditor() {
    auto path = readText(kVerb, L"JEditorNativeOwner");
    const bool absolute = PathIsUNCW(path.c_str()) || (PathGetDriveNumberW(path.c_str()) >= 0 && path.size() > 2 && path[2] == L'\\');
    if (!absolute || path.find(L'"') != std::wstring::npos
        || _wcsicmp(PathFindFileNameW(path.c_str()), L"JEditorNative.exe") != 0
        || readText(kCommand, nullptr) != L"\"" + path + L"\" \"%1\"") {
        return {};
    }
    return path;
}

Microsoft::WRL::ComPtr<IShellItem> selectedFile(IShellItemArray* items) {
    DWORD count = 0;
    SFGAOF attributes = 0;
    Microsoft::WRL::ComPtr<IShellItem> item;
    if (!items || FAILED(items->GetCount(&count)) || count != 1 || FAILED(items->GetItemAt(0, &item))
        || FAILED(item->GetAttributes(SFGAO_FILESYSTEM | SFGAO_FOLDER, &attributes))
        || (attributes & (SFGAO_FILESYSTEM | SFGAO_FOLDER)) != SFGAO_FILESYSTEM) {
        return {};
    }
    return item;
}

HRESULT launch(const std::wstring& editor, PCWSTR path) {
    if (!path || wcschr(path, L'"') || PathIsRelativeW(path)) {
        return E_INVALIDARG;
    }
    auto arguments = L"\"" + editor + L"\" \"" + path + L"\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(editor.c_str(), arguments.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return S_OK;
}

}  // namespace

class __declspec(uuid("032a3894-97c9-4805-b122-f07e6c9bd03e")) ExplorerCommand final
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IExplorerCommand> {
public:
    IFACEMETHODIMP GetTitle(IShellItemArray*, PWSTR* title) override try {
        *title = nullptr;
        const auto label = readText(kVerb, nullptr);
        return label.empty() ? E_NOTIMPL : SHStrDupW(label.c_str(), title);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }

    IFACEMETHODIMP GetIcon(IShellItemArray*, PWSTR* icon) override try {
        *icon = nullptr;
        const auto path = registeredEditor();
        return path.empty() ? E_NOTIMPL : SHStrDupW(path.c_str(), icon);
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }

    IFACEMETHODIMP GetToolTip(IShellItemArray*, PWSTR* tip) override {
        *tip = nullptr;
        return E_NOTIMPL;
    }

    IFACEMETHODIMP GetCanonicalName(GUID* name) override {
        *name = __uuidof(ExplorerCommand);
        return S_OK;
    }

    IFACEMETHODIMP GetState(IShellItemArray* items, BOOL, EXPCMDSTATE* state) override try {
        *state = ECS_HIDDEN;
        if (!registeredEditor().empty() && selectedFile(items)) {
            *state = ECS_ENABLED;
        }
        return S_OK;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }

    IFACEMETHODIMP Invoke(IShellItemArray* items, IBindCtx*) override try {
        const auto item = selectedFile(items);
        if (!item) {
            return E_INVALIDARG;
        }
        const auto editor = registeredEditor();
        if (editor.empty()) {
            return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        }
        PWSTR path = nullptr;
        const HRESULT result = item->GetDisplayName(SIGDN_FILESYSPATH, &path);
        const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> file(path, CoTaskMemFree);
        return FAILED(result) ? result : launch(editor, file.get());
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }

    IFACEMETHODIMP GetFlags(EXPCMDFLAGS* flags) override {
        *flags = ECF_DEFAULT;
        return S_OK;
    }

    IFACEMETHODIMP EnumSubCommands(IEnumExplorerCommand** commands) override {
        *commands = nullptr;
        return E_NOTIMPL;
    }
};

CoCreatableClass(ExplorerCommand)

}  // namespace je

#pragma comment(linker, "/EXPORT:DllGetClassObject,PRIVATE")
#pragma comment(linker, "/EXPORT:DllCanUnloadNow,PRIVATE")

using ExplorerModule = Microsoft::WRL::Module<Microsoft::WRL::InProc>;

STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** object) {
    return ExplorerModule::GetModule().GetClassObject(clsid, iid, object);
}

STDAPI DllCanUnloadNow() {
    return ExplorerModule::GetModule().GetObjectCount() == 0 ? S_OK : S_FALSE;
}
