#pragma once

#include "core/RunAnything.h"

#include <QDialog>
#include <QList>
#include <QString>

class QLabel;
class QLineEdit;
class QListWidget;

namespace je {

/// PyCharm 的 Run Anything（連按兩下 Ctrl）：輸入一行指令，邊打邊列出設定、最近指令與補完。
/// Enter 執行、Shift+Enter 以除錯執行 Python、Tab 把選到的建議補進輸入框。
/// PyCharm's Run Anything (double Ctrl): type a command line while configurations, recent commands and
/// completions are listed. Enter runs, Shift+Enter debugs Python, Tab copies the selected suggestion
/// into the input.
class RunAnythingPopup : public QDialog {
    Q_OBJECT

public:
    /// folder 是指令執行的資料夾，顯示在下方的提示列 / folder is where commands run, shown in the hint row.
    RunAnythingPopup(QWidget* parent, RunAnythingInputs inputs, const QString& folder);

    /// package.json 在背景讀完後才補上 / Filled in once package.json has been read in the background.
    void setNpmScripts(const QStringList& scripts);
    void popup();
    QString query() const;

signals:
    /// configuration 為 true 時 text 是設定名稱，否則是一行指令 / text is a configuration name when
    /// configuration is true, otherwise a command line.
    void executeRequested(const QString& text, bool configuration, bool debug);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void refresh();
    void choose(bool debug);
    void complete();
    QString detailFor(const RunAnythingSuggestion& suggestion) const;

    QLineEdit* input_;
    QListWidget* list_;
    QLabel* folder_;
    QString folderPath_;
    RunAnythingInputs inputs_;
    QList<RunAnythingSuggestion> suggestions_;
};

/// 連按兩下 Ctrl 的偵測：裝在整個應用程式上，只在主視窗作用中、沒有對話框或彈出選單時觸發。
/// Detects a double Ctrl press: installed on the whole application, firing only while the main window
/// is active and no modal dialog or popup is open.
class DoubleCtrlFilter : public QObject {
    Q_OBJECT

public:
    explicit DoubleCtrlFilter(QWidget* window);
    ~DoubleCtrlFilter() override;

signals:
    void triggered();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void onKey(const QEvent* event);
    bool eligible() const;

    QWidget* window_;
    DoubleTapDetector detector_;
};

}  // namespace je
