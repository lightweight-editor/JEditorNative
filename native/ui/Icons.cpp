#include "ui/Icons.h"

#include "ui/IconPaths.h"
#include "ui/Theme.h"

#include <QApplication>
#include <QHash>
#include <QIconEngine>
#include <QPainter>
#include <QPixmapCache>

#include <cstring>

namespace je {

namespace {

constexpr qreal kGrid = 24.0;
constexpr qreal kStroke = 1.7;
constexpr qreal kDisabledOpacity = 0.4;
// 檔案圖示上的字：字高與位置以設計格計 / The letters of a file icon: height and place on the design grid.
constexpr int kLetterPixels = 15;
constexpr int kSingleLetterPixels = 18;
constexpr qreal kLetterStretch = 1.0;
constexpr float kFolderFill = 0.22F;

const IconShape& shapeOf(IconId id) {
    static QHash<int, IconShape> shapes;
    auto found = shapes.find(static_cast<int>(id));
    if (found == shapes.end()) {
        found = shapes.insert(static_cast<int>(id), parseIconShape(iconPath(id)));
    }
    return *found;
}

QColor fileColor(const FileGlyph& glyph) {
    return QColor::fromRgb(currentTheme().dark ? glyph.dark : glyph.light);
}

/// 共用的引擎：先畫進快取的點陣圖，捲動專案樹時不必每次重畫路徑。
/// The shared engine: it draws into a cached pixmap, so scrolling a tree does not redraw paths.
class GlyphEngine : public QIconEngine {
public:
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        const qreal ratio = painter->device() != nullptr ? painter->device()->devicePixelRatio() : 1.0;
        painter->drawPixmap(rect, scaledPixmap(rect.size(), mode, state, ratio));
    }

    // 圖示的名稱讓外界分得出是哪一個 / The icon name tells callers which one it is.
    QString iconName() override { return name(); }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        if (size.isEmpty()) {
            return {};
        }
        const QColor ink = color(mode, state);
        const QString cacheKey = QStringLiteral("je-icon/%1/%2x%3@%4/%5/%6")
                                     .arg(name()).arg(size.width()).arg(size.height()).arg(scale)
                                     .arg(ink.rgba(), 0, 16).arg(mode == QIcon::Disabled);
        QPixmap image;
        if (QPixmapCache::find(cacheKey, &image)) {
            return image;
        }
        image = QPixmap(size * scale);
        image.setDevicePixelRatio(scale);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setOpacity(mode == QIcon::Disabled ? kDisabledOpacity : 1.0);
        const qreal side = qMin(size.width(), size.height());
        draw(&painter, QRectF((size.width() - side) / 2, (size.height() - side) / 2, side, side), ink);
        painter.end();
        QPixmapCache::insert(cacheKey, image);
        return image;
    }

protected:
    virtual QString name() const = 0;
    virtual QColor color(QIcon::Mode mode, QIcon::State state) const = 0;
    virtual void draw(QPainter* painter, const QRectF& rect, const QColor& ink) const = 0;
};

class LineIconEngine final : public GlyphEngine {
public:
    LineIconEngine(IconId id, IconTone tone) : id_(id), tone_(tone) {}
    QIconEngine* clone() const override { return new LineIconEngine(id_, tone_); }

protected:
    QString name() const override { return QStringLiteral("line%1").arg(static_cast<int>(id_)); }

    QColor color(QIcon::Mode mode, QIcon::State state) const override {
        const bool plain = tone_ == IconTone::Normal || tone_ == IconTone::Muted;
        return plain && state == QIcon::On && mode != QIcon::Disabled ? toneColor(IconTone::Accent) : toneColor(tone_);
    }

    void draw(QPainter* painter, const QRectF& rect, const QColor& ink) const override { paintIcon(painter, id_, rect, ink); }

private:
    IconId id_;
    IconTone tone_;
};

