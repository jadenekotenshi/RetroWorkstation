// SPDX-License-Identifier: GPL-2.0-or-later
#include "import.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <algorithm>
#ifndef Q_OS_WIN
#include <signal.h>
#include <unistd.h>
#endif

static QString tr(const char *s) { return QCoreApplication::translate("Import", s); }

static bool startsLemu(const QString &text)
{
    static const QRegularExpression re("^[^#\\n]*qemu-system-", QRegularExpression::MultilineOption);
    return re.match(text).hasMatch();
}

QStringList findScripts(const QString &folder)
{
    QStringList out, folders{folder};
    for (const QFileInfo &d : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
        folders << d.filePath();
    QSet<QString> seen;                         // folders and links to them hold the same scripts
    // real folders first, so a link does not give the path
    std::stable_partition(folders.begin(), folders.end(), [](const QString &f) { return !QFileInfo(f).isSymLink(); });
    for (const QString &d : folders)
        for (const QFileInfo &f : QDir(d).entryInfoList({"*.sh"}, QDir::Files, QDir::Name)) {
            QFile file(f.filePath());
            if (f.size() > 1 << 20 || seen.contains(f.canonicalFilePath()) || !file.open(QIODevice::ReadOnly) ||
                !startsLemu(QString::fromUtf8(file.readAll())))
                continue;
            seen << f.canonicalFilePath();
            out << f.absoluteFilePath();
        }
    out.sort(Qt::CaseInsensitive);
    return out;
}

static bool writeProgram(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    return f.open(QIODevice::WriteOnly) && f.write(text) == text.size() &&
           f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

// Options to pairs. lemu's options with a value are followed by it; none of
// the values in use start with a dash.
static OptionList readOptions(const QStringList &args)
{
    OptionList out;
    for (int i = 0; i < args.size(); ++i) {
        const QString &a = args[i];
        if (!a.startsWith('-') || a == "-") {
            out << Option{"hda", a, true};      // a bare name is the first disk
            continue;
        }
        const QString name = a.mid(a.startsWith("--") ? 2 : 1);
        const bool value = i + 1 < args.size() && !args[i + 1].startsWith('-');
        out << Option{name == "machine" ? "M" : name, value ? args[i + 1] : QString(), value};
        i += value;
    }
    return out;
}

// The terminal, the screen and the name are ours to look after.
static void adapt(Vm *vm)
{
    OptionList out;
    bool nographic = false, serial = false;
    for (const Option &o : vm->options) {
        if (o.name == "name") {
            const Props p(o.value);
            vm->name = p.type().isEmpty() ? p.get("guest") : p.type();
        } else if (o.name == "display")
            vm->display = o.value;
        else if (o.name == "nographic")
            nographic = true;
        else if ((o.name == "monitor" && o.value == "stdio") || (o.name == "qmp" && o.value == "stdio") || o.name == "daemonize")
            continue;
        else if (o.name == "serial" && (o.value == "stdio" || o.value == "mon:stdio")) {
            out << Option{"serial", "vc", true};
            serial = true;
        } else {
            serial |= o.name == "serial";
            out << o;
        }
    }
    if (nographic) {
        const int m = out.find("M");
        if (m >= 0)
            out[m].value += ",graphics=off";
        if (!serial)
            out << Option{"serial", "vc", true};
    }
    vm->options = out;
}

// Files the script names from its own folder, wherever the VM is kept.
static void anchor(Vm *vm, const QString &folder)
{
    for (const FileRef &f : vm->options.files(vm->arch)) {
        if (QDir::isAbsolutePath(f.path))
            continue;
        const QString there = QDir(folder).absoluteFilePath(f.path);
        // lemu's own firmware goes by a bare name that is not in the folder
        if (f.role == FileRef::Firmware && !QFileInfo::exists(there))
            continue;
        vm->options.setFile(f, there);
    }
}

static QString commentsOf(const QString &text)
{
    QStringList out;
    const QStringList lines = text.split('\n');
    for (int i = lines.value(0).startsWith("#!") ? 1 : 0; i < lines.size() && lines[i].startsWith('#'); ++i)
        if (!lines[i].contains("SPDX-License") && !lines[i].startsWith("#ISO") && !lines[i].contains("=/"))
            out << lines[i].mid(lines[i].startsWith("# ") ? 2 : 1);
    return out.join('\n').trimmed();
}

bool importScript(const QString &script, const QString &with, ScriptImport *out, QString *error)
{
#ifdef Q_OS_WIN
    Q_UNUSED(script) Q_UNUSED(with) Q_UNUSED(out)
    *error = tr("Shell scripts cannot be imported on Windows.");
    return false;
#else
    const QFileInfo info(script);
    const QString folder = info.absolutePath();
    QFile f(script);
    if (!f.open(QIODevice::ReadOnly)) {
        *error = f.errorString();
        return false;
    }
    QString text = QString::fromUtf8(f.readAll());
    if (!startsLemu(text)) {
        *error = tr("It does not start lemu or QEMU itself.");
        return false;
    }
    // A name put together at run time could reach the real program.
    static const QRegularExpression built("qemu-system-(?![a-z0-9])");
    if (built.match(text).hasMatch()) {
        *error = tr("It puts the name of the qemu-system program together from parts, so it cannot be run safely.");
        return false;
    }
    QTemporaryDir tmp;
    if (!tmp.isValid()) {
        *error = tmp.errorString();
        return false;
    }
    const QString root = QFileInfo(tmp.path()).canonicalFilePath(), kit = root + "/kit", bin = root + "/bin";
    const QString answer = root + "/answer";
    QDir().mkpath(kit);

    // Every mention of a program becomes the full name of a stand-in, one per
    // mention, so the one that ran tells which program the script meant.
    static const QRegularExpression program("(?:(?!-)[\\w.$~{}+-]*/)*\\bqemu-(system-[a-z0-9_]+|img)\\b");
    QStringList meant;
    QString changed;
    qsizetype done = 0;
    for (auto it = program.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
        int n = int(meant.indexOf(m.captured()));
        if (n < 0) {
            n = int(meant.size());
            meant << m.captured();
        }
        changed += text.mid(done, m.capturedStart() - done) + bin + '/' + QString::number(n) + "/qemu-" + m.captured(1);
        done = m.capturedEnd();
    }
    changed += text.mid(done);
    const QByteArray note = "#!/bin/sh\nmkdir \"$RW_ANSWER.lock\" 2>/dev/null || exit 0\n"
                            "{ printf '%s\\0' \"$0\"; for a in \"$@\"; do printf '%s\\0' \"$a\"; done; } > \"$RW_ANSWER.part\"\n"
                            "mv \"$RW_ANSWER.part\" \"$RW_ANSWER\"\n";
    bool ok = true;
    for (int n = 0; n < meant.size(); ++n) {
        const QString name = meant[n].section('/', -1);
        const QByteArray &body = name == "qemu-img" ? QByteArray("#!/bin/sh\nexit 0\n") : note;
        ok &= writeProgram(bin + '/' + QString::number(n) + '/' + name, body);
    }
    ok &= writeProgram(root + "/path/sudo", "#!/bin/sh\nwhile :; do case \"$1\" in -*|*=*) shift ;; *) break ;; esac; done\nexec \"$@\"\n");
    for (const QFileInfo &e : QDir(folder).entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System))
        if (e.fileName().startsWith("qemu-system-"))
            ok &= writeProgram(kit + '/' + e.fileName(), note);     // for a script this one calls
        else if (e.fileName() != info.fileName())
            ok &= QFile::link(e.absoluteFilePath(), kit + '/' + e.fileName());
    ok &= writeProgram(kit + '/' + info.fileName(), changed.toUtf8());
    if (!ok) {
        *error = tr("The scratch folder could not be filled.");
        return false;
    }

    QStringList words = QProcess::splitCommand(with);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    static const QRegularExpression setting("^([A-Za-z_]\\w*)=(.*)$", QRegularExpression::DotMatchesEverythingOption);
    for (auto m = setting.match(words.value(0)); m.hasMatch(); m = setting.match(words.value(0))) {
        env.insert(m.captured(1), m.captured(2));
        words.removeFirst();
    }
    env.insert("RW_ANSWER", answer);
    env.insert("PATH", root + "/path:" + env.value("PATH", "/usr/bin:/bin"));
    const QString shebang = text.section('\n', 0, 0);
    QProcess p;
    p.setProcessEnvironment(env);
    p.setWorkingDirectory(kit);
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(root + "/log");
    p.setStandardErrorFile(root + "/log", QIODevice::Append);
    p.setChildProcessModifier([] { ::setsid(); });
    p.start(shebang.contains("bash") ? "/bin/bash" : shebang.contains("zsh") ? "/bin/zsh" : "/bin/sh",
            QStringList{"./" + info.fileName()} + words);
    const qint64 pid = p.waitForStarted(5000) ? p.processId() : 0;
    QElapsedTimer since;
    since.start();
    while (pid && p.state() != QProcess::NotRunning && !QFileInfo::exists(answer) && since.elapsed() < 10000)
        p.waitForFinished(20);
    if (pid)
        ::kill(-pid_t(pid), SIGKILL);           // and any helper it left behind
    p.waitForFinished(1000);

    QFile a(answer);
    if (!a.open(QIODevice::ReadOnly)) {
        QFile log(root + "/log");
        const QString said = log.open(QIODevice::ReadOnly) ? QString::fromUtf8(log.readAll()).trimmed().right(400) : QString();
        *error = tr("The script ended without starting lemu.") + (said.isEmpty() ? QString() : '\n' + said);
        return false;
    }
    QStringList args = QString::fromUtf8(a.readAll()).split(QChar(0));
    args.removeLast();
    const QString ran = args.takeFirst();
    for (QString &s : args)                     // $PWD and the like
        s.replace(kit, folder);

    Vm vm;
    vm.arch = ran.section("qemu-system-", -1);
    vm.options = readOptions(args);
    vm.notes = commentsOf(text);
    QFile readme(folder + "/README.txt");
    if (readme.open(QIODevice::ReadOnly))
        vm.notes = (vm.notes + "\n\n" + QString::fromUtf8(readme.readAll())).trimmed();
    vm.summary = tr("Imported from %1").arg(script);
    adapt(&vm);
    anchor(&vm, folder);
    if (vm.name.isEmpty())
        vm.name = QFileInfo(folder).fileName() + ' ' + info.completeBaseName();
    if (vm.options.find("M") < 0)
        out->remarks << tr("The script names no machine: lemu's default is used.");

    // The program the script meant: its path as written, else the one beside it.
    const QString mention = ran.startsWith(bin) ? meant.value(ran.mid(bin.size() + 1).section('/', 0, 0).toInt()) : QString();
    const QString beside = folder + "/qemu-system-" + vm.arch;
    if (mention.contains('/') && !mention.contains('$') && !mention.startsWith('~')) {
        const QString path = QDir::cleanPath(QDir(folder).absoluteFilePath(mention));
        if (QFileInfo(path).isExecutable())
            vm.emulator = path;
        else
            out->remarks << tr("%1 is not there; the lemu from Settings is used.").arg(path);
    } else if ((mention.isEmpty() || mention.contains('$')) && QFileInfo(beside).isExecutable())
        vm.emulator = beside;

    for (const FileRef &m : vm.missing())
        if (m.role != FileRef::Firmware)
            out->remarks << tr("Not there now: %1").arg(m.path);
    for (const NetInfo &n : vm.options.nics())
        if (n.type.startsWith("vmnet-")) {
            out->remarks << tr("Uses %1, which needs lemu's lemu-vmnet helper installed.").arg(n.type);
            break;
        }
    out->vm = vm;
    return true;
#endif
}
