#pragma once

#include <QObject>

namespace je {

class CodeEditor;

/// PyCharm 的 Python 打字輔助：類別裡打 "def name(" 自動補上 self/cls，在 def 下打 """ 再按 Enter 產生 docstring。
/// PyCharm's Python typing assists: "def name(" in a class gets self or cls, and """ + Enter below a def
/// produces a docstring stub.
class PythonTypingAssist : public QObject {
    Q_OBJECT

public:
    explicit PythonTypingAssist(CodeEditor* editor);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void onTyped(const QString& text);
    bool expandDocstring();

    CodeEditor* editor_;
};

}  // namespace je
