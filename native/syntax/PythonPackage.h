#pragma once

#include "core/RopeBridge.h"

#include <atomic>

namespace je {

/// 在背景檢查套件內容並調整相對匯入。/ Check package contents and adjust relative imports on a worker.
RefactorResult moduleConversion(const RefactorRequest& request, const std::atomic_bool& cancel);

}  // namespace je
