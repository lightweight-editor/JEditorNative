#include "core/DebugBridge.h"

namespace je {

QStringList debugBridgeCommand(const QString& python, const QString& host, int port) {
    static const QString script = QStringLiteral(R"py(
import socket, sys, threading

try:
    peer = socket.create_connection((sys.argv[1], int(sys.argv[2])), timeout=10)
except OSError as error:
    sys.exit(f'Cannot connect to debugpy at {sys.argv[1]}:{sys.argv[2]} ({error.strerror or error})')
peer.settimeout(None)


def send():
    while data := sys.stdin.buffer.raw.read(65536):
        peer.sendall(data)
    peer.shutdown(socket.SHUT_WR)


threading.Thread(target=send, daemon=True).start()
try:
    while data := peer.recv(65536):
        sys.stdout.buffer.write(data)
        sys.stdout.buffer.flush()
except OSError:
    pass
)py");
    // -I 讓專案裡的 socket.py 等同名檔案不會取代標準函式庫 / -I keeps a project's own socket.py from replacing the
    // standard library's.
    return {python, QStringLiteral("-I"), QStringLiteral("-S"), QStringLiteral("-c"), script, host, QString::number(port)};
}

}  // namespace je
