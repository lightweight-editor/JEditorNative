// MainWindow 的選單分組：每個功能區自己建立選單項目，這裡再把相關項目收進子選單，讓每一層都短到一眼看完
// （對照 PyCharm 的 Go To、Find、Debugging Actions 等子選單）。
// The MainWindow menu grouping: each feature area adds its own items, and this table then gathers related items
// into submenus so every level stays short enough to scan at a glance (after PyCharm's Go To, Find, Debugging
// Actions and similar submenus).

#include "ui/MainWindow.h"

#include "ui/MenuLayout.h"

#include <QMenuBar>

namespace je {

namespace {

const QList<MenuGroup>& fileGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&File"), QT_TR_NOOP("New"), {QT_TR_NOOP("New File…"), QT_TR_NOOP("New Jupyter Notebook…"),
                                                  QT_TR_NOOP("New Project…"), QT_TR_NOOP("New Scratch File…")}},
        {QT_TR_NOOP("&File"), QT_TR_NOOP("File Encoding and Line Separators"),
         {QT_TR_NOOP("Reload with Encoding"), QT_TR_NOOP("Convert to Encoding"), QT_TR_NOOP("Line Separators")}},
        {QT_TR_NOOP("&File"), QT_TR_NOOP("Reload"), {QT_TR_NOOP("Reload All from Disk"), QT_TR_NOOP("Force Refresh")}},
        {QT_TR_NOOP("&File"), QT_TR_NOOP("Compare"), {QT_TR_NOOP("Compare Files…"), QT_TR_NOOP("Compare Folders…")}},
    };
    return groups;
}

const QList<MenuGroup>& editGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Copy Path"), {QT_TR_NOOP("Copy Path/Reference…"), QT_TR_NOOP("Copy Absolute Path")}},
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Paste Special"), {QT_TR_NOOP("Paste from History…"), QT_TR_NOOP("Paste as Plain Text")}},
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Find"),
         {QT_TR_NOOP("Find…"), QT_TR_NOOP("Replace…"), QT_TR_NOOP("Find Next"), QT_TR_NOOP("Find Previous"),
          QT_TR_NOOP("Next Occurrence of the Word at Caret"), QT_TR_NOOP("Previous Occurrence of the Word at Caret"),
          QT_TR_NOOP("Find in Files…"), QT_TR_NOOP("Replace in Files…"),
          QT_TR_NOOP("Search Structurally…"), QT_TR_NOOP("Replace Structurally…")}},
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Lines"),
         {QT_TR_NOOP("Duplicate Line or Selection"), QT_TR_NOOP("Delete Line"), QT_TR_NOOP("Start New Line\tShift+Enter"),
          QT_TR_NOOP("Start New Line Before Current\tCtrl+Alt+Enter"), QT_TR_NOOP("Move Line Up"), QT_TR_NOOP("Move Line Down")}},
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Caret and Selection"),
         {QT_TR_NOOP("Extend Selection"), QT_TR_NOOP("Shrink Selection"), QT_TR_NOOP("Add Selection for Next Occurrence"),
          QT_TR_NOOP("Unselect Occurrence"), QT_TR_NOOP("Select All Occurrences")}},
        {QT_TR_NOOP("&Edit"), QT_TR_NOOP("Text"), {QT_TR_NOOP("Cyclic Expand Word"), QT_TR_NOOP("Cyclic Expand Word (Backward)")}},
    };
    return groups;
}

const QList<MenuGroup>& navigateGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("Go To"),
         {QT_TR_NOOP("Go to Declaration"), QT_TR_NOOP("Go to Implementation(s)"), QT_TR_NOOP("Go to Type Declaration"),
          QT_TR_NOOP("Go to Super Method"), QT_TR_NOOP("Go to Test"), QT_TR_NOOP("Related Symbol..."),
          QT_TR_NOOP("Switch Header/Source"), QT_TR_NOOP("Navigation Bar"), QT_TR_NOOP("File Path…")}},
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("Usages"),
         {QT_TR_NOOP("Find Usages"), QT_TR_NOOP("Show Usages…"), QT_TR_NOOP("Find Usages in File"),
          QT_TR_NOOP("Highlight Usages in File"), QT_TR_NOOP("Find Usages Settings…"),
          QT_TR_NOOP("Next Occurrence in Results"), QT_TR_NOOP("Previous Occurrence in Results")}},
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("Hierarchy"),
         {QT_TR_NOOP("Call Hierarchy"), QT_TR_NOOP("Type Hierarchy"), QT_TR_NOOP("Method Hierarchy")}},
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("Bookmarks"),
         {QT_TR_NOOP("Toggle Bookmark"), QT_TR_NOOP("Show Bookmarks…"), QT_TR_NOOP("Next Bookmark"),
          QT_TR_NOOP("Previous Bookmark")}},
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("Tabs"),
         {QT_TR_NOOP("Next Tab"), QT_TR_NOOP("Previous Tab"), QT_TR_NOOP("Next Editor Tab"),
          QT_TR_NOOP("Previous Editor Tab"), QT_TR_NOOP("Switcher"), QT_TR_NOOP("Switcher Backward"),
          QT_TR_NOOP("Show List of Tabs…")}},
        {QT_TR_NOOP("&Navigate"), QT_TR_NOOP("In This File"),
         {QT_TR_NOOP("Next Method"), QT_TR_NOOP("Previous Method"), QT_TR_NOOP("Next Highlighted Error"),
          QT_TR_NOOP("Previous Highlighted Error"), QT_TR_NOOP("Custom Folding Region…")}},
    };
    return groups;
}

