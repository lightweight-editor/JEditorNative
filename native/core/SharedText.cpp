#include "core/SharedText.h"

#include <QJsonObject>
#include <QRegularExpression>

#include <algorithm>

namespace je {

namespace {

constexpr qsizetype kMaxOpText = 1024 * 1024;
// 對方送來的位置與長度要有上限，轉換與套用時相加才不會溢位（共同編輯的文件遠小於此）。
// Cap a peer's positions and lengths so the sums in rebasing and applying cannot overflow int; shared documents
// are far smaller than this.
constexpr int kMaxOpOffset = 64 * 1024 * 1024;

bool validOffset(const QJsonValue& value) {
    const int offset = value.toInt(-1);
    return value.isDouble() && offset >= 0 && offset <= kMaxOpOffset;
}

TextOp inserted(int position, const QString& text) {
    return {TextOp::Kind::Insert, position, text, 0};
}

TextOp deleted(int position, int length) {
    return {TextOp::Kind::Delete, position, {}, length};
}

int span(const TextOp& op) {
    return op.kind == TextOp::Kind::Insert ? static_cast<int>(op.text.size()) : op.length;
}

// a 在 b 之後的樣子；插入落在刪除範圍內時，刪除拆成兩段，不吃掉別人的文字
// a as it looks after b. An insert inside a deleted range splits the delete, so nobody's text is lost.
TextOps rebase(const TextOp& a, const TextOp& b, bool aFirst) {
    const bool aInsert = a.kind == TextOp::Kind::Insert;
    const bool bInsert = b.kind == TextOp::Kind::Insert;
    const int bEnd = b.position + span(b);
    if (aInsert && bInsert) {
        const bool before = a.position < b.position || (a.position == b.position && aFirst);
        return {inserted(before ? a.position : a.position + span(b), a.text)};
    }
    if (aInsert) {
        if (a.position <= b.position) {
            return {a};
        }
        return {inserted(a.position >= bEnd ? a.position - b.length : b.position, a.text)};
    }
    const int aEnd = a.position + a.length;
    if (bInsert) {
        if (b.position <= a.position) {
            return {deleted(a.position + span(b), a.length)};
        }
        if (b.position >= aEnd) {
            return {a};
        }
        return {deleted(a.position, b.position - a.position), deleted(a.position + span(b), aEnd - b.position)};
    }
    // 刪除對刪除：去掉重疊的部分，再依 b 刪掉的量往前移 / Delete against delete: drop the overlap, then shift by what b removed.
    const int overlap = std::max(0, std::min(aEnd, bEnd) - std::max(a.position, b.position));
    const int length = a.length - overlap;
    if (length <= 0) {
        return {};
    }
    const int start = a.position <= b.position ? a.position : std::max(b.position, a.position - b.length);
    return {deleted(start, length)};
}

}  // namespace

bool applyTextOps(QString& text, const TextOps& ops) {
    QString result = text;
    for (const TextOp& op : ops) {
        if (op.position < 0 || op.position > result.size()) {
            return false;
        }
        if (op.kind == TextOp::Kind::Insert) {
            result.insert(op.position, op.text);
        } else if (op.length < 0 || op.length > result.size() - op.position) {
            return false;
        } else {
            result.remove(op.position, op.length);
        }
    }
    text = std::move(result);
    return true;
}

std::pair<TextOps, TextOps> transformTextOps(const TextOps& a, const TextOps& b, bool aFirst) {
    if (a.isEmpty() || b.isEmpty()) {
        return {a, b};
    }
    if (a.size() == 1 && b.size() == 1) {
        return {rebase(a.first(), b.first(), aFirst), rebase(b.first(), a.first(), !aFirst)};
    }
    if (a.size() > 1) {
        const auto [head, bAfterHead] = transformTextOps({a.first()}, b, aFirst);
        const auto [tail, bAfterAll] = transformTextOps(a.mid(1), bAfterHead, aFirst);
        return {head + tail, bAfterAll};
    }
    const auto [aAfterHead, head] = transformTextOps(a, {b.first()}, aFirst);
    const auto [aAfterAll, tail] = transformTextOps(aAfterHead, b.mid(1), aFirst);
    return {aAfterAll, head + tail};
}

QJsonArray textOpsToJson(const TextOps& ops) {
    QJsonArray array;
    for (const TextOp& op : ops) {
        array.append(op.kind == TextOp::Kind::Insert ? QJsonObject{{"i", op.position}, {"t", op.text}}
                                                     : QJsonObject{{"d", op.position}, {"n", op.length}});
    }
    return array;
}

std::optional<TextOps> textOpsFromJson(const QJsonArray& array) {
    TextOps ops;
    for (const auto& value : array) {
        const QJsonObject object = value.toObject();
        if (validOffset(object.value("i")) && object.value("t").isString() && object.value("t").toString().size() <= kMaxOpText) {
            ops.append(inserted(object.value("i").toInt(), object.value("t").toString()));
        } else if (validOffset(object.value("d")) && validOffset(object.value("n"))) {
            ops.append(deleted(object.value("d").toInt(), object.value("n").toInt()));
        } else {
            return {};
        }
    }
    return ops;
}

QString shareInvitation(const ShareInvitation& invitation) {
    return QStringLiteral("jeshare:%1:%2:%3").arg(invitation.host).arg(invitation.port).arg(QString::fromLatin1(invitation.secret.toHex()));
}

std::optional<ShareInvitation> parseShareInvitation(const QString& text) {
    constexpr qsizetype kSecretHex = 64;
    const QString trimmed = text.trimmed();
    const QString prefix = QStringLiteral("jeshare:");
    if (!trimmed.startsWith(prefix, Qt::CaseInsensitive)) {
        return {};
    }
    const qsizetype secretAt = trimmed.lastIndexOf(u':');
    const qsizetype portAt = trimmed.lastIndexOf(u':', secretAt - 1);
    if (portAt < prefix.size()) {
        return {};
    }
    bool ok = false;
    const uint port = trimmed.mid(portAt + 1, secretAt - portAt - 1).toUInt(&ok);
    const QString hex = trimmed.mid(secretAt + 1);
    const QString host = trimmed.mid(prefix.size(), portAt - prefix.size());
    static const QRegularExpression hexPattern(QStringLiteral("^[0-9a-fA-F]+$"));
    static const QRegularExpression hostPattern(QStringLiteral("^[0-9A-Za-z.:\\-]+$"));
    if (!ok || port == 0 || port > 0xFFFF || hex.size() != kSecretHex || !hexPattern.match(hex).hasMatch()
        || !hostPattern.match(host).hasMatch()) {
        return {};
    }
    return ShareInvitation{host, static_cast<quint16>(port), QByteArray::fromHex(hex.toLatin1())};
}

std::optional<TextOps> SharedHostDocument::receive(int site, int base, const TextOps& ops) {
    if (base < 0 || base > revision()) {
        return {};
    }
    TextOps rebased = ops;
    for (qsizetype i = base; i < history_.size(); ++i) {
        rebased = transformTextOps(rebased, history_[i].second, site < history_[i].first).first;
    }
    if (!applyTextOps(text_, rebased)) {
        return {};
    }
    history_.append({site, rebased});
    return rebased;
}

std::optional<SharedClientDocument::Outgoing> SharedClientDocument::localEdit(const TextOps& ops) {
    if (waiting_) {
        buffer_ += ops;
        return {};
    }
    outstanding_ = ops;
    waiting_ = true;
    return Outgoing{revision_, ops};
}

SharedClientDocument::Incoming SharedClientDocument::serverOps(int site, int revision, const TextOps& ops) {
    revision_ = revision;
    if (site == site_) {
        outstanding_ = std::exchange(buffer_, {});
        waiting_ = !outstanding_.isEmpty();
        return {{}, waiting_ ? std::optional<Outgoing>(Outgoing{revision_, outstanding_}) : std::nullopt};
    }
    const bool mineFirst = site_ < site;
    auto [outstanding, afterOutstanding] = transformTextOps(outstanding_, ops, mineFirst);
    auto [buffer, afterBuffer] = transformTextOps(buffer_, afterOutstanding, mineFirst);
    outstanding_ = outstanding;
    buffer_ = buffer;
    return {afterBuffer, std::nullopt};
}

}  // namespace je
