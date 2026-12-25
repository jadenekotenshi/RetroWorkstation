// SPDX-License-Identifier: GPL-2.0-or-later
// One running VM. lemu is started on its own, so quitting or crashing
// RetroWorkstation never takes a guest's disks down with it; the next RetroWorkstation finds
// the VM again through run.json in its folder.
#pragma once
#include "vm.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <functional>

struct Medium { QString device, label, file; bool byId = false; };

class Runner : public QObject {
    Q_OBJECT
public:
    enum State { Stopped, Starting, Running, Paused };
    explicit Runner(const QString &dir, QObject *parent = nullptr);
    ~Runner() override;
    State state() const { return m_state; }
    QString dir() const { return m_dir; }
    QString logFile() const { return m_dir + "/lemu.log"; }

    bool start(const Vm &vm, const QString &binary, const QStringList &extraArgs, QString *error);
    bool attach();                        // to a VM an earlier RetroWorkstation started
    void pause();
    void resume();
    void reset();
    void powerButton();
    void powerOff();                      // at once, like pulling the plug

    using Reply = std::function<void(const QJsonObject &)>;
    void command(const QString &name, const QJsonObject &args = {}, Reply reply = {});
    void media(std::function<void(QList<Medium>)> done);
    void insert(const Medium &m, const QString &file, bool force = false);
    void eject(const Medium &m, bool force = false);

signals:
    void changed();
    void failed(const QString &text);     // could not start, or ended by itself with an error
    void mediaLocked(const Medium &m, const QString &file);

private:
    void setState(State s);
    void tryConnect();
    void readLines();
    void onEvent(const QJsonObject &o);
    void ended();
    bool alive() const;
    QString logTail() const;

    QString m_dir, m_socketName;
    State m_state = Stopped;
    qint64 m_pid = 0;
    bool m_ready = false, m_clean = false;
    int m_nextId = 1;
    QLocalSocket m_socket;
    QTimer m_retry;
    QElapsedTimer m_since;
    QHash<int, Reply> m_replies;
};
