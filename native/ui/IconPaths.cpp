#include "ui/IconPaths.h"

#include <QChar>
#include <QLatin1StringView>
#include <QStringList>

#include <array>
#include <cstddef>

namespace je {

namespace {

// 順序和 IconId 相同 / In the order of IconId.
constexpr std::array<const char*, static_cast<std::size_t>(IconId::Count)> kPaths = {
    // Menu, Search, Settings, More
    "M4 7 H20 M4 12 H20 M4 17 H20",
    "O 10.5 10.5 6.5 M15.5 15.5 L20.5 20.5",
    "O 12 12 2.9 M10.4 5.5 L10.7 3.1 L13.3 3.1 L13.6 5.5 L15.5 6.3 L17.4 4.8 L19.2 6.6 L17.7 8.5 L18.5 10.4 L20.9 10.7 L20.9 13.3 "
    "L18.5 13.6 L17.7 15.5 L19.2 17.4 L17.4 19.2 L15.5 17.7 L13.6 18.5 L13.3 20.9 L10.7 20.9 L10.4 18.5 L8.5 17.7 L6.6 19.2 L4.8 17.4 "
    "L6.3 15.5 L5.5 13.6 L3.1 13.3 L3.1 10.7 L5.5 10.4 L6.3 8.5 L4.8 6.6 L6.6 4.8 L8.5 6.3 Z",
    "F O 5.5 12 1.6 O 12 12 1.6 O 18.5 12 1.6",
    // ChevronDown, ChevronRight, Close, Minus, Plus, Maximize, Restore
    "M7 10 L12 15 L17 10",
    "M10 7 L15 12 L10 17",
    "M6.5 6.5 L17.5 17.5 M17.5 6.5 L6.5 17.5",
    "M6 12 H18",
    "M12 5.5 V18.5 M5.5 12 H18.5",
    "M14 4.5 H19.5 V10 M10 19.5 H4.5 V14 M19.5 4.5 L13.5 10.5 M4.5 19.5 L10.5 13.5",
    "M19 10 H14 V5 M5 14 H10 V19 M14 10 L20 4 M10 14 L4 20",
    // Folder, Commit, Structure, Bookmark
    "M3.5 18 V6.5 C3.5 5.7 4.2 5 5 5 H9.3 L11.8 7.5 H19 C19.8 7.5 20.5 8.2 20.5 9 V18 C20.5 18.8 19.8 19.5 19 19.5 H5 C4.2 19.5 3.5 18.8 3.5 18 Z",
    "O 12 12 3.8 M3 12 H8.2 M15.8 12 H21",
    "R 4 4 6 5 1.2 R 14 10 6 5 1.2 R 14 17 6 4 1.2 M7 9 V19 H14 M7 12.5 H14",
    "M6.5 4.5 H17.5 V20 L12 15.8 L6.5 20 Z",
    // Problems, Run, Find, Usages
    "O 12 12 8.5 M12 7.5 V13 F O 12 16.3 1.1",
    "M7 4.8 L19 12 L7 19.2 Z",
    "O 9.5 9.5 5.5 M13.6 13.6 L18 18 M15 5 H21 M17.5 9 H21 M17.5 13 H21",
    "M4 6.5 H13 M4 12 H10 M4 17.5 H9 O 16 14 3.8 M18.8 16.8 L21.5 19.5",
    // Debug, Tests, Terminal, Log, Todo, Coverage
    "R 8 8 8 11.5 4 M9.3 8 C9.3 4.4 14.7 4.4 14.7 8 M8 13.5 H4 M20 13.5 H16 M8.4 10.5 L5 8.5 M15.6 10.5 L19 8.5 M8.6 17 L5.2 19 M15.4 17 L18.8 19 M12 11.5 V19",
    "M9.5 4 H14.5 M10.5 4 V9.5 L5.4 18 C4.8 19.1 5.5 20.3 6.7 20.3 H17.3 C18.5 20.3 19.2 19.1 18.6 18 L13.5 9.5 V4 M7.8 14.5 H16.2",
    "R 3.5 4.5 17 15 2 M7 9 L10.2 12 L7 15 M12.5 15.2 H16.8",
    "M6 3.8 H14.5 L18.5 7.8 V20.2 H6 Z M9 10 H15.5 M9 13.3 H15.5 M9 16.6 H13",
    "M3.8 6.8 L5.4 8.4 L8.3 5.2 M3.8 16.3 L5.4 17.9 L8.3 14.7 M11.5 7 H20.5 M11.5 16.5 H20.5",
    "M12 3.5 L19 6 V11.5 C19 16 16 19 12 20.5 C8 19 5 16 5 11.5 V6 Z M8.8 11.8 L11.2 14.2 L15.4 9.6",
    // Branch, Services, Endpoints, Http
    "O 7 5.5 2.2 O 7 18.5 2.2 O 17 8 2.2 M7 7.7 V16.3 M17 10.2 C17 13.6 13.5 13.4 7 14.6",
    "R 4 4.5 16 6 1.5 R 4 13.5 16 6 1.5 F O 7.5 7.5 1 O 7.5 16.5 1 S M11 7.5 H16.5 M11 16.5 H16.5",
    "O 6 12 2.5 O 18 6 2.5 O 18 18 2.5 M8.3 10.9 L15.7 7.1 M8.3 13.1 L15.7 16.9",
    "O 12 12 8.5 M3.5 12 H20.5 M12 3.5 C7.5 8 7.5 16 12 20.5 M12 3.5 C16.5 8 16.5 16 12 20.5",
    // Bell, Package, Chart, Profiler
    "M6 16.5 V11 C6 7.4 8.6 5 12 5 C15.4 5 18 7.4 18 11 V16.5 L19.5 18 H4.5 Z M10 20.5 C11 21.4 13 21.4 14 20.5",
    "M12 3.5 L19.5 7.5 V16.5 L12 20.5 L4.5 16.5 V7.5 Z M4.5 7.5 L12 11.5 L19.5 7.5 M12 11.5 V20.5 M8.2 5.5 L15.8 9.5",
    "M4 4 V20 H20.5 M8 16 V12 M12 16 V7.5 M16 16 V10",
    "M4.5 17.5 C2.5 11 6.5 5 12 5 C17.5 5 21.5 11 19.5 17.5 M12 15 L15.5 9.5 F O 12 15.5 1.7",
    // PullRequest, Remote, Chip, Braces, Database
    "O 6.5 6 2.2 O 6.5 18 2.2 O 17.5 18 2.2 M6.5 8.2 V15.8 M17.5 15.8 V9.5 C17.5 7.5 16.5 6 14.5 6 H12 M14.3 3.7 L12 6 L14.3 8.3",
    "M7.5 18 C4.8 18 3 16.2 3 13.9 C3 11.7 4.6 10 6.8 9.8 C7.4 7.2 9.5 5.5 12.2 5.5 C15.4 5.5 17.7 7.8 17.9 10.8 C19.8 11 21 12.5 21 14.3 C21 16.4 19.4 18 17.3 18 Z",
    "R 7 7 10 10 1.5 M10 3.5 V7 M14 3.5 V7 M10 17 V20.5 M14 17 V20.5 M3.5 10 H7 M3.5 14 H7 M17 10 H20.5 M17 14 H20.5",
    "M9 4.5 C6.5 4.5 7.8 11 4.5 12 C7.8 13 6.5 19.5 9 19.5 M15 4.5 C17.5 4.5 16.2 11 19.5 12 C16.2 13 17.5 19.5 15 19.5",
    "M5 6.5 C5 3.2 19 3.2 19 6.5 C19 9.8 5 9.8 5 6.5 Z M5 6.5 V17.5 C5 20.8 19 20.8 19 17.5 V6.5 M5 12 C5 15.3 19 15.3 19 12",
    // Sparkle, Learn, Diagram, Hierarchy
    "M11 4 C11.6 9 13.5 10.9 18.5 11.5 C13.5 12.1 11.6 14 11 19 C10.4 14 8.5 12.1 3.5 11.5 C8.5 10.9 10.4 9 11 4 Z M18.5 15.5 V20.5 M16 18 H21",
    "M2.8 9.5 L12 5 L21.2 9.5 L12 14 Z M6.5 11.5 V16.5 C9.5 19.3 14.5 19.3 17.5 16.5 V11.5 M21.2 9.5 V15",
    "R 8 3.5 8 5 1.2 R 3 15.5 7.5 5 1.2 R 13.5 15.5 7.5 5 1.2 M12 8.5 V12 M6.8 15.5 V12 H17.2 V15.5",
    "O 12 5.5 2.2 O 6 18.5 2.2 O 18 18.5 2.2 M12 7.7 V12 M6 16.3 V12 H18 V16.3",
    // Plot, Table, Panel, Agent
    "M4 4 V20 H20.5 M7 15.5 L11 10.5 L14.5 13 L20 6.5",
    "R 3.5 4.5 17 15 1.8 M3.5 9.5 H20.5 M3.5 14.5 H20.5 M9.5 9.5 V19.5",
    "R 3.5 4.5 17 15 2 M3.5 14 H20.5",
    "R 4.5 8.5 15 11 2.5 M12 8.5 V4.5 M10 4.5 H14 M9.2 12.7 V14.8 M14.8 12.7 V14.8 M2.2 12.5 V15.5 M21.8 12.5 V15.5",
    // Stop, Rerun, Refresh, Trash
    "F R 6.5 6.5 11 11 2",
    "M8 6 L16 11 L8 16 Z M4.5 9 C3 14 6.5 20 12 20 C15.5 20 18.5 17.8 19.6 14.8",
    "M19.5 5 V9.5 H15 M4.5 19 V14.5 H9 M18.9 9.3 C16.3 4 8.5 3.6 5.5 9 M5.1 14.7 C7.7 20 15.5 20.4 18.5 15",
    "M4.5 7 H19.5 M9.5 7 V4.5 H14.5 V7 M6.5 7 L7.3 19.5 H16.7 L17.5 7 M10.3 10.5 V16 M13.7 10.5 V16",
    // Edit, Copy, ArrowUp, ArrowDown, ArrowLeft, ArrowRight, Check, Pin
    "M5 19 L6 14.8 L15.8 5 L19 8.2 L9.2 18 Z M13.6 7.2 L16.8 10.4",
    "R 8.5 8.5 11 11.5 1.8 M15.5 8.5 V5.8 C15.5 5 14.8 4.3 14 4.3 H6 C5.2 4.3 4.5 5 4.5 5.8 V14 C4.5 14.8 5.2 15.5 6 15.5 H8.5",
    "M12 19 V5.5 M6.5 11 L12 5.5 L17.5 11",
    "M12 5 V18.5 M6.5 13 L12 18.5 L17.5 13",
    "M19 12 H5.5 M11 6.5 L5.5 12 L11 17.5",
    "M5 12 H18.5 M13 6.5 L18.5 12 L13 17.5",
    "M5 12.5 L10 17.5 L19 7",
    "M9 4 H15 M10 4 L9.3 10.5 L6.5 13.5 H17.5 L14.7 10.5 L14 4 M12 13.5 V20",
    // Eye, Filter, MatchCase, WholeWord, Regex, InSelection, Replace
    "M2.8 12 C6.5 5 17.5 5 21.2 12 C17.5 19 6.5 19 2.8 12 Z O 12 12 2.8",
    "M4 5.5 H20 L14 12.8 V19 L10 17 V12.8 Z",
    "M3 18 L7.5 6 L12 18 M4.5 14.2 H10.5 M21 11 V18 O 17.6 14.6 3.4",
    "M4 6 V18 M20 6 V18 O 9.6 13.2 2.6 M12.2 10.6 V15.8 M14.6 7.5 V15.8 M4 20.5 H20",
    "F R 4.5 15 4 4 1 S M15 5 V14 M11.1 7.3 L18.9 11.8 M18.9 7.3 L11.1 11.8",
    "M4 5.5 H20 M4 18.5 H20 F R 4 9 11 6 1.2",
    "M4.5 9.5 C5 6.5 7 5 10 5 H18.5 M15.5 2.2 L18.5 5 L15.5 8 M19.5 14.5 C19 17.5 17 19 14 19 H5.5 M8.5 16 L5.5 19 L8.5 21.8",
    // Locate, CollapseAll, File, NewFile, Open, Clone, Download
    "O 12 12 6.5 M12 2.8 V7.5 M12 16.5 V21.2 M2.8 12 H7.5 M16.5 12 H21.2",
    "M7 4 L12 9 L17 4 M7 20 L12 15 L17 20",
    "M6 3.8 H13.8 L18.5 8.5 V20.2 H6 Z M13.8 3.8 V8.5 H18.5",
    "M11 20.2 H6 V3.8 H13.8 L18.5 8.5 V11.5 M13.8 3.8 V8.5 H18.5 M17 14.5 V21 M13.8 17.8 H20.2",
    "M4 18.5 V6.5 C4 5.7 4.7 5 5.5 5 H9.3 L11.5 7.2 H17 C17.8 7.2 18.5 7.9 18.5 8.7 V10.5 M4 18.5 L6.8 11.7 C7 11 7.6 10.5 8.3 10.5 H21.5 L18.8 18 C18.6 18.6 18 19 17.4 19 H4.5 Z",
    "O 7 6 2.3 O 7 18 2.3 O 17 6 2.3 M7 8.3 V15.7 M17 8.3 C17 12.5 13 12 7 13.5",
    "M12 4 V15 M7 10.5 L12 15.5 L17 10.5 M5 19.5 H19",
    // Split, Palette, Keyboard, Plug, Undo, External
    "R 3.5 4.5 17 15 2 M12 4.5 V19.5",
    "M12 3.5 C7 3.5 3.5 7.2 3.5 12 C3.5 16.8 7 20.5 11.5 20.5 C14.5 20.5 13 17.5 14 16.3 C15.2 14.9 20.5 16.8 20.5 11.5 C20.5 7 16.8 3.5 12 3.5 Z F O 8 11 1.3 O 11.5 7.5 1.3 O 16 9 1.3",
    "R 2.8 6 18.4 12 2 M6.5 10 H7 M10 10 H10.5 M13.5 10 H14 M17 10 H17.5 M8 14.3 H16",
    "M9 3.5 V8 M15 3.5 V8 M6.5 8 H17.5 V11.5 C17.5 14.6 15.1 17 12 17 C8.9 17 6.5 14.6 6.5 11.5 Z M12 17 V21",
    "M8.5 4.5 L4 9 L8.5 13.5 M4 9 H14 C17.5 9 20 11.4 20 14.3 C20 17.2 17.5 19.5 14 19.5 H9",
    "M13.5 4.5 H19.5 V10.5 M19.5 4.5 L11 13 M17.5 14 V18.5 H5.5 V6.5 H10",
    // ExpandAll, Save, Resume, Pause, StepOver, StepInto, StepOut
    "M7 9 L12 4 L17 9 M7 15 L12 20 L17 15",
    "M4.5 4.5 H15.8 L19.5 8.2 V19.5 H4.5 Z M8 4.5 V9 H14.5 V4.5 M7.5 19.5 V13.5 H16.5 V19.5",
    "M6 5 V19 M10.5 5.5 L19 12 L10.5 18.5 Z",
    "M8.5 5.5 V18.5 M15.5 5.5 V18.5",
    "M4 13 C4.5 7.5 15.5 6 18.6 12 M19.6 7.2 L18.8 12.4 L13.8 11.4 F O 12 18 1.8",
    "M12 3.5 V13 M7.5 9 L12 13.5 L16.5 9 F O 12 18.5 1.8",
    "M12 13.5 V4 M7.5 8.5 L12 4 L16.5 8.5 F O 12 18.5 1.8",
    // Spaces
    "M4.5 9.5 V15.5 H19.5 V9.5",
    // Info, Warning, Error, Success, Clock
    "O 12 12 8.5 M12 11 V16.5 F O 12 7.6 1.1",
    "M12 4 L21 19.5 H3 Z M12 10 V14.5 F O 12 17 1",
    "O 12 12 8.5 M9 9 L15 15 M15 9 L9 15",
    "O 12 12 8.5 M8 12.3 L11 15.2 L16.2 9.3",
    "O 12 12 8.5 M12 7 V12 L15.4 14",
};

/// 逐一讀出描述裡的命令與數字 / Reads the commands and numbers of a description one by one.
class ShapeReader {
public:
    explicit ShapeReader(const char* text) : tokens_(split(QLatin1StringView(text))) {}

