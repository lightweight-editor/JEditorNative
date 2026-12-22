#pragma once

#include <QByteArray>

#include <optional>
#include <vector>

namespace je {

/// 啟動層把自己改過的變數名稱列在這裡（以 ; 分隔），原值放在 kLauncherOriginalPrefix 加上名稱的變數裡；
/// 原本沒設的變數不會有那個原值變數。
/// The launch layer lists the names of the variables it changed here (separated by ;) and keeps each original value
/// in a variable named kLauncherOriginalPrefix plus the name; a variable that was unset has no such original.
inline constexpr char kLauncherOverrides[] = "JEDITOR_LAUNCHER_OVERRIDES";
inline constexpr char kLauncherOriginalPrefix[] = "JEDITOR_ORIGINAL_";

/// 編輯器只為自己的 Qt 設定的環境變數（外掛路徑、平台、縮放）：記下原值，Qt 讀過之後還原。
/// 子程序（執行設定、終端機、外掛、git…）都以這個程序的環境為基底，不還原的話使用者自己的 PySide6 程式會
/// 載入編輯器那一版 Qt 的外掛。
/// Environment variables the editor sets only for its own Qt (plugin path, platform, scale): their original values
/// are recorded and put back once Qt has read them. Every child process (run configurations, terminals, plugins,
/// git…) starts from this process's environment; without the restore the user's own PySide6 program would load
/// plugins built for the editor's Qt.
class EnvironmentOverrides {
public:
    /// 設定變數；第一次設定時記下原值 / Set a variable, recording its original value the first time.
    void set(const char* name, const QByteArray& value);

    /// 接手啟動層改過的變數，並移除它留下的記錄變數 / Take over the variables the launch layer changed and remove
    /// the variables it used to record them.
    void adoptLauncherOverrides();

    /// 把每個變數還原成原值（原本沒設的就移除）/ Put every variable back to its original value (removing those that
    /// were unset).
    void restore();

private:
    void remember(const QByteArray& name, std::optional<QByteArray> original);

    struct Original {
        QByteArray name;
        std::optional<QByteArray> value;
    };
    std::vector<Original> originals_;
};

}  // namespace je
