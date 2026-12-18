#pragma once

#include <QString>
#include <QStringList>

namespace je {

bool isJavaScriptFile(const QString& path);
bool isChromePageEndpoint(const QString& endpoint);

/// 啟動 JavaScript 偵錯轉接器的指令，或無法啟動的原因。
/// The command that starts the JavaScript debug adapter, or why it cannot start.
struct JavaScriptAdapterLaunch {
    enum class Error { None, NodeMissing, NodeInvalid, Script };

    QStringList command;
    Error error = Error::None;
    /// 使用的 Node.js（失敗時是設定值或空白）/ The Node.js used (on failure the configured value or empty).
    QString node;
};

/// 使用者指定的 Node.js 路徑；空白表示用 PATH 上的 node。
/// The Node.js the user chose; empty means node on PATH.
QString nodeExecutableSetting();
void setNodeExecutableSetting(const QString& path);

/// 存在的絕對路徑執行檔（Windows 只接受 .exe，批次檔會經 cmd.exe 重新解析參數）。
/// An existing executable at an absolute path (only .exe on Windows: a batch file re-parses its
/// arguments through cmd.exe).
bool isUsableNodeExecutable(const QString& path);

/// 在 PATH 上找 node，略過相對路徑和 trustedRoot 底下的資料夾（專案裡的程式不能冒充 Node.js）。
/// Find node on PATH, skipping relative entries and folders under trustedRoot, so a program inside
/// the project cannot pose as Node.js.
QString findNodeOnPath(const QString& pathVariable, const QString& trustedRoot);

/// 把內嵌的轉接器寫進本行程建立的私人暫存資料夾，每次使用前都比對內容；失敗時回傳空白。
/// 會讀寫檔案，只能在工作執行緒呼叫。
/// Write the embedded adapter into a private temporary folder this process created, comparing its
/// content before every use; empty on failure. It touches the disk, so call it on a worker thread.
QString javaScriptAdapterScriptPath();

/// 找出 Node.js 並備妥轉接器檔案；在工作執行緒呼叫。
/// Resolve Node.js and prepare the adapter file; call it on a worker thread.
JavaScriptAdapterLaunch prepareJavaScriptAdapter(const QString& configuredNode, const QString& trustedRoot,
                                                 const QString& pathVariable);

}  // namespace je
