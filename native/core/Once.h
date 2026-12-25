#pragma once

#include <functional>
#include <memory>
#include <utility>

namespace je {

/// 只會執行一次的回呼：逾時和答案誰先到就用誰 / A callback that runs once: the timeout or the answer, whichever comes first.
template <typename... Arguments>
std::function<void(Arguments...)> once(std::function<void(Arguments...)> callback) {
    auto pending = std::make_shared<std::function<void(Arguments...)>>(std::move(callback));
    return [pending](Arguments... arguments) {
        if (const auto run = std::exchange(*pending, nullptr)) {
            run(arguments...);
        }
    };
}

}  // namespace je
