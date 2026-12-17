#pragma once

#include "core/PythonInstaller.h"

#include <QObject>
#include <QStringList>

class QProcess;

namespace je {

/// 找出這台電腦上的 Python：PATH、python.org 的使用者安裝、uv 管理的版本、py 啟動器。
/// 結果整個程式共用並快取：慢的部分（uv、py -0p）只在第一次用到或要求重新整理時執行。
/// Finds the Pythons on this computer: PATH, python.org per-user installs, uv-managed versions and the
/// py launcher. The result is shared by the program and cached: the slow parts (uv, py -0p) run only
/// on first use or when a refresh is asked for.
class PythonDiscovery : public QObject {
    Q_OBJECT

public:
    static PythonDiscovery& instance();

    /// 找到的直譯器（以 / 分隔的路徑），沒跑過時先回傳快速找到的部分。
    /// The interpreters found ('/'-separated paths); before a scan only the quick part.
    QStringList interpreters() const { return interpreters_; }
    bool hasScanned() const { return scanned_; }
    bool isScanning() const { return pending_ > 0; }

    /// 第一次需要時才掃描 / Scan only the first time it is needed.
    void ensureScanned();
    void refresh();

    /// 找得到的安裝工具（uv、winget、系統的 curl）/ The installing tools that can be found.
    InstallTools tools() const;

signals:
    void updated();

private:
    explicit PythonDiscovery(QObject* parent = nullptr);
    void addFound(const QString& python);
    void startProbe(const QStringList& command, void (PythonDiscovery::*parse)(const QByteArray&));
    void parseUv(const QByteArray& output);
    void parseLauncher(const QByteArray& output);
    void probeFinished();

    QStringList interpreters_;
    bool scanned_ = false;
    int pending_ = 0;
};

}  // namespace je
