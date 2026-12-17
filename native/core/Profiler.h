#pragma once

#include "core/RunConfig.h"

namespace je {

/// 和 ProfileRunner.py 同步，兩邊都檢查 / Enforce these limits on both sides of ProfileRunner.py.
inline constexpr qint64 kMaxProfileBytes = 2 * 1024 * 1024;
inline constexpr int kMaxProfileFunctions = 1200;
inline constexpr int kMaxProfileEdges = 4800;

struct ProfileLaunch {
    RunCommand command;
    QString reportPath;
    QString error;
};

struct ProfileTiming {
    qint64 calls = 0;
    double selfSeconds = 0;
    double totalSeconds = 0;
};

struct ProfileFunction {
    QString name;
    QString path;
    int line = 0;
    bool inProject = false;
    qint64 recursiveCalls = 0;
    ProfileTiming timing;
    QList<int> incoming;
    QList<int> outgoing;
};

struct ProfileEdge {
    int caller = -1;
    int callee = -1;
    ProfileTiming timing;
};

/// 函式以索引識別，同名或遞迴函式仍可正確連結。
/// Indices disambiguate namesakes and allow recursive edges.
struct ProfileReport {
    enum class State { Missing, Invalid, TooLarge, Cancelled, Ready };
    State state = State::Missing;
    bool truncated = false;
    double elapsedSeconds = 0;
    qint64 calls = 0;
    QList<ProfileFunction> functions;
    QList<ProfileEdge> edges;
};

/// 在背景執行緒執行，directory 必須是該工作的專屬暫存目錄。
/// Worker-only. Give each invocation a private temporary directory.
ProfileLaunch prepareProfile(const RunConfig& config, RunCommand command, const QString& directory);
ProfileReport readProfileReport(const QString& file, const QString& workingDirectory, const QString& projectRoot,
                                const std::atomic_bool& cancel);

}  // namespace je
