#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>

#include <optional>
#include <utility>

namespace je {

/// 共同編輯的一個操作：在 position 插入 text，或刪除 length 個字元。位置都是 UTF-16。
/// One shared-editing operation: insert text at position, or delete length characters. Positions are UTF-16.
struct TextOp {
    enum class Kind { Insert, Delete };
    Kind kind = Kind::Insert;
    int position = 0;
    QString text;
    int length = 0;

    friend bool operator==(const TextOp&, const TextOp&) = default;
};

using TextOps = QList<TextOp>;

/// 依序套用；任何一步超出範圍就整批不套用並回傳 false / Apply in order; on any out-of-range step nothing is applied.
bool applyTextOps(QString& text, const TextOps& ops);

/// 把同一個起點的兩串操作互相轉換：回傳 (A 在 B 之後的版本, B 在 A 之後的版本)。aFirst 決定同位置插入的先後。
/// Transform two operation lists made from the same state: returns (A rebased after B, B rebased after A).
/// aFirst breaks ties between inserts at the same position.
std::pair<TextOps, TextOps> transformTextOps(const TextOps& a, const TextOps& b, bool aFirst);

QJsonArray textOpsToJson(const TextOps& ops);
/// 格式不對就回傳空值 / Nothing when the JSON is malformed.
std::optional<TextOps> textOpsFromJson(const QJsonArray& array);

/// 邀請碼：jeshare:<主機>:<連接埠>:<64 個十六進位字元的密鑰>。主機可以是 IPv6，所以從右邊拆。
/// An invitation: jeshare:<host>:<port>:<64 hex characters of secret>. The host may be IPv6, so it is split from the right.
struct ShareInvitation {
    QString host;
    quint16 port = 0;
    QByteArray secret;
};
QString shareInvitation(const ShareInvitation& invitation);
std::optional<ShareInvitation> parseShareInvitation(const QString& text);

/// 主持人的文件：依序套用各參與者的操作，回傳轉換後要廣播的版本。
/// The host's document: applies each participant's operations in order and returns the transformed version to broadcast.
class SharedHostDocument {
public:
    explicit SharedHostDocument(QString text = {}) : text_(std::move(text)) {}
    const QString& text() const { return text_; }
    int revision() const { return static_cast<int>(history_.size()); }
    /// base 是對方送出時看到的版本；無法套用時回傳空值 / base is the revision the sender saw; nothing when it cannot apply.
    std::optional<TextOps> receive(int site, int base, const TextOps& ops);

private:
    QString text_;
    QList<std::pair<int, TextOps>> history_;
};

/// 參與者這邊：同時只送出一批未確認的操作，其餘排隊；收到別人的操作時轉換後套用到本地。
/// A participant: one unacknowledged batch in flight and the rest queued; others' operations are transformed
/// before being applied locally.
class SharedClientDocument {
public:
    struct Outgoing {
        int base = 0;
        TextOps ops;
    };

    SharedClientDocument(int site, int revision) : site_(site), revision_(revision) {}
    int revision() const { return revision_; }
    bool idle() const { return !waiting_ && buffer_.isEmpty(); }
    /// 本地已經套用的編輯；回傳現在要送出的批次 / A local edit already applied; returns the batch to send now, if any.
    std::optional<Outgoing> localEdit(const TextOps& ops);
    /// 主持人廣播的操作；回傳要套用到本地的版本，或（自己的確認）下一批要送的操作。
    /// An operation the host broadcast. Returns the version to apply locally, or for an acknowledgement the next batch to send.
    struct Incoming {
        TextOps apply;
        std::optional<Outgoing> send;
    };
    Incoming serverOps(int site, int revision, const TextOps& ops);

private:
    int site_;
    int revision_;
    TextOps outstanding_;
    TextOps buffer_;
    /// 未確認的批次在轉換後可能變空（例如兩人刪同一處），所以另外記「等確認中」
    /// An unacknowledged batch can transform to nothing, such as two people deleting the same text, so the
    /// wait for an acknowledgement is tracked on its own.
    bool waiting_ = false;
};

}  // namespace je
