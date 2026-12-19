#include "core/ClosedTabs.h"

#include "core/LspTypes.h"

namespace je {

void ClosedTabStack::push(const ClosedTab& tab) {
    if (tab.path.isEmpty()) {
        return;
    }
    // 同一個檔案關了又開、開了又關，只留最後一次，重開時才不會連續開到同一個檔案
    // A file closed several times keeps only its latest entry, so reopening never lands on it twice.
    const QString key = pathKey(tab.path);
    tabs_.removeIf([&key](const ClosedTab& entry) { return pathKey(entry.path) == key; });
    tabs_.append(tab);
    if (tabs_.size() > kLimit) {
        tabs_.remove(0, tabs_.size() - kLimit);
    }
}

std::optional<ClosedTab> ClosedTabStack::pop(const std::function<bool(const QString&)>& canReopen) {
    while (!tabs_.isEmpty()) {
        ClosedTab tab = tabs_.takeLast();
        if (!canReopen || canReopen(tab.path)) {
            return tab;
        }
    }
    return std::nullopt;
}

}  // namespace je
