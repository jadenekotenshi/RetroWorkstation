// SPDX-License-Identifier: GPL-2.0-or-later
// One running VM. The emulator is started on its own, so quitting or crashing
// RetroWorkstation never takes a guest's disks down with it; the next RetroWorkstation finds
// the VM again through run.json in its folder.
#pragma once
#include "engine.h"
#include "traffic.h"
#include "vm.h"
#include <QElapsedTimer>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTcpSocket>
#include <QTimer>
#include <functional>
#include <memory>

struct Medium {
    QString device, label, file;
    bool byId = false;
    QString name, position;     // "CD (SCSI 5)" where there are several, and "SCSI ID 5" if known
    int bus = -1, unit = -1;
    bool scsi = false;
};
bool isFloppy(const Medium &m);
void nameMedia(QList<Medium> *l);         // sorts them too

class Runner : public QObject {
    Q_OBJECT
public:
    enum State { Stopped, Starting, Running, Paused };
    explicit Runner(const QString &dir, QObject *parent = nullptr);
    ~Runner() override;
    State state() const { return m_state; }
    QString dir() const { return m_dir; }
    bool controlled() const { return m_socketName.size() || m_port; }   // speaks QMP
    bool full() const { return m_socketName.size(); }     // lemu: can pause too
    QString screenSocket() const { return m_state == Stopped ? QString() : m_screen; }  // VNC, if it has no window
    QString logFile() const { return m_dir + "/lemu.log"; }
    // Of the running emulator; empty if an older RetroWorkstation started it.
    QStringList startedCommand() const;
    OptionList startedOptions() const;    // can differ from vm.json, eg drives left empty this once

    bool start(const Launch &launch, QString *error);
    bool attach();                        // to a VM an earlier RetroWorkstation started
    void pause();
    void resume();
    void reset();
    void powerButton();
    void powerOff(bool force = false);    // at once, like pulling the plug; force: do not even ask the emulator
    bool askedOff() const { return m_asked; }

    using Reply = std::function<void(const QJsonObject &)>;
    void command(const QString &name, const QJsonObject &args = {}, Reply reply = {});
    void media(std::function<void(QList<Medium>)> done);      // in order, with their names
    void insert(const Medium &m, const QString &file, bool force = false);
    void eject(const Medium &m, bool force = false);
    void sendKeys(const QStringList &keys);   // QEMU's names, pressed together
    void picture(std::function<void(const QString &)> done);  // a file to read at once; empty: it could not
    static QStringList networkNames(const QString &info);     // from "info network": all but the cards
    const Traffic *traffic() const { return m_traffic.get(); }  // null: no network, or it cannot tell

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
    void watch();
    void watchNetwork();
    QString logTail() const;

    QJsonObject record() const;

    QString m_dir, m_socketName, m_screen, m_label = "lemu";
    int m_port = 0;
    State m_state = Stopped;
    qint64 m_pid = 0;
    bool m_ready = false, m_clean = false;
    int m_nextId = 1;
    QLocalSocket m_local;
    QTcpSocket m_tcp;
    QIODevice *m_socket = &m_local;
    QTimer m_retry;
    QElapsedTimer m_since;
    bool m_asked = false;
    QHash<int, Reply> m_replies;
    std::unique_ptr<Traffic> m_traffic;
    QStringList m_filters;
};
