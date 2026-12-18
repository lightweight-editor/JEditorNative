#include "core/Lessons.h"

#include <QCoreApplication>

namespace je {

namespace {

// 練習檔寫成可以直接執行的 Python，讓「執行」與「除錯」課程也有東西可跑
// The practice files are runnable Python, so the run and debug lesson has something to run.
const char* const kNavigationSample = "class Inventory:\n"
                                      "    def __init__(self):\n"
                                      "        self.items = {}\n"
                                      "\n"
                                      "    def add(self, name, count=1):\n"
                                      "        self.items[name] = self.items.get(name, 0) + count\n"
                                      "\n"
                                      "    def total(self):\n"
                                      "        return sum(self.items.values())\n"
                                      "\n"
                                      "\n"
                                      "store = Inventory()\n"
                                      "store.add(\"apple\", 3)\n"
                                      "print(store.total())\n";

const char* const kEditingSample = "def greet(name):\n"
                                   "    message = \"Hello, \" + name\n"
                                   "    print(message)\n"
                                   "    return message\n"
                                   "\n"
                                   "\n"
                                   "greet(\"world\")\n";

const char* const kRefactorSample = "def area(width, height):\n"
                                    "    return width * height * 0.5 + width * height * 0.5\n"
                                    "\n"
                                    "\n"
                                    "print(area(3, 4))\n";

}  // namespace

QList<Lesson> builtInLessons() {
    return {
        {"navigation", QT_TR_NOOP("Navigation"), kNavigationSample,
         {{QT_TR_NOOP("Open the file structure popup to see the classes and methods of this file."), "Ctrl+F12"},
          {QT_TR_NOOP("Put the caret on a use of Inventory and go to its declaration."), "Ctrl+B"},
          {QT_TR_NOOP("Show the recently opened files."), "Ctrl+E"},
          {QT_TR_NOOP("Find a file in the project by name."), "Ctrl+Shift+N"}}},
        {"editing", QT_TR_NOOP("Basic editing"), kEditingSample,
         {{QT_TR_NOOP("Duplicate the line with the caret."), "Ctrl+D"},
          {QT_TR_NOOP("Comment out the line with the caret."), "Ctrl+/"},
          {QT_TR_NOOP("Extend the selection from the word at the caret to larger code blocks."), "Ctrl+W"},
          {QT_TR_NOOP("Move the line with the caret up."), "Alt+Shift+Up"},
          {QT_TR_NOOP("Reformat the file."), "Ctrl+Alt+L"}}},
        {"assistance", QT_TR_NOOP("Code assistance"), kEditingSample,
         {{QT_TR_NOOP("Put the caret inside greet(…) and show its parameter info."), "Ctrl+P"},
          {QT_TR_NOOP("Show the quick documentation of print."), "Ctrl+Q"},
          {QT_TR_NOOP("Show the intention actions available at the caret."), "Alt+Return"},
          {QT_TR_NOOP("Find the usages of greet."), "Alt+F7"}}},
        {"refactoring", QT_TR_NOOP("Refactoring"), kRefactorSample,
         {{QT_TR_NOOP("Rename the parameter width everywhere it is used."), "Shift+F6"},
          {QT_TR_NOOP("Select width * height and introduce a variable for it."), "Ctrl+Alt+V"},
          {QT_TR_NOOP("Select the return expression and extract it into a method."), "Ctrl+Alt+M"}}},
        {"running", QT_TR_NOOP("Run and debug"), kNavigationSample,
         {{QT_TR_NOOP("Run the current file."), "Ctrl+Shift+F10"},
          {QT_TR_NOOP("Toggle a breakpoint on the line that calls store.add."), "Ctrl+F8"},
          {QT_TR_NOOP("Debug the selected configuration."), "Shift+F9"},
          {QT_TR_NOOP("Step over the current line while paused."), "F8"}}},
    };
}

QStringList knownLessonIds(const QStringList& ids) {
    QStringList known;
    for (const auto& lesson : builtInLessons()) {
        if (ids.contains(QLatin1String(lesson.id))) {
            known.append(QLatin1String(lesson.id));
        }
    }
    return known;
}

}  // namespace je
