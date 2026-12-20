#pragma once

#include "core/MergeConflicts.h"

#include <QDialog>

#include <functional>

class QLabel;
class QPlainTextEdit;
class QPushButton;

namespace je {

class GitRepository;

/// PyCharm 的三方合併視窗：左邊 Yours、中間可編輯的結果、右邊 Theirs。結果一開始是共同祖先，
/// 每段變更可接受左邊、右邊、兩邊或忽略；套用時在背景以 QSaveFile 寫入再 git add。
/// PyCharm's three-way merge window: Yours on the left, the editable result in the middle, Theirs on
/// the right. The result starts as the common ancestor; each change can take the left, the right,
/// both or be ignored. Apply writes it with QSaveFile on a worker, then runs git add.
class MergeDialog : public QDialog {
    Q_OBJECT

public:
    using SaveAll = std::function<bool(std::function<void()>)>;
    enum class Choice { Left, Right, Both, Ignore };

    MergeDialog(QWidget* parent, GitRepository* repository, const QString& relativePath, SaveAll saveAll);

    /// 開啟一個檔案的合併，已開啟時帶到前面 / Open a file's merge, or bring the open one forward.
    static MergeDialog* showFor(QWidget* window, GitRepository* repository, const QString& relativePath,
                                const SaveAll& saveAll);

    QString relativePath() const { return path_; }
    bool isLoaded() const { return loaded_; }
    QString resultText() const;
    int unresolvedCount() const;
    int conflictCount() const { return merge_.conflicts(); }

    void resolveCurrent(Choice choice);
    void applyNonConflicting();
    void selectConflict(int direction);
    void apply();

    void reject() override;

private:
    struct Chunk {
        int start = 0;
        int count = 0;
        bool resolved = false;
    };

    QWidget* buildToolbar();
    QWidget* buildButtons();
    void load();
    void showMerge(const MergeVersions& versions);
    void edit(const std::function<void()>& change);
    void replaceChunk(int index, const QStringList& lines);
    void onContentsChange(int position);
    void selectChunk(int index);
    void trackCursor();
    void refreshView();
    void highlight();
    void write(const QString& text);
    void resolveWhole(ConflictSide side);
    void finishWrite(const QString& error);
    QList<int> navigable() const;

    GitRepository* repository_;
    QString path_;
    SaveAll saveAll_;
    QPlainTextEdit* left_;
    QPlainTextEdit* result_;
    QPlainTextEdit* right_;
    QLabel* status_;
    QPushButton* previous_ = nullptr;
    QPushButton* next_ = nullptr;
    QPushButton* acceptLeft_ = nullptr;
    QPushButton* acceptRight_ = nullptr;
    QPushButton* acceptBoth_ = nullptr;
    QPushButton* ignore_ = nullptr;
    QPushButton* nonConflicting_ = nullptr;
    QPushButton* wholeYours_ = nullptr;
    QPushButton* wholeTheirs_ = nullptr;
    QPushButton* apply_ = nullptr;
    ThreeWayMerge merge_;
    QList<Chunk> chunks_;
    bool crlf_ = false;
    int current_ = -1;
    int blockCount_ = 0;
    bool loaded_ = false;
    bool applying_ = false;
    bool busy_ = false;
};

}  // namespace je
