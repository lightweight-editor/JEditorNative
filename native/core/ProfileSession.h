#pragma once

#include "core/BackgroundTasks.h"
#include "core/ConsoleProcess.h"
#include "core/Profiler.h"

namespace je {

inline constexpr int kMinBenchmarkRuns = 2;
inline constexpr int kMaxBenchmarkRuns = 10;

struct BenchmarkStats {
    double minimum = 0;
    double median = 0;
    double mean = 0;
    double maximum = 0;
};

BenchmarkStats benchmarkStats(QList<double> seconds);

/// 一個工作階段只能啟動一次。基準測試只照已確認的次數執行，每次都有新的直譯器。
/// Single-use. Benchmarks launch one fresh interpreter per explicitly confirmed iteration.
class ProfileSession final : public QObject {
    Q_OBJECT

public:
    enum class Mode { Profile, Benchmark };
    enum class State { Idle, Preparing, Running, Reading, Finished, Failed, Cancelled };

    ProfileSession(Mode mode, int iterations, QObject* parent = nullptr);
    ~ProfileSession() override;
    /// 只在 start() 之前有效，基準測試不使用 / Takes effect only before start(). Benchmarks ignore it.
    void setProfiler(ProfilerKind profiler);
    void start(const RunConfig& config, RunCommand command, const QString& projectRoot);
    void cancel();
    void sendInput(const QString& line);

    Mode mode() const { return mode_; }
    ProfilerKind profiler() const { return profiler_; }
    int iterations() const { return iterations_; }
    State state() const { return state_; }
    bool active() const;
    const QString& error() const { return error_; }
    const QList<double>& samples() const { return samples_; }
    const ProfileReport& report() const { return report_; }

signals:
    void changed();
    void received(const QList<ConsoleSpan>& spans, bool truncated);

private:
    void prepare(const RunConfig& config);
    void launch();
    void onFinished(int code, bool crashed, const QString& error);
    void read();
    void finish(State state, QString error = {});

    const Mode mode_;
    const int iterations_;
    State state_ = State::Idle;
    ProfilerKind profiler_ = ProfilerKind::CProfile;
    BackgroundTasks::Id job_ = 0;
    std::shared_ptr<std::atomic_bool> cancel_ = std::make_shared<std::atomic_bool>(false);
    RunCommand command_;
    ConsoleProcess* process_ = nullptr;
    ConsoleDirectory directory_;
    QString reportPath_;
    QString projectRoot_;
    QString error_;
    QList<double> samples_;
    ProfileReport report_;
};

}  // namespace je
