// EditorLsp 的 documentHighlight（同名識別字標示用）/ EditorLsp's documentHighlight, for usage highlighting.

#include "core/LspClient.h"
#include "ui/CodeEditor.h"
#include "ui/EditorLsp.h"

namespace je {

bool EditorLsp::requestDocumentHighlights(int position, std::function<void(const QList<LspRange>&)> handler) {
    if (!ready() || !client_->supports("documentHighlightProvider")) {
        return false;
    }
    client_->request("textDocument/documentHighlight", positionParams(position), this,
                     [handler = std::move(handler)](const QJsonValue& result, const QJsonObject& error) {
                         QList<LspRange> ranges;
                         if (error.isEmpty()) {
                             for (const QJsonValue& value : result.toArray()) {
                                 ranges.append(parseRange(value.toObject().value("range")));
                             }
                         }
                         handler(ranges);
                     });
    return true;
}

}  // namespace je
