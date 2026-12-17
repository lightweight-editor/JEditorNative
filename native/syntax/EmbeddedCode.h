#pragma once

#include <QList>
#include <QString>

namespace je {

struct EmbeddedCode {
    enum class Host { Python, RawPython, Fence };
    static constexpr int kMaxChars = 16 * 1024;

    Host host = Host::Python;
    int start = 0;
    int end = 0;
    QString delimiter;
    QString language;
    QString text;
};

struct EmbeddedEdit {
    QString replacement;
    QString error;
};

struct DecodedString {
    QString text;
    QList<int> offsets;
};

DecodedString decodePythonString(QStringView source);
EmbeddedEdit encodeFragment(const EmbeddedCode& fragment, const QString& text);

}  // namespace je
