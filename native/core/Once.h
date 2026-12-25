#pragma once

#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace je {

/// 只會執行一次的回呼：逾時和答案誰先到就用誰 / A callback that runs once: the timeout or the answer, whichever comes first.
/// 參數型別只由呼叫端寫明，不從 callback 推導：GCC 與 Clang 會想繼續推導，傳 lambda 就編譯不過
/// The argument types come only from the caller, never from the callback: GCC and Clang would go on deducing them, and then a
/// lambda does not compile.
template <typename... Arguments>
std::function<void(Arguments...)> once(std::type_identity_t<std::function<void(Arguments...)>> callback) {
    auto pending = std::make_shared<std::function<void(Arguments...)>>(std::move(callback));
    return [pending](Arguments... arguments) {
        if (const auto run = std::exchange(*pending, nullptr)) {
            run(arguments...);
        }
    };
}

}  // namespace je
