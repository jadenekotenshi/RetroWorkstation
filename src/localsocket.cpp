// SPDX-License-Identifier: GPL-2.0-or-later
#include "localsocket.h"
#ifdef Q_OS_WIN
#include <QDir>
#include <winsock2.h>
#include <afunix.h>

void LocalSocket::connectToServer(const QString &path)
{
    static const bool ready = [] { WSADATA d; return WSAStartup(MAKEWORD(2, 2), &d) == 0; }();
    const QByteArray name = QDir::toNativeSeparators(path).toUtf8();
    sockaddr_un to{};
    if (!ready || name.size() >= int(sizeof to.sun_path))
        return;
    to.sun_family = AF_UNIX;
    memcpy(to.sun_path, name.constData(), size_t(name.size()));
    const SOCKET s = ::socket(AF_UNIX, SOCK_STREAM, 0);
    if (s == INVALID_SOCKET)
        return;
    if (::connect(s, reinterpret_cast<sockaddr *>(&to), sizeof to) != 0 || !setSocketDescriptor(qintptr(s))) {
        ::closesocket(s);
        return;
    }
    emit connected();
}
#endif