    IconShape read() {
        while (next_ < tokens_.size()) {
            apply(tokens_[next_++].front().toLatin1());
        }
        return shape_;
    }

private:
    // 命令和數字之間不一定有空白：M4 7 和 M 4 7 都接受 / A command need not be separated: M4 7 and M 4 7 both work.
    static QStringList split(QLatin1StringView text) {
        QString spaced;
        for (const QChar c : text.toString()) {
            spaced += c.isLetter() ? QStringLiteral(" %1 ").arg(c) : QString(c);
        }
        return spaced.split(u' ', Qt::SkipEmptyParts);
    }

    qreal number() { return next_ < tokens_.size() ? tokens_[next_++].toDouble() : 0.0; }

    QPointF point() {
        const qreal x = number();
        return {x, number()};
    }

    QPainterPath& path() { return filled_ ? shape_.fills : shape_.strokes; }

    void apply(char command) {
        switch (command) {
        case 'M': path().moveTo(point()); break;
        case 'L': path().lineTo(point()); break;
        case 'H': path().lineTo(number(), path().currentPosition().y()); break;
        case 'V': path().lineTo(path().currentPosition().x(), number()); break;
        case 'Z': path().closeSubpath(); break;
        case 'F': filled_ = true; break;
        case 'S': filled_ = false; break;
        case 'C': {
            const QPointF first = point();
            const QPointF second = point();
            path().cubicTo(first, second, point());
            break;
        }
        case 'O': {
            const QPointF centre = point();
            const qreal radius = number();
            path().addEllipse(centre, radius, radius);
            break;
        }
        case 'R': {
            const QPointF corner = point();
            const QPointF size = point();
            const qreal radius = number();
            path().addRoundedRect(QRectF(corner, QSizeF(size.x(), size.y())), radius, radius);
            break;
        }
        default: Q_ASSERT_X(false, "ShapeReader", "unknown icon command"); break;
        }
    }

