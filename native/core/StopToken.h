#pragma once

#include <atomic>
#include <memory>

namespace je {

/// std::stop_token 的可攜替代品：Apple 的 libc++ 預設不提供 <stop_token>，介面照標準命名以便日後換回。
/// 預設建構的權杖永遠不會要求停止。
/// A portable stand-in for std::stop_token: Apple's libc++ does not ship <stop_token> by default, so the interface
/// keeps the standard names for an easy switch back later. A default-constructed token never asks to stop.
class StopToken {
public:
    StopToken() = default;
    bool stop_requested() const noexcept { return flag_ && flag_->load(std::memory_order_acquire); }

private:
    friend class StopSource;
    explicit StopToken(std::shared_ptr<const std::atomic_bool> flag) : flag_(std::move(flag)) {}
    std::shared_ptr<const std::atomic_bool> flag_;
};

/// std::stop_source 的替代品；複製後共用同一個旗標 / The std::stop_source stand-in; copies share one flag.
class StopSource {
public:
    StopSource() : flag_(std::make_shared<std::atomic_bool>(false)) {}
    StopToken get_token() const { return StopToken(flag_); }
    void request_stop() noexcept { flag_->store(true, std::memory_order_release); }
    bool stop_requested() const noexcept { return flag_->load(std::memory_order_acquire); }

private:
    std::shared_ptr<std::atomic_bool> flag_;
};

}  // namespace je
