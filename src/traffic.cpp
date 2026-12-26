// SPDX-License-Identifier: GPL-2.0-or-later
#include "traffic.h"
#include <QByteArray>
#include <QFile>
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

QByteArray Traffic::count(const QByteArray &data, Count *c)
{
    // pcap: a 24 byte header when a filter starts, then 16 bytes and the part
    // kept of each packet, in this computer's byte order
    qsizetype at = 0;
    const auto word = [&](qsizetype i) { quint32 v; memcpy(&v, data.constData() + at + i, 4); return v; };
    while (data.size() - at >= 16) {
        if (word(0) == 0xa1b2c3d4) {
            if (data.size() - at < 24)
                break;
            at += 24;
            continue;
        }
        const qsizetype all = 16 + qsizetype(word(8));
        if (data.size() - at < all)
            break;
        ++c->packets;
        c->bytes += word(12);
        at += all;
    }
    return data.mid(at);
}

#ifdef Q_OS_WIN
Traffic::Traffic(const QString &base) : m_base(base) {}
Traffic::~Traffic() {}
void Traffic::removePipes() {}
void Traffic::run() {}
#else
Traffic::Traffic(const QString &base) : m_base(base)
{
    for (int i = 0; i < 2; ++i) {
        const QByteArray name = QFile::encodeName(pipe(i));
        ::unlink(name.constData());
        if (::mkfifo(name.constData(), 0600))
            return;
        m_read[i] = ::open(name.constData(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        // held open, or poll would report the end again and again without lemu
        m_hold[i] = ::open(name.constData(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (m_read[i] < 0 || m_hold[i] < 0)
            return;
    }
    // Its own thread: a full pipe would make the guest wait for our windows.
    m_thread = std::thread([this] { run(); });
}

Traffic::~Traffic()
{
    m_stop = true;
    if (m_thread.joinable()) {
        (void)!::write(m_hold[0], "", 1);       // wakes it
        m_thread.join();
    }
    // Without a reader lemu stops writing by itself, and the guest goes on.
    for (int f : {m_read[0], m_read[1], m_hold[0], m_hold[1]})
        if (f >= 0)
            ::close(f);
    removePipes();
}

void Traffic::removePipes()
{
    for (bool o : {false, true})
        ::unlink(QFile::encodeName(pipe(o)).constData());
}

void Traffic::run()
{
    QByteArray rest[2], buffer(65536, 0);
    pollfd p[2] = {{m_read[0], POLLIN, 0}, {m_read[1], POLLIN, 0}};
    while (!m_stop) {
        if (::poll(p, 2, 1000) <= 0)
            continue;
        for (int i = 0; i < 2; ++i) {
            if (!(p[i].revents & POLLIN))
                continue;
            const ssize_t n = ::read(p[i].fd, buffer.data(), size_t(buffer.size()));
            if (n > 0)
                rest[i] = count(rest[i] + buffer.left(n), i ? &out : &in);
        }
    }
}
#endif
