#pragma once

#include <QDialog>

#include <functional>
#include <optional>

class QLabel;
class QPlainTextEdit;
class QProcess;
class QPushButton;
class QTimer;

namespace je {

/// 要反組譯的原始碼：名稱（顯示在標題與 co_filename）與內容（包含未存檔的修改）。
/// The source to disassemble: its name (shown in the title and as co_filename) and its text, unsaved edits included.
struct BytecodeSource {
    QString name;
    QString text;
};

/// 顯示 Python 位元組碼：以專案的直譯器在非同步 QProcess 中執行 dis，輸出放在唯讀的等寬文字區；
/// Refresh 重新讀取編輯器目前的內容。
/// Shows Python bytecode: dis runs with the project interpreter in an asynchronous QProcess and its output
/// goes into a read-only monospace view; Refresh reads the editor's current text again.
class BytecodeViewer : public QDialog {
    Q_OBJECT

public:
    /// source 傳回空值表示編輯器已關閉 / source returns nothing once the editor is closed.
    BytecodeViewer(std::function<QString()> interpreter, std::function<std::optional<BytecodeSource>()> source,
                   const QFont& font, QWidget* parent = nullptr);
    ~BytecodeViewer() override;

    void refresh();

private:
    void start(const QString& python, const BytecodeSource& source);
    void finish(int exitCode, bool crashed);

    std::function<QString()> interpreter_;
    std::function<std::optional<BytecodeSource>()> source_;
    QLabel* status_;
    QPlainTextEdit* output_;
    QPushButton* refreshButton_;
    QTimer* timeout_;
    QProcess* process_ = nullptr;
    QByteArray stdout_;
    QByteArray stderr_;
    bool tooLarge_ = false;
};

}  // namespace je