const QList<MenuGroup>& codeGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Code Completion"),
         {QT_TR_NOOP("Basic Completion\tCtrl+Space"), QT_TR_NOOP("Second Basic Completion"), QT_TR_NOOP("Type-Matching Completion"),
          QT_TR_NOOP("Insert Live Template…"), QT_TR_NOOP("Surround with Live Template…")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Generate"),
         {QT_TR_NOOP("Generate…"), QT_TR_NOOP("Override Methods…"), QT_TR_NOOP("Implement Methods…")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Comment"),
         {QT_TR_NOOP("Comment with Line Comment"), QT_TR_NOOP("Comment with Block Comment")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Move"),
         {QT_TR_NOOP("Move Statement Up"), QT_TR_NOOP("Move Statement Down"), QT_TR_NOOP("Move Element Left"),
          QT_TR_NOOP("Move Element Right")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Analyze Code"),
         {QT_TR_NOOP("Inspect Code…"), QT_TR_NOOP("Run Inspection…"), QT_TR_NOOP("Configure Current File Analysis…"),
          QT_TR_NOOP("Next Typo"), QT_TR_NOOP("Error Description")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Code Info"),
         {QT_TR_NOOP("Type Info"), QT_TR_NOOP("Quick Definition"), QT_TR_NOOP("Context Info")}},
        {QT_TR_NOOP("&Code"), QT_TR_NOOP("Folding"), {QT_TR_NOOP("Folding Extras")}},
    };
    return groups;
}

const QList<MenuGroup>& runGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("Debugging Actions"),
         {QT_TR_NOOP("Resume Program"), QT_TR_NOOP("Pause Program"), QT_TR_NOOP("Step Over"), QT_TR_NOOP("Step Into"),
          QT_TR_NOOP("Smart Step Into"), QT_TR_NOOP("Force Step Into"), QT_TR_NOOP("Step Out"),
          QT_TR_NOOP("Force Step Over"), QT_TR_NOOP("Run to Cursor"), QT_TR_NOOP("Force Run to Cursor"),
          QT_TR_NOOP("Jump to Cursor"),
          QT_TR_NOOP("Show Execution Point"), QT_TR_NOOP("Evaluate Expression…"), QT_TR_NOOP("Quick Evaluate Expression")}},
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("Breakpoints"),
         {QT_TR_NOOP("Toggle Line Breakpoint"), QT_TR_NOOP("Toggle Temporary Line Breakpoint"),
          QT_TR_NOOP("View Breakpoints…"), QT_TR_NOOP("Mute Breakpoints"), QT_TR_NOOP("Exception Breakpoints")}},
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("Attach"),
         {QT_TR_NOOP("Attach to debugpy…"), QT_TR_NOOP("Attach to Process…"), QT_TR_NOOP("Debug on Remote Host…")}},
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("JavaScript"),
         {QT_TR_NOOP("Debug JavaScript with Node.js"), QT_TR_NOOP("Connect to Chrome…"), QT_TR_NOOP("Node.js Interpreter…")}},
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("Tests"),
         {QT_TR_NOOP("Run Tests in Current File"), QT_TR_NOOP("Run All Tests in Project"), QT_TR_NOOP("Rerun Tests")}},
        {QT_TR_NOOP("R&un"), QT_TR_NOOP("Coverage and Profiling"),
         {QT_TR_NOOP("Run with Coverage"), QT_TR_NOOP("Show Code Coverage Data"), QT_TR_NOOP("Profile"),
          QT_TR_NOOP("Profile With"), QT_TR_NOOP("Benchmark…"), QT_TR_NOOP("Show Profiler")}},
    };
    return groups;
}

