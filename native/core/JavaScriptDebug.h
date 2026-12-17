#pragma once

#include <QStringList>

namespace je {

bool isJavaScriptFile(const QString& path);
bool isChromePageEndpoint(const QString& endpoint);
QStringList javaScriptAdapterCommand();

}  // namespace je
