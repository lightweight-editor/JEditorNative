#include "core/ExternalDocs.h"

#include <QDir>
#include <QStringList>
#include <QUrlQuery>

namespace je {

namespace {

// 路徑中 marker 之後的模組名稱，例如 .../stdlib/json/__init__.pyi → json
// The dotted module after marker in a path, e.g. .../stdlib/json/__init__.pyi → json.
QString moduleAfter(const QString& path, const QString& marker) {
    const qsizetype at = path.lastIndexOf(marker, -1, Qt::CaseInsensitive);
    if (at < 0) {
        return {};
    }
    QString rest = path.mid(at + marker.size());
    for (const QString& suffix : {QStringLiteral(".pyi"), QStringLiteral(".py")}) {
        if (rest.endsWith(suffix)) {
            rest.chop(suffix.size());
        }
    }
    if (rest.endsWith(QStringLiteral("/__init__"))) {
        rest.chop(QStringLiteral("/__init__").size());
    }
    return rest.replace(u'/', u'.');
}

}  // namespace

QUrl externalDocumentationUrl(const QString& definitionPath, const QString& name) {
    const QString path = QDir::fromNativeSeparators(definitionPath);
    const QString sitePackages = moduleAfter(path, QStringLiteral("/site-packages/"));
    if (!sitePackages.isEmpty()) {
        // PyPI 的專案名稱通常就是最上層的套件名稱，底線換成連字號
        // A PyPI project is usually named after its top-level package, underscores as hyphens.
        QString project = sitePackages.section(u'.', 0, 0);
        project.replace(u'_', u'-');
        return QUrl(QStringLiteral("https://pypi.org/project/%1/").arg(project));
    }
    QString module = moduleAfter(path, QStringLiteral("/stdlib/"));
    if (module.isEmpty()) {
        module = moduleAfter(path, QStringLiteral("/Lib/"));
    }
    if (module.isEmpty() || module.startsWith(u'_') || module == QStringLiteral("builtins")) {
        return module == QStringLiteral("builtins")
                   ? QUrl(QStringLiteral("https://docs.python.org/3/library/functions.html#%1").arg(name))
                   : QUrl();
    }
    QUrl url(QStringLiteral("https://docs.python.org/3/library/%1.html").arg(module.section(u'.', 0, 0)));
    if (!name.isEmpty() && name != module) {
        url.setFragment(module + u'.' + name);
    }
    return url;
}

QUrl pythonDocsSearchUrl(const QString& word) {
    QUrl url(QStringLiteral("https://docs.python.org/3/search.html"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), word);
    url.setQuery(query);
    return url;
}

}  // namespace je