const QList<MenuGroup>& gitGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&Git"), QT_TR_NOOP("Current File"),
         {QT_TR_NOOP("Add File to VCS"), QT_TR_NOOP("Show Diff"), QT_TR_NOOP("Annotate with Git Blame"),
          QT_TR_NOOP("Show History for Current File"), QT_TR_NOOP("Compare with Branch…"),
          QT_TR_NOOP("Compare with Revision…"), QT_TR_NOOP("Rollback File…"), QT_TR_NOOP("Show Local History…")}},
        {QT_TR_NOOP("&Git"), QT_TR_NOOP("Changes"),
         {QT_TR_NOOP("Next Change"), QT_TR_NOOP("Previous Change"), QT_TR_NOOP("Rollback Lines at Caret"),
          QT_TR_NOOP("Move Lines to Another Changelist…")}},
        {QT_TR_NOOP("&Tools"), QT_TR_NOOP("AI Completion"),
         {QT_TR_NOOP("Complete Line Locally"), QT_TR_NOOP("Complete Line with Local Model"),
          QT_TR_NOOP("Configure Local Model…"), QT_TR_NOOP("Complete Line with AI")}},
        {QT_TR_NOOP("&Tools"), QT_TR_NOOP("Agents and Assistant"),
         {QT_TR_NOOP("Agents"), QT_TR_NOOP("Next Agent That Needs You"), QT_TR_NOOP("AI Assistant")}},
        {QT_TR_NOOP("&Tools"), QT_TR_NOOP("HTTP Client"),
         {QT_TR_NOOP("Create Request in HTTP Client"), QT_TR_NOOP("Show HTTP Requests History")}},
        {QT_TR_NOOP("&Tools"), QT_TR_NOOP("Python"),
         {QT_TR_NOOP("Execute Selection in Python Console"), QT_TR_NOOP("Show Python Bytecode"),
          QT_TR_NOOP("Sync Python Requirements…")}},
        {QT_TR_NOOP("&Git"), QT_TR_NOOP("GitHub and GitLab"), {QT_TR_NOOP("View Pull Requests"), QT_TR_NOOP("Create Pull Request…")}},
        {QT_TR_NOOP("&Git"), QT_TR_NOOP("Uncommitted Changes"),
         {QT_TR_NOOP("Shelve Changes…"), QT_TR_NOOP("Show Shelf"), QT_TR_NOOP("Stash Changes…"),
          QT_TR_NOOP("Unstash Changes…")}},
    };
    return groups;
}

const QList<MenuGroup>& viewGroups() {
    static const QList<MenuGroup> groups{
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Tool Windows"),
         {QT_TR_NOOP("Project"), QT_TR_NOOP("Find"), QT_TR_NOOP("Run"), QT_TR_NOOP("Debug"), QT_TR_NOOP("Problems"),
          QT_TR_NOOP("Usages"), QT_TR_NOOP("Log"), QT_TR_NOOP("Terminal"), QT_TR_NOOP("Python Console"),
          QT_TR_NOOP("Structure"), QT_TR_NOOP("TODO"), QT_TR_NOOP("Endpoints"), QT_TR_NOOP("Bookmarks"),
          QT_TR_NOOP("Hierarchy"), QT_TR_NOOP("Tests"), QT_TR_NOOP("Python Packages"),
          QT_TR_NOOP("Pull Requests"), QT_TR_NOOP("Notifications")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Window Layout"),
         {QT_TR_NOOP("Hide Tool Panel"), QT_TR_NOOP("Hide All Tool Windows"), QT_TR_NOOP("Jump to Last Tool Window"),
          QT_TR_NOOP("Maximize Tool Window"), QT_TR_NOOP("Open as Editor Tab"), QT_TR_NOOP("Restore Default Layout"),
          QT_TR_NOOP("Next Project Window"), QT_TR_NOOP("Previous Project Window")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Appearance"),
         {QT_TR_NOOP("Toggle Presentation Mode"), QT_TR_NOOP("Toggle Distraction Free Mode"), QT_TR_NOOP("Toggle Zen Mode"),
          QT_TR_NOOP("Toggle Full Screen"), QT_TR_NOOP("Zoom IDE"), QT_TR_NOOP("Quick Switch Scheme…"),
          QT_TR_NOOP("Show Main Menu")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Markdown Preview"), {QT_TR_NOOP("Toggle Markdown Preview")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Active Editor"), {QT_TR_NOOP("Close Active Tab"), QT_TR_NOOP("Compare with Clipboard")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Editor Tabs"),
         {QT_TR_NOOP("Pin Active Tab"), QT_TR_NOOP("Close Other Tabs"), QT_TR_NOOP("Close All but Pinned"),
          QT_TR_NOOP("Reopen Closed Tab")}},
        {QT_TR_NOOP("&View"), QT_TR_NOOP("Developer"), {QT_TR_NOOP("Dump Lookup Element Weights to Log")}},
    };
    return groups;
}

}  // namespace

void MainWindow::organizeMenus() {
    for (const auto* groups : {&fileGroups(), &editGroups(), &navigateGroups(), &codeGroups(), &runGroups(),
                               &gitGroups(), &viewGroups()}) {
        groupMenuItems(menuBar(), *groups);
    }
}

}  // namespace je
