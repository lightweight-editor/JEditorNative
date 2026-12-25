#pragma once

#include "core/FileKinds.h"

#include <QIcon>

class QColor;

namespace je {

/// 介面圖示的唯一來源：線條以 24×24 的設計格描述、執行時才畫，所以跟著主題與縮放變化，也不必帶圖檔。
/// The one source of interface icons. Lines are described on a 24×24 design grid and drawn at run time, so
/// they follow the theme and the scale, and no image files are shipped.
enum class IconId {
    // 主視窗 / The main window
    Menu, Search, Settings, More, ChevronDown, ChevronRight, Close, Minus, Plus, Maximize, Restore,
    // 工具視窗 / Tool windows
    Folder, Commit, Structure, Bookmark, Problems, Run, Find, Usages, Debug, Tests, Terminal, Log, Todo, Coverage,
    Branch, Services, Endpoints, Http, Bell, Package, Chart, Profiler, PullRequest, Remote, Chip, Braces, Database,
    Sparkle, Learn, Diagram, Hierarchy, Plot, Table, Panel, Agent,
    // 動作 / Actions
    Stop, Rerun, Refresh, Trash, Edit, Copy, ArrowUp, ArrowDown, ArrowLeft, ArrowRight, Check, Pin, Eye, Filter,
    MatchCase, WholeWord, Regex, InSelection, Replace, Locate, CollapseAll, File, NewFile, Open, Clone, Download,
    Split, Palette, Keyboard, Plug, Undo, External, ExpandAll, Save, Resume, Pause, StepOver, StepInto, StepOut,
    Spaces,
    // 狀態 / States
    Info, Warning, Error, Success, Clock,
    Count
};

/// 圖示的顏色；每次繪製才向目前的主題查，換主題不必重建圖示。
/// The colour of an icon, looked up in the current theme on every paint, so a theme change needs no new icons.
enum class IconTone { Normal, Muted, Accent, Success, Warning, Error, Info };

/// 一般圖示：勾選時用強調色，停用時變淡 / An ordinary icon: accented while checked, faded while disabled.
QIcon icon(IconId id, IconTone tone = IconTone::Normal);

/// 檔案種類的圖示，同一種類共用一份 / The icon of a file kind; each kind is shared.
QIcon fileIcon(FileKind kind);
QIcon fileIcon(const QString& fileName);
QIcon folderIcon();

/// 直接畫在指定的位置，給自訂繪製的元件用 / Draw straight into a rectangle, for widgets that paint themselves.
void paintIcon(QPainter* painter, IconId id, const QRectF& rect, const QColor& color);

/// 色調在目前主題裡的顏色 / The colour of a tone in the current theme.
QColor toneColor(IconTone tone);

}  // namespace je
