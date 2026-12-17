#pragma once

#include "core/LspTypes.h"
#include "core/ProjectLayout.h"

#include <QFutureWatcher>
#include <QHash>
#include <QObject>

#include <atomic>
#include <functional>
#include <memory>

namespace je {

enum class UsageKind { Unknown, Read, Write, ReadWrite, Import, Declaration };

/// UTF-16 座標指向原始檔案，預覽只保留命中處附近的文字。
/// Positions are UTF-16 offsets into the original file. Previews retain a small window around each hit.
struct LocationItem {
    QString path;
    int line = 0;
    int column = 0;
    int length = 0;
    QString preview;
    UsageKind kind = UsageKind::Unknown;
    QString container;
};

struct UsageRequest {
    enum class Scope { Everywhere, Project, OpenFiles, CurrentFile };
    Scope scope = Scope::Everywhere;
    ProjectLayout project;
    QString currentPath;
    QHash<QString, QString> buffers;
    QList<LspLocation> locations;
    QJsonValue response;
};

struct UsageResults {
    QList<LocationItem> items;
    bool truncated = false;
};

UsageResults collectUsages(const UsageRequest& request, const std::atomic_bool& cancel);

class UsageSearch final : public QObject {
    Q_OBJECT

public:
    explicit UsageSearch(QObject* parent);
    ~UsageSearch() override;
    void cancel();
    void start(const UsageRequest& request, std::function<void(const UsageResults&)> receive);

signals:
    void cancelled();

private:
    std::shared_ptr<std::atomic_bool> cancel_;
    QFutureWatcher<UsageResults>* watcher_ = nullptr;
};

}  // namespace je
