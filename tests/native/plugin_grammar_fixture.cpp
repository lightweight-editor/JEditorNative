#include <QCoreApplication>
#include <QFile>
#include <QThread>

struct TSLanguage;
extern "C" const TSLanguage* tree_sitter_python();

extern "C" Q_DECL_EXPORT const TSLanguage* tree_sitter_worker_fixture() {
    QFile marker(qEnvironmentVariable("JEDITOR_GRAMMAR_MARKER"));
    if (marker.open(QIODevice::WriteOnly | QIODevice::Append)) {
        const bool gui = QThread::currentThread() == QCoreApplication::instance()->thread();
        marker.write(gui ? "gui\n" : "worker\n");
    }
    return tree_sitter_python();
}