    QStringList tokens_;
    qsizetype next_ = 0;
    bool filled_ = false;
    IconShape shape_;
};

}  // namespace

IconShape parseIconShape(const char* text) {
    return ShapeReader(text).read();
}

const char* iconPath(IconId id) {
    return kPaths[static_cast<std::size_t>(id)];
}

FileGlyph fileGlyph(FileKind kind) {
    switch (kind) {
    case FileKind::Python: return {IconId::File, "Py", 0x6cb2ff, 0x1f6fd0};
    case FileKind::PythonTest: return {IconId::File, "Py", 0x7bd88f, 0x1a7f37};
    case FileKind::Notebook: return {IconId::File, "Nb", 0xffa657, 0xb35900};
    case FileKind::JavaScript: return {IconId::File, "JS", 0xf2c55c, 0x8a6100};
    case FileKind::TypeScript: return {IconId::File, "TS", 0x6cb2ff, 0x1f6fd0};
    case FileKind::Html: return {IconId::File, "<>", 0xff9466, 0xb8430a};
    case FileKind::Css: return {IconId::File, "#", 0xb99cff, 0x6f42c1};
    case FileKind::Json: return {IconId::Braces, nullptr, 0xf2c55c, 0x8a6100};
    case FileKind::Config: return {IconId::Settings, nullptr, 0x98abc1, 0x57606a};
    case FileKind::Markdown: return {IconId::File, "M", 0x6cb2ff, 0x1f6fd0};
    case FileKind::Shell: return {IconId::Terminal, nullptr, 0x7bd88f, 0x1a7f37};
    case FileKind::Image: return {IconId::Eye, nullptr, 0xb99cff, 0x6f42c1};
    case FileKind::Media: return {IconId::Run, nullptr, 0xb99cff, 0x6f42c1};
    case FileKind::Archive: return {IconId::Package, nullptr, 0xd9a066, 0x8a5a1c};
    case FileKind::Database: return {IconId::Database, nullptr, 0x6cb2ff, 0x1f6fd0};
    case FileKind::Table: return {IconId::Table, nullptr, 0x7bd88f, 0x1a7f37};
    case FileKind::C: return {IconId::File, "C", 0x6cb2ff, 0x1f6fd0};
    case FileKind::Cpp: return {IconId::File, "C+", 0x6cb2ff, 0x1f6fd0};
    case FileKind::CSharp: return {IconId::File, "C#", 0xb99cff, 0x6f42c1};
    case FileKind::Java: return {IconId::File, "Ja", 0xff9466, 0xb8430a};
    case FileKind::Go: return {IconId::File, "Go", 0x5cd3e6, 0x0b7285};
    case FileKind::Rust: return {IconId::File, "Rs", 0xe0956b, 0x9a4a1c};
    case FileKind::Docker: return {IconId::Services, nullptr, 0x6cb2ff, 0x1f6fd0};
    case FileKind::Git: return {IconId::Branch, nullptr, 0xff9466, 0xb8430a};
    case FileKind::Lock: return {IconId::File, "=", 0x98abc1, 0x57606a};
    case FileKind::Text: return {IconId::Log, nullptr, 0x98abc1, 0x57606a};
    case FileKind::Generic: break;
    }
    return {IconId::File, nullptr, 0x98abc1, 0x57606a};
}

}  // namespace je
