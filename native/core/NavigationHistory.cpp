#include "core/NavigationHistory.h"

#include "core/LspTypes.h"

#include <cstdlib>

namespace je {

bool NavigationHistory::isNear(const NavigationPoint& left, const NavigationPoint& right) {
    return pathKey(left.path) == pathKey(right.path) && std::abs(left.line - right.line) < kNearLines;
}

void NavigationHistory::push(QList<NavigationPoint>& stack, const NavigationPoint& point) {
    if (!stack.isEmpty() && isNear(stack.last(), point)) {
        stack.last() = point;
        return;
    }
    stack.append(point);
    if (stack.size() > kLimit) {
        stack.removeFirst();
    }
}

void NavigationHistory::record(const NavigationPoint& point) {
    if (point.path.isEmpty()) {
        return;
    }
    push(back_, point);
    forward_.clear();
}

std::optional<NavigationPoint> NavigationHistory::back(const NavigationPoint& current) {
    // 和目前位置相近的紀錄跳過，否則按 Back 看起來沒反應
    // Entries next to where the cursor already is are skipped; otherwise Back would seem to do nothing.
    while (!back_.isEmpty() && !current.path.isEmpty() && isNear(back_.last(), current)) {
        back_.removeLast();
    }
    if (back_.isEmpty()) {
        return std::nullopt;
    }
    if (!current.path.isEmpty()) {
        push(forward_, current);
    }
    return back_.takeLast();
}

std::optional<NavigationPoint> NavigationHistory::forward(const NavigationPoint& current) {
    while (!forward_.isEmpty() && !current.path.isEmpty() && isNear(forward_.last(), current)) {
        forward_.removeLast();
    }
    if (forward_.isEmpty()) {
        return std::nullopt;
    }
    if (!current.path.isEmpty()) {
        push(back_, current);
    }
    return forward_.takeLast();
}

void NavigationHistory::renamePath(const QString& oldPath, const QString& newPath) {
    const QString oldKey = pathKey(oldPath);
    for (QList<NavigationPoint>* stack : {&back_, &forward_}) {
        for (qsizetype i = stack->size() - 1; i >= 0; --i) {
            const QString key = pathKey((*stack)[i].path);
            // 資料夾改名時，底下所有檔案的路徑一起換 / Renaming a folder moves every file under it.
            const bool inside = key.startsWith(oldKey + u'/');
            if (key != oldKey && !inside) {
                continue;
            }
            if (newPath.isEmpty()) {
                stack->removeAt(i);
            } else {
                (*stack)[i].path = newPath + (*stack)[i].path.mid(oldPath.size());
            }
        }
    }
}

}  // namespace je