class FileIconEngine final : public GlyphEngine {
public:
    explicit FileIconEngine(FileKind kind) : kind_(kind) {}
    QIconEngine* clone() const override { return new FileIconEngine(kind_); }

protected:
    QString name() const override { return QStringLiteral("file%1").arg(static_cast<int>(kind_)); }
    QColor color(QIcon::Mode, QIcon::State) const override { return fileColor(fileGlyph(kind_)); }

    void draw(QPainter* painter, const QRectF& rect, const QColor& ink) const override {
        const FileGlyph glyph = fileGlyph(kind_);
        if (glyph.letters == nullptr) {
            paintIcon(painter, glyph.icon, rect, ink);
            return;
        }
        painter->save();
        painter->translate(rect.topLeft());
        painter->scale(rect.width() / kGrid, rect.height() / kGrid);
        QFont font = QApplication::font();
        font.setPixelSize(std::strlen(glyph.letters) > 1 ? kLetterPixels : kSingleLetterPixels);
        font.setWeight(QFont::Bold);
        // 字當成路徑置中，不受字型留白影響 / Letters are centred as a path, unaffected by the font's own spacing.
        QPainterPath letters;
        letters.addText(0, 0, font, QString::fromLatin1(glyph.letters));
        const QRectF bounds = letters.boundingRect();
        const qreal squeeze = qMin(kLetterStretch, (kGrid - 1) / qMax(1.0, bounds.width()));
        painter->translate(kGrid / 2, kGrid / 2);
        painter->scale(squeeze, 1.0);
        painter->translate(-bounds.center());
        painter->fillPath(letters, ink);
        painter->restore();
    }

private:
    FileKind kind_;
};

/// 資料夾：線條加淡淡的底色，在樹裡一眼就能和檔案分開。
/// Folders: a line with a faint fill, told apart from files at a glance in the tree.
class FolderIconEngine final : public GlyphEngine {
public:
    QIconEngine* clone() const override { return new FolderIconEngine; }

protected:
    QString name() const override { return QStringLiteral("folder"); }
    QColor color(QIcon::Mode, QIcon::State) const override { return toneColor(IconTone::Muted); }

    void draw(QPainter* painter, const QRectF& rect, const QColor& ink) const override {
        painter->save();
        painter->translate(rect.topLeft());
        painter->scale(rect.width() / kGrid, rect.height() / kGrid);
        QColor fill = ink;
        fill.setAlphaF(kFolderFill);
        painter->fillPath(shapeOf(IconId::Folder).strokes, fill);
        painter->restore();
        paintIcon(painter, IconId::Folder, rect, ink);
    }
};

}  // namespace

QColor toneColor(IconTone tone) {
    const Theme& theme = currentTheme();
    switch (tone) {
    case IconTone::Muted: return theme.mutedForeground;
    case IconTone::Accent: return theme.link;
    case IconTone::Success: return theme.success;
    case IconTone::Warning: return theme.warning;
    case IconTone::Error: return theme.error;
    case IconTone::Info: return theme.info;
    case IconTone::Normal: break;
    }
    return theme.foreground;
}

void paintIcon(QPainter* painter, IconId id, const QRectF& rect, const QColor& color) {
    const IconShape& shape = shapeOf(id);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->translate(rect.topLeft());
    painter->scale(rect.width() / kGrid, rect.height() / kGrid);
    painter->strokePath(shape.strokes, QPen(color, kStroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->fillPath(shape.fills, color);
    painter->restore();
}

QIcon icon(IconId id, IconTone tone) {
    return QIcon(new LineIconEngine(id, tone));
}

QIcon fileIcon(FileKind kind) {
    static QHash<int, QIcon> icons;
    auto found = icons.find(static_cast<int>(kind));
    if (found == icons.end()) {
        found = icons.insert(static_cast<int>(kind), QIcon(new FileIconEngine(kind)));
    }
    return *found;
}

QIcon fileIcon(const QString& fileName) {
    return fileIcon(fileKind(fileName));
}

QIcon folderIcon() {
    static const QIcon shared(new FolderIconEngine);
    return shared;
}

}  // namespace je
