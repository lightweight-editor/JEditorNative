#pragma once

#include "core/ProjectLayout.h"

#include <QFutureWatcher>
#include <QObject>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

namespace je {

/// 掃描時略過的資料夾（版本控制、虛擬環境、快取、建置輸出）。
/// Folders skipped while scanning: version control, virtual environments, caches, build output.
bool isIgnoredDirectory(const QString& name);

/// 列出專案裡的檔案（相對路徑，以 / 分隔），最多 limit 個；cancel 為真時提早結束。
/// List '/'-separated project files up to limit, stopping as soon as cancel is set.
QStringList scanProjectFiles(const QString& root, int limit, const std::atomic_bool* cancel = nullptr,
                             const QStringList& excluded = {});

QStringList scanProjectFiles(const ProjectLayout& layout, int limit, const std::atomic_bool* cancel = nullptr);

enum class ProjectScope { Project, Sources, Tests };

/// 路徑字串共享儲存空間，GUI 切換範圍只換清單，不需要重新篩過每個檔案。
/// Scope lists share their path strings. Switching scopes on the GUI never walks the files.
struct ProjectFiles {
    QStringList all;
    QStringList sources;
    QStringList tests;
};

class FileIndex : public QObject {
    Q_OBJECT

public:
    static constexpr int kFileLimit = 200000;

    explicit FileIndex(QObject* parent = nullptr);
    ~FileIndex() override;

    void rebuild(const QString& root, const QStringList& excluded = {});
    void setLayout(const ProjectLayout& layout);
    /// 保留附加根目錄和標記重新掃描 / Rescan the same roots and marks.
    void refresh();

    quint64 generation() const { return generation_; }
    const ProjectLayout& layout() const { return layout_; }
    QString root() const { return layout_.root(); }
    QStringList excluded() const { return layout_.excluded(); }
    const QStringList& files(ProjectScope scope = ProjectScope::Project) const;
    bool isReady() const { return ready_; }
    bool isIndexing() const { return watcher_ != nullptr; }

signals:
    void projectChanged();
    void rebuilding();
    void cancelled();
    void ready();

private:
    void cancelRunning();

    quint64 generation_ = 0;
    ProjectLayout layout_;
    ProjectFiles files_;
    bool ready_ = false;
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<ProjectFiles>* watcher_ = nullptr;
};

}  // namespace je
