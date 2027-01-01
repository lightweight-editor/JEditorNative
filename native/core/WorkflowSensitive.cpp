#include "core/WorkflowSensitive.h"

#include <QRegularExpression>

namespace je {

bool workflowSensitive(const QString& text) {
    static const QRegularExpression credential(QStringLiteral(
        R"j(-----BEGIN [A-Z0-9 ]*PRIVATE KEY-----|\bbearer\h+[-a-z0-9._~+/=]{8,})j"
        R"j(|[a-z][a-z\d+.\-]{1,15}://[^\s/:@]+:[^\s/@]+@)j"
        R"j(|\b(?:sk-(?:proj-)?[a-z0-9_\-]{16,}|gh[pousr]_[a-z0-9]{20,}|github_pat_\w{20,}|AKIA[A-Z0-9]{16})\b)j"
        R"j(|\beyJ[\w-]{8,}\.[\w-]{8,}\.[\w-]{8,})j"
        R"j(|(?:\b|_)(?:api[-_ ]?key|password|passwd|secret|(?:access[-_ ]?|auth[-_ ]?|refresh[-_ ]?)?token|authorization|client[-_ ]?secret))j"
        R"j(["']?\h*[:=]\h*["']?(?!\$\{\{)[^\s"'{\[\]}#,]+)j"
        R"j(|--(?:password|api-key|token|secret)\h+\S+)j"), QRegularExpression::CaseInsensitiveOption);
    return text.contains(credential);
}

}  // namespace je
