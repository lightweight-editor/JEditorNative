#pragma once

#include <QString>

#include <functional>

namespace je {

class ExplorerExtension {
public:
    enum class Result { Unavailable, AlreadyInstalled, Installed, Cancelled, Failed };
    enum class Registration { Missing, Present, Error };

    static Result ensureInstalled(const QString& executable);
    static Result ensureInstalled(const QString& executable, bool windows11,
                                  const std::function<Registration()>& registration,
                                  const std::function<Result(const QString&)>& install);
};

}  // namespace je
