#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <clocale>
#include <cstdio>
#include <cwchar>

namespace {

using Microsoft::WRL::ComPtr;

HRESULT checkCommand(PCWSTR path) {
    CLSID clsid{};
    HRESULT hr = CLSIDFromString(L"{032a3894-97c9-4805-b122-f07e6c9bd03e}", &clsid);
    ComPtr<IExplorerCommand> command;
    if (SUCCEEDED(hr)) {
        hr = CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&command));
    }
    ComPtr<IShellItem> item;
    if (SUCCEEDED(hr)) {
        hr = SHCreateItemFromParsingName(path, nullptr, IID_PPV_ARGS(&item));
    }
    ComPtr<IShellItemArray> items;
    if (SUCCEEDED(hr)) {
        hr = SHCreateShellItemArrayFromShellItem(item.Get(), IID_PPV_ARGS(&items));
    }
    EXPCMDSTATE state = ECS_HIDDEN;
    if (SUCCEEDED(hr)) {
        hr = command->GetState(items.Get(), TRUE, &state);
    }
    if (FAILED(hr) || state != ECS_ENABLED) {
        return FAILED(hr) ? hr : S_FALSE;
    }
    PWSTR title = nullptr;
    hr = command->GetTitle(items.Get(), &title);
    if (SUCCEEDED(hr) && title && *title) {
        std::wprintf(L"%ls\n", title);
    } else if (SUCCEEDED(hr)) {
        hr = E_UNEXPECTED;
    }
    CoTaskMemFree(title);
    return hr;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    std::setlocale(LC_CTYPE, ".UTF8");
    if (argc != 2) {
        std::fwprintf(stderr, L"Usage: JEditorExplorerCheck.exe <absolute file path>\n");
        return 2;
    }
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (SUCCEEDED(hr)) {
        hr = checkCommand(argv[1]);
        CoUninitialize();
    }
    if (hr != S_OK) {
        std::fwprintf(stderr, L"Explorer command unavailable (0x%08lX)\n", static_cast<unsigned long>(hr));
        return 1;
    }
    return 0;
}
