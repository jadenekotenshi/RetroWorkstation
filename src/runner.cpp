// SPDX-License-Identifier: GPL-2.0-or-later
#include "runner.h"
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QTemporaryFile>
#include <QUuid>
#include <algorithm>
#include <tuple>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <cerrno>
#include <signal.h>
#endif

#ifndef Q_OS_WIN
static QString ps(qint64 pid, const QString &what)
{
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    env.insert("TZ", "UTC");
    p.setProcessEnvironment(env);
    p.start("ps", {"-ww", "-o", what, "-p", QString::number(pid)});
    p.waitForFinished(2000);
    return QString::fromUtf8(p.readAllStandardOutput()).simplified();
}
#endif

// When a process started: tells it from a later one with the same number.
static QString startedAt(qint64 pid)
{
#ifdef Q_OS_WIN
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, DWORD(pid));
    FILETIME made{}, x;
    if (h) {
        GetProcessTimes(h, &made, &x, &x, &x);
        CloseHandle(h);
    }
    return QString::number((quint64(made.dwHighDateTime) << 32) | made.dwLowDateTime);
#else
    return ps(pid, "lstart=");
#endif
}

Runner::Runner(const QString &dir, QObject *parent) : QObject(parent), m_dir(dir)
{
    connect(&m_retry, &QTimer::timeout, this, &Runner::tryConnect);
    connect(&m_local, &LocalSocket::readyRead, this, &Runner::readLines);
    connect(&m_tcp, &QTcpSocket::readyRead, this, &Runner::readLines);
    const auto gone = [this] {
        // it shuts the socket a moment before it is gone and its disks are free
        m_ready = false;
        watch();
    };
    connect(&m_local, &LocalSocket::disconnected, this, gone);
    connect(&m_tcp, &QTcpSocket::disconnected, this, gone);
}

Runner::~Runner()
{
    blockSignals(true);
    for (const QString &f : std::as_const(m_filters))
        command("object-del", {{"id", f}});
    if (m_ready && !m_filters.isEmpty()) {
        m_socket->waitForBytesWritten(200);
        if (m_state == Running)
            m_socket->waitForReadyRead(200);    // before the pipes go
    }
    m_local.disconnect(this);       // the VM goes on without us
    m_tcp.disconnect(this);
}

void Runner::watch() { m_retry.start(m_port ? 300 : 100); }

void Runner::setState(State s)
{
    if (m_state == s)
        return;
    m_state = s;
    emit changed();
}

bool Runner::alive() const
{
    if (m_pid <= 0)
        return false;
#ifdef Q_OS_WIN
    HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, DWORD(m_pid));
    if (!h)
        return false;
    const bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    CloseHandle(h);
    return running;
#else
    return ::kill(pid_t(m_pid), 0) == 0 || errno == EPERM;
#endif
}

bool Runner::start(const Launch &launch, QString *error)
{
    if (m_state != Stopped) {
        *error = tr("It is already running.");
        return false;
    }
    QStringList args = launch.args;
    m_socketName.clear();
    m_screen.clear();
    m_port = launch.qmpPort;
    m_label = launch.label;
    if (launch.qmpSocket) {
        // Unix socket names are limited to about 100 bytes, so not in the VM's folder
        const QString id = "rws-" + QUuid::createUuid().toString(QUuid::Id128).left(12);
        m_socketName = QDir::tempPath() + '/' + id;
        args << "-qmp" << "unix:" + m_socketName + ",server=on,wait=off";
        if (launch.screen) {
            m_screen = m_socketName + ".vnc";
            args << "-vnc" << "unix:" + m_screen + ",lock-key-sync=off";
        }
    }
    QFile::remove(logFile());
    QProcess p;
    p.setProgram(launch.program);
    p.setArguments(args);
    p.setWorkingDirectory(m_dir);
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(logFile(), QIODevice::Append);
    p.setStandardErrorFile(logFile(), QIODevice::Append);
    QProcessEnvironment env = emulatorEnvironment(launch.program);
    for (auto i = launch.environment.begin(); i != launch.environment.end(); ++i)
        env.insert(i.key(), i.value());
    p.setProcessEnvironment(env);
    if (!p.startDetached(&m_pid)) {
        *error = tr("Cannot start %1: %2").arg(launch.program, p.errorString());
        return false;
    }
    QJsonObject o{{"pid", m_pid}, {"socket", m_socketName}, {"port", m_port}, {"label", m_label}, {"screen", m_screen}};
    o["command"] = QJsonArray::fromStringList(QStringList(launch.program) + args);
    o["options"] = launch.options.toJson();
    o["started"] = startedAt(m_pid);
    QFile run(m_dir + "/run.json");
    if (run.open(QIODevice::WriteOnly))
        run.write(QJsonDocument(o).toJson());
    m_clean = false;
    m_asked = false;
    m_since.start();
    setState(Starting);
    watch();
    return true;
}

