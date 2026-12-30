// SPDX-License-Identifier: GPL-2.0-or-later
// A connection to a Unix socket. On Windows a QLocalSocket is a named pipe, to which
// lemu lets one program connect once, so there the same sockets Windows has are used.
#pragma once
#include <QtGlobal>
#ifdef Q_OS_WIN
#include <QTcpSocket>
class LocalSocket : public QTcpSocket {
    Q_OBJECT
public:
    using QTcpSocket::QTcpSocket;
    void connectToServer(const QString &path);
};
#else
#include <QLocalSocket>
using LocalSocket = QLocalSocket;
#endif
