#pragma once

#include "core/RunConfig.h"

namespace je {

/// 和 ProfileRunner.py 同步，兩邊都檢查 / Enforce these limits on both sides of ProfileRunner.py.
inline constexpr qint64 kMaxProfileBytes = 2 * 1024 * 1024;
inline constexpr int kMaxProfileFunctions = 1200;
inline constexpr int kMaxProfileEdges = 4800;

/// 分析器只決定如何量測；ProfileRunner.py 把每種結果都轉成同一份報告。
/// The profiler decides only how to measure. ProfileRunner.py converts every result to one report.
enum class ProfilerKind { CProfile, YappiWall, YappiCpu, Pyinstrument };
inline constexpr ProfilerKind kProfilerKinds[] = {ProfilerKind::CProfile, ProfilerKind::YappiWall, ProfilerKind::YappiCpu,
                                                  ProfilerKind::Pyinstrument};

/// 設定與報告使用的穩定代號 / The stable identifier stored in settings and reports.
QString profilerId(ProfilerKind kind);
/// 不認得的代號回到內建的 cProfile / Unknown identifiers fall back to the built-in cProfile.
ProfilerKind profilerFromId(const QString& id);
/// 需要安裝的套件，內建分析器為空字串 / The package to install, empty for the built-in profiler.
QString profilerPackage(ProfilerKind kind);
QString profilerLabel(ProfilerKind kind);
/// 取樣式分析器沒有呼叫次數 / A sampling profiler records no call counts.
bool profilerCountsCalls(ProfilerKind kind);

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
    ProfilerKind profiler = ProfilerKind::CProfile;
    /// 為 false 時 calls 是取樣數，函式與呼叫邊的次數都是 0。
    /// When false, calls is the sample count and every function and edge count is zero.
    bool counted = true;
    bool truncated = false;
    double elapsedSeconds = 0;
    qint64 calls = 0;
    QList<ProfileFunction> functions;
    QList<ProfileEdge> edges;
};

/// 在背景執行緒執行，directory 必須是該工作的專屬暫存目錄。
/// Worker-only. Give each invocation a private temporary directory.
ProfileLaunch prepareProfile(const RunConfig& config, RunCommand command, const QString& directory,
                             ProfilerKind profiler = ProfilerKind::CProfile);
ProfileReport readProfileReport(const QString& file, const QString& workingDirectory, const QString& projectRoot,
                                const std::atomic_bool& cancel);

}  // namespace je