QJsonObject Runner::record() const
{
    QFile run(m_dir + "/run.json");
    return m_state != Stopped && run.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(run.readAll()).object() : QJsonObject();
}

QStringList Runner::startedCommand() const
{
    QStringList l;
    for (const QJsonValue &v : record()["command"].toArray())
        l << v.toString();
    return l;
}

OptionList Runner::startedOptions() const { return OptionList::fromJson(record()["options"].toArray()); }

bool Runner::attach()
{
    QFile run(m_dir + "/run.json");
    if (m_state != Stopped || !run.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject o = QJsonDocument::fromJson(run.readAll()).object();
    m_pid = o["pid"].toInteger();
    m_socketName = o["socket"].toString();
    m_screen = o["screen"].toString();
    m_port = o["port"].toInt();
    m_label = o["label"].toString("lemu");
    // The process number may have been given to another program since: the start time
    // tells, or the socket's name. A VM that refuses a connection can still be running,
    // busy with another program, and its disks must not be opened twice.
    bool ours = alive();
    if (ours && (o["started"].toString().isEmpty() || startedAt(m_pid) != o["started"].toString())) {
        ours = false;
        if (!m_socketName.isEmpty()) {
#ifndef Q_OS_WIN
            ours = ps(m_pid, "command=").contains(m_socketName);
#endif
            if (!ours) {
                LocalSocket probe;
                probe.connectToServer(m_socketName);
                ours = probe.waitForConnected(500);
                probe.abort();
            }
        }
    }
    if (!ours) {
        run.close();
        run.remove();
        m_pid = 0;
        return false;
    }
    m_clean = false;
    m_asked = false;
    m_since.start();
    setState(Starting);
    watch();
    return true;
}

void Runner::tryConnect()
{
    if (!alive()) {
        ended();
        return;
    }
    if (m_port) {
        if (m_tcp.state() == QAbstractSocket::UnconnectedState) {
            m_socket = &m_tcp;
            m_tcp.connectToHost("127.0.0.1", quint16(m_port));
        }
        if (m_tcp.state() == QAbstractSocket::ConnectedState)
            m_retry.stop();
    } else if (!m_socketName.isEmpty()) {
        if (m_local.state() == LocalSocket::UnconnectedState) {
            m_socket = &m_local;
            m_local.connectToServer(m_socketName);
        }
        if (m_local.state() == LocalSocket::ConnectedState)
            m_retry.stop();
    } else if (m_state == Starting && m_since.elapsed() > 1500)
        setState(Running);                      // nothing to ask: a config it dislikes ends it sooner
}

void Runner::ended()
{
    m_retry.stop();
    m_local.abort();
    m_tcp.abort();
    m_retry.stop();                             // abort() may have started it again
    m_pid = 0;
    m_ready = false;
    m_replies.clear();
    m_filters.clear();
    m_traffic.reset();
    QFile::remove(m_dir + "/run.json");
    if (!m_socketName.isEmpty())
        QFile::remove(m_socketName);
    if (!m_screen.isEmpty())
        QFile::remove(m_screen);
    // Only lemu says goodbye; the others may simply have had their window closed.
    const bool early = m_state == Starting || (m_socketName.isEmpty() && m_since.elapsed() < 5000);
    const bool clean = m_clean || (m_socketName.isEmpty() && !early && !logTail().contains("Emulator Failure"));
    setState(Stopped);
    if (!clean)
        emit failed(early ? tr("%1 could not start this VM.\n\n%2").arg(m_label, logTail())
                          : tr("%1 ended unexpectedly.\n\n%2").arg(m_label, logTail()));
}

QString Runner::logTail() const
{
    QFile f(logFile());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    if (f.size() > 3000)
        f.seek(f.size() - 3000);
    return QString::fromUtf8(f.readAll()).trimmed();
}

void Runner::readLines()
{
    while (m_socket->canReadLine()) {
        const QJsonObject o = QJsonDocument::fromJson(m_socket->readLine()).object();
        if (o.contains("QMP")) {
            m_ready = true;
            command("qmp_capabilities");
            watchNetwork();
            command("query-status", {}, [this](const QJsonObject &r) {
                const QString s = r["return"].toObject()["status"].toString();
                setState(s == "running" || (m_port && s == "prelaunch") ? Running : Paused);
            });
        } else if (o.contains("event"))
            onEvent(o);
        else if (o.contains("id")) {
            const Reply r = m_replies.take(o["id"].toInt());
            if (r)
                r(o);
        }
    }
}

void Runner::onEvent(const QJsonObject &o)
{
    const QString e = o["event"].toString();
    if (e == "STOP")
        setState(Paused);
    else if (e == "RESUME")
        setState(Running);
    else if (e == "SHUTDOWN")
        m_clean = true;
    else if (e == "DEVICE_TRAY_MOVED")          // the guest may have ejected it
        emit changed();
}

// Has lemu report every packet to and from the network. Not on Windows, which
// has no such pipes, and not in the other emulators.
void Runner::watchNetwork()
{
    m_filters.clear();
    m_traffic.reset();
#ifndef Q_OS_WIN
    if (m_socketName.isEmpty())
        return;
    command("human-monitor-command", {{"command-line", "info network"}}, [this](const QJsonObject &r) {
        const QStringList nets = networkNames(r["return"].toString());
        if (nets.isEmpty())
            return;
        auto t = std::make_unique<Traffic>(m_socketName);
        if (!t->ok())
            return;
        m_traffic = std::move(t);
        for (int i = 0; i < nets.size(); ++i)
            for (bool out : {false, true}) {
                const QString id = QString("rws-net%1-%2").arg(i).arg(out ? "out" : "in");
                command("object-del", {{"id", id}});        // left by one that crashed
                // "tx" is what the network sends: the guest gets it
                const bool last = out && i == nets.size() - 1;
                command("object-add", {{"qom-type", "filter-dump"}, {"id", id}, {"netdev", nets[i]}, {"queue", out ? "rx" : "tx"},
                                       {"file", m_traffic->pipe(out)}, {"maxlen", 1}}, [this, id, last](const QJsonObject &a) {
                    if (!a.contains("error"))
                        m_filters << id;
                    if (!last || !m_traffic)
                        return;
                    m_traffic->removePipes();
                    if (m_filters.isEmpty())
                        m_traffic.reset();
                    emit changed();
                });
            }
    });
#endif
}

QStringList Runner::networkNames(const QString &info)
{
    static const QRegularExpression line("([^\\s\\\\:]+): index=\\d+,type=([\\w-]+)");
    QStringList out;
    for (auto i = line.globalMatch(info); i.hasNext();) {
        const auto m = i.next();
        if (m.captured(2) != "nic" && m.captured(2) != "hubport")
            out << m.captured(1);
    }
    return out;
}

void Runner::sendKeys(const QStringList &keys)
{
    const auto events = [keys](bool down) {
        QJsonArray l;
        for (const QString &k : keys) {
            const QJsonObject e{{"type", "key"}, {"data", QJsonObject{{"down", down}, {"key", QJsonObject{{"type", "qcode"}, {"data", k}}}}}};
            down ? l.append(e) : l.prepend(e);      // let go in the other order
        }
        return QJsonObject{{"events", l}};
    };
    command("input-send-event", events(true), [this, keys, events](const QJsonObject &r) {
        if (r.contains("error")) {
            emit failed(tr("Cannot press %1: %2").arg(keys.join('+'), r["error"].toObject()["desc"].toString()));
            return;
        }
        QTimer::singleShot(150, this, [this, events] { command("input-send-event", events(false)); });
    });
}

void Runner::picture(std::function<void(const QString &)> done)
{
    // PPM, which every lemu can write; relative names would be in the VM's folder
    QTemporaryFile f(QDir::tempPath() + "/rws-XXXXXX.ppm");
    if (!f.open()) {
        done({});
        return;
    }
    f.setAutoRemove(false);
    const QString name = f.fileName();
    f.close();
    command("screendump", {{"filename", name}}, [name, done](const QJsonObject &r) {
        done(r.contains("error") ? QString() : name);
        QFile::remove(name);
    });
}

void Runner::command(const QString &name, const QJsonObject &args, Reply reply)
{
    if (!m_ready)
        return;
    const int id = m_nextId++;
    QJsonObject o{{"execute", name}, {"id", id}};
    if (!args.isEmpty())
        o["arguments"] = args;
    m_replies[id] = reply;
    m_socket->write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n');
}

void Runner::pause() { command("stop"); }
void Runner::resume() { command("cont"); }
void Runner::reset() { command("system_reset"); }
void Runner::powerButton() { command("system_powerdown"); }
void Runner::powerOff(bool force)
{
    if (!force && m_socketName.size()) {
        m_clean = true;                         // on Windows its goodbye can get lost
        command("quit");
        return;
    }
    // A normal request to end: IRIS and es40 close their disks and go, Previous
    // first asks in its window. There a second request would mean "no".
    m_clean = true;
    m_asked = true;
    if (!force && m_ready) {
        command("quit");
        return;
    }
#ifdef Q_OS_WIN
    QProcess::startDetached("taskkill", QStringList{"/PID", QString::number(m_pid)} + (force ? QStringList{"/F"} : QStringList()));
#else
    ::kill(pid_t(m_pid), force ? SIGKILL : SIGTERM);
#endif
}

bool isFloppy(const Medium &m) { return m.label.contains("floppy") || m.label.startsWith("fd"); }

void nameMedia(QList<Medium> *l)
{
    static const QRegularExpression named("^(scsi|ide)(\\d+)-cd(\\d+)$");
    int count[2] = {0, 0}, n[2] = {0, 0};
    for (Medium &m : *l) {
        ++count[isFloppy(m)];
        if (const auto x = named.match(m.label); m.unit < 0 && x.hasMatch()) {
            m.scsi = x.captured(1) == "scsi";
            m.bus = x.captured(2).toInt();
            m.unit = x.captured(3).toInt();
        }
    }
    std::stable_sort(l->begin(), l->end(), [](const Medium &a, const Medium &b) {
        const auto key = [](const Medium &m) { return std::tuple(isFloppy(m), m.unit < 0, m.bus, m.unit); };
        return key(a) < key(b);
    });
    QHash<QString, int> same;
    for (Medium &m : *l) {
        const bool f = isFloppy(m);
        m.name = f ? QObject::tr("Floppy") : QObject::tr("CD");
        ++n[f];
        QString where;
        if (!f && m.unit >= 0) {
            where = m.scsi ? QString("SCSI %1").arg(m.unit) : QString("IDE %1:%2").arg(m.bus).arg(m.unit);
            m.position = m.scsi ? QObject::tr("SCSI ID %1").arg(m.unit) : QObject::tr("IDE channel %1, drive %2").arg(m.bus).arg(m.unit);
        }
        if (count[f] > 1)
            m.name += where.isEmpty() ? ' ' + QString::number(n[f]) : " (" + where + ')';
        ++same[m.name];
    }
    n[0] = 0;
    for (Medium &m : *l)                        // two controllers can each have an ID 5
        if (!isFloppy(m) && (++n[0], same[m.name] > 1))
            m.name.insert(QObject::tr("CD").size(), ' ' + QString::number(n[0]));
}

void Runner::media(std::function<void(QList<Medium>)> done)
{
    command("query-block", {}, [this, done](const QJsonObject &r) {
        QList<Medium> out;
        QStringList paths;
        for (const QJsonValue &v : r["return"].toArray()) {
            const QJsonObject o = v.toObject();
            if (!o["removable"].toBool())
                continue;
            Medium m;
            const QString qdev = o["qdev"].toString();
            m.device = o["device"].toString();
            m.byId = m.device.isEmpty();
            if (m.byId)
                m.device = qdev;
            m.label = m.byId ? qdev.section('/', -1) : m.device;
            m.file = o["inserted"].toObject()["file"].toString();
            if (!m.device.isEmpty()) {
                out << m;
                paths << qdev;
            }
        }
        // Where each CD drive really is, whatever it is called. Only lemu can tell.
        auto all = std::make_shared<QList<Medium>>(out);
        auto left = std::make_shared<int>(1);
        const auto finish = [=] {
            if (--*left == 0) {
                nameMedia(all.get());
                done(*all);
            }
        };
        for (int i = 0; full() && i < out.size(); ++i) {
            if (isFloppy(out[i]) || paths[i].isEmpty())
                continue;
            const auto ask = [&](const char *property, std::function<void(Medium &, const QJsonValue &)> use) {
                ++*left;
                command("qom-get", {{"path", paths[i]}, {"property", property}}, [=](const QJsonObject &a) {
                    if (a.contains("return"))
                        use((*all)[i], a["return"]);
                    finish();
                });
            };
            ask("parent_bus", [](Medium &m, const QJsonValue &v) { m.bus = v.toString().section('.', -1).toInt(); });
            ask("scsi-id", [](Medium &m, const QJsonValue &v) { m.scsi = true; m.unit = v.toInt(); });
            ask("unit", [](Medium &m, const QJsonValue &v) { m.unit = v.toInt(); });
        }
        finish();
    });
}

static bool isLocked(const QJsonObject &r)
{
    const QString d = r["error"].toObject()["desc"].toString();
    return d.contains("locked") || d.contains("not open");
}

void Runner::insert(const Medium &m, const QString &file, bool force)
{
    QJsonObject a{{m.byId ? "id" : "device", m.device}, {"filename", file}};
    const QString format = detectFormat(file);
    if (!format.isEmpty())
        a["format"] = format;
    if (force)
        a["force"] = true;
    command("blockdev-change-medium", a, [=, this](const QJsonObject &r) {
        if (isLocked(r) && !force)
            emit mediaLocked(m, file);
        else if (r.contains("error"))
            emit failed(tr("Cannot insert %1: %2").arg(file, r["error"].toObject()["desc"].toString()));
        emit changed();
    });
}

void Runner::eject(const Medium &m, bool force)
{
    QJsonObject a{{m.byId ? "id" : "device", m.device}};
    if (force)
        a["force"] = true;
    command("eject", a, [=, this](const QJsonObject &r) {
        if (isLocked(r) && !force)
            emit mediaLocked(m, {});
        else if (r.contains("error"))
            emit failed(tr("Cannot eject: %1").arg(r["error"].toObject()["desc"].toString()));
        emit changed();
    });
}
