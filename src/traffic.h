// SPDX-License-Identifier: GPL-2.0-or-later
// Counts a guest's network packets. lemu's filter-dump writes one short record
// for each to a named pipe; nothing of the packets themselves is kept.
#pragma once
#include <QString>
#include <atomic>
#include <thread>

class Traffic {
public:
    struct Count { std::atomic<quint64> packets = 0, bytes = 0; };
    explicit Traffic(const QString &base);    // the pipes are base.in and base.out
    ~Traffic();
    bool ok() const { return m_thread.joinable(); }
    QString pipe(bool out) const { return m_base + (out ? ".out" : ".in"); }
    void removePipes();                       // once lemu has them open
    Count in, out;                            // as the guest sees it

    // Counts the whole records in data and returns what is left of it.
    static QByteArray count(const QByteArray &data, Count *c);
private:
    void run();
    QString m_base;
    int m_read[2] = {-1, -1}, m_hold[2] = {-1, -1};
    std::atomic<bool> m_stop = false;
    std::thread m_thread;
};
