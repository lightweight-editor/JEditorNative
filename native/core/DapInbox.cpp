#include "core/DapInbox.h"

#include <algorithm>
#include <utility>

namespace je {

namespace {

constexpr qsizetype kPendingCharacters = 256 * 1024;
constexpr qsizetype kPendingLines = 4096;
constexpr size_t kPendingOutputs = 2048;
constexpr qsizetype kPieceCharacters = 4096;
constexpr qsizetype kPieceLines = 128;
constexpr qsizetype kBatchCharacters = 8192;
constexpr qsizetype kBatchLines = 256;
constexpr qsizetype kBatchMessages = 64;
static_assert(kPieceCharacters <= kBatchCharacters && kBatchCharacters <= kPendingCharacters);
static_assert(kPieceLines <= kBatchLines && kBatchLines <= kPendingLines);

QJsonObject outputPiece(const QJsonObject& message, const QJsonObject& body, QStringView text) {
    // 不把超長 output 的 JSON 儲存空間保留在每一小段。
    // Do not keep the backing storage of a large output event alive in every piece.
    QJsonObject details{{"output", text.toString()}};
    for (auto it = body.begin(); it != body.end(); ++it) {
        if (it.key() != "output") {
            details.insert(it.key(), it.value());
        }
    }
    return {{"seq", message.value("seq")}, {"type", "event"}, {"event", "output"}, {"body", details}};
}

}  // namespace

bool DapInbox::append(const QJsonObject& message) {
    if (message.value("type") != "event" || message.value("event") != "output") {
        return push({message});
    }
    const auto body = message.value("body").toObject();
    const auto text = body.value("output").toString();
    if (text.isEmpty()) {
        return push({message, 1});
    }
    auto start = std::max<qsizetype>(0, text.size() - kPendingCharacters);
    if (start > 0 && text.at(start).isLowSurrogate()) {
        ++start;
    }
    bool omitted = start > 0;
    bool wake = false;
    while (start < text.size()) {
        qsizetype end = start;
        qsizetype lines = 0;
        while (end < text.size() && end - start < kPieceCharacters && lines < kPieceLines) {
            if (text.at(end++) == u'\n') {
                ++lines;
            }
        }
        if (end < text.size() && text.at(end).isLowSurrogate() && text.at(end - 1).isHighSurrogate()) {
            --end;
        }
        if (start == 0 && end == text.size()) {
            return push({message, end, lines});
        }
        const auto piece = QStringView(text).sliced(start, end - start);
        wake |= push({outputPiece(message, body, piece), piece.size(), lines}, omitted);
        omitted = false;
        start = end;
    }
    return wake;
}

bool DapInbox::push(Packet packet, bool omitted) {
    QMutexLocker lock(&lock_);
    omitted_ |= omitted;
    if (packet.characters > 0) {
        characters_ += packet.characters;
        lines_ += packet.lines;
        while (characters_ > kPendingCharacters || lines_ > kPendingLines || output_.size() >= kPendingOutputs) {
            const auto oldest = output_.front();
            characters_ -= oldest->characters;
            lines_ -= oldest->lines;
            pending_.erase(oldest);
            output_.pop();
            omitted_ = true;
        }
        output_.push(pending_.insert(pending_.end(), std::move(packet)));
    } else {
        pending_.push_back(std::move(packet));
    }
    return !std::exchange(scheduled_, true);
}

bool DapInbox::finish(Exit exit) {
    QMutexLocker lock(&lock_);
    exit_ = std::move(exit);
    return !std::exchange(scheduled_, true);
}

DapInbox::Batch DapInbox::take() {
    QMutexLocker lock(&lock_);
    Batch batch;
    batch.omitted = std::exchange(omitted_, false);
    qsizetype characters = 0;
    qsizetype lines = 0;
    while (!pending_.empty() && batch.messages.size() < kBatchMessages) {
        auto& packet = pending_.front();
        if (characters + packet.characters > kBatchCharacters || lines + packet.lines > kBatchLines) {
            break;
        }
        if (packet.characters > 0) {
            characters += packet.characters;
            lines += packet.lines;
            output_.pop();
        }
        batch.messages.append(std::move(packet.message));
        pending_.pop_front();
    }
    characters_ -= characters;
    lines_ -= lines;
    batch.more = scheduled_ = !pending_.empty();
    if (!batch.more) {
        batch.exit = std::exchange(exit_, std::nullopt);
    }
    return batch;
}

}  // namespace je
