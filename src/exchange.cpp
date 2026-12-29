// SPDX-License-Identifier: GPL-2.0-or-later
#include "exchange.h"
#include "engine.h"
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>
#include <QtEndian>

static QString tr(const char *s) { return QCoreApplication::translate("Exchange", s); }
static const QString manifestName = "retroworkstation-export.json", emulatorFolder = "emulator";
static const QStringList roles{"disk", "cd", "floppy", "nvram", "rom", "folder", "kernel"};

static bool fail(QString *error, const QString &text)
{
    *error = text;
    return false;
}

static QByteArray start(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.read(104) : QByteArray();
}

qint64 diskCapacity(const QString &path)
{
    const QByteArray h = start(path);
    if (h.startsWith("QFI\xfb") && h.size() >= 32)
        return qFromBigEndian<qint64>(h.constData() + 24);
    const QString f = detectFormat(path);
    return f == "raw" || f.isEmpty() ? QFileInfo(path).size() : 0;
}

bool needsOtherFiles(const QString &path)
{
    const QByteArray h = start(path);
    if (!h.startsWith("QFI\xfb") || h.size() < 80)
        return false;
    const bool data = qFromBigEndian<quint32>(h.constData() + 4) >= 3 && (qFromBigEndian<quint64>(h.constData() + 72) & 4);
    return data || qFromBigEndian<quint64>(h.constData() + 8) != 0;
}

QString createImage(const QString &qemuImg, const QString &path, const QString &format, qint64 bytes)
{
    if (QFileInfo::exists(path))
        return tr("%1 is already there.").arg(path);
    QDir().mkpath(QFileInfo(path).path());
    if (format == "raw") {
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.resize(bytes) ? QString() : path + ": " + f.errorString();
    }
    if (qemuImg.isEmpty())
        return tr("Cannot make a disk: qemu-img was not found. Add its folder in Settings.");
    QProcess p;
    p.setProcessEnvironment(emulatorEnvironment(qemuImg));
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(qemuImg, {"create", "-q", "-f", format, path, QString::number(bytes)});
    if (!p.waitForFinished(60000))
        return p.errorString();
    return p.exitCode() == 0 ? QString() : QString::fromLocal8Bit(p.readAll()).trimmed();
}

// Relative, and stays in the folder it is put in.
static bool isSafe(const QString &name)
{
    return !name.isEmpty() && QDir::isRelativePath(name) && !name.contains('\\') && !name.contains(':')
        && !name.contains(QChar(0)) && QDir::cleanPath(name) == name && name != "." && name != ".." && !name.startsWith("../");
}

static bool isOurs(const QString &name)
{
    static const QStringList own{"vm.json", "run.json", "lemu.log", "order.json"};
    const QString n = name.toLower();
    return own.contains(n) || n == manifestName || n == emulatorFolder || n.startsWith(emulatorFolder + '/');
}

// ---- export

// Homebrew's libraries and the like, which another computer may lack. The emulator
// itself says which it loads; see emulatorEnvironment for how they are found again.
static void addLibraries(const QString &program, QList<ExportPlan::Extra> *out)
{
    QSet<QString> have;
    for (const auto &e : std::as_const(*out))
        have << e.name;
    const auto add = [&](const QString &name, const QString &source, const QString &link = {}) {
        const QString n = emulatorFolder + '/' + libraryFolder + '/' + name;
        if (!have.contains(n))
            *out << ExportPlan::Extra{n, source, link, false};
        have << n;
    };
#ifdef Q_OS_WIN
    for (const QFileInfo &f : QDir(QFileInfo(program).path()).entryInfoList({"*.dll"}, QDir::Files))
        if (!have.contains(emulatorFolder + '/' + f.fileName())) {
            *out << ExportPlan::Extra{emulatorFolder + '/' + f.fileName(), f.filePath(), {}, false};
            have << emulatorFolder + '/' + f.fileName();
        }
#else
    QProcess p;
    QProcessEnvironment env = emulatorEnvironment(program);
    p.setProcessChannelMode(QProcess::MergedChannels);
#ifdef Q_OS_MACOS
    env.insert("DYLD_PRINT_LIBRARIES", "1");
    static const QRegularExpression line("^dyld\\[\\d+\\]: <[^>]*> (/.*)$", QRegularExpression::MultilineOption);
#else
    env.insert("LD_TRACE_LOADED_OBJECTS", "1");
    static const QRegularExpression line("^\\s*(\\S+) => (/.*) \\(0x[0-9a-f]+\\)$", QRegularExpression::MultilineOption);
    // the system's own, or tied to its graphics driver
    static const QRegularExpression system("^(ld-linux|libc|libm|libdl|librt|libpthread|libresolv|libstdc\\+\\+|libgcc_s|libGL\\w*|libEGL|"
                                           "libdrm|libgbm|libX11|libxcb|libX11-xcb|libwayland-\\w+)\\b");
#endif
    p.setProcessEnvironment(env);
    p.start(program, {"--version"});
    if (!p.waitForFinished(10000)) {
        p.kill();
        p.waitForFinished(1000);
    }
    const QString text = QString::fromUtf8(p.readAll());
    for (auto it = line.globalMatch(text); it.hasNext();) {
        const auto m = it.next();
#ifdef Q_OS_MACOS
        const QFileInfo f(m.captured(1));
        if (f.filePath().startsWith("/usr/lib/") || f.filePath().startsWith("/System/") || f.canonicalFilePath() == QFileInfo(program).canonicalFilePath()
            || f.filePath().contains(".app/Contents/"))
            continue;
        // others may ask for it by any of the names it has where it is
        for (const QFileInfo &o : f.dir().entryInfoList(QDir::Files))
            if (o.isSymLink() && o.canonicalFilePath() == f.canonicalFilePath() && o.fileName() != f.fileName())
                add(o.fileName(), {}, f.fileName());
        add(f.fileName(), f.filePath());
#else
        if (!system.match(m.captured(1)).hasMatch())
            add(m.captured(1), m.captured(2));
#endif
    }
#endif
}

static void addTree(const QString &from, const QString &to, QList<ExportPlan::Extra> *out, const std::function<bool(const QString &)> &wanted = {})
{
    QSet<QString> have;
    for (const auto &e : std::as_const(*out))
        have << e.name;
    QDirIterator it(from, QDir::Files | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    QList<ExportPlan::Extra> found;
    while (it.hasNext()) {
        const QFileInfo f(it.next());
        const QString name = to + '/' + QDir(from).relativeFilePath(f.filePath());
        if (have.contains(name) || (wanted && !wanted(f.fileName())))
            continue;
        const QString link = f.isSymLink() ? f.readSymLink() : QString();       // as written, eg Versions/A/QtCore
        if (!link.isEmpty() && QDir::isRelativePath(link) && !link.startsWith(".."))
            found << ExportPlan::Extra{name, {}, link, false};
        else if (f.isFile())
            found << ExportPlan::Extra{name, f.filePath(), {}, f.isExecutable()};
    }
    std::sort(found.begin(), found.end(), [](const auto &a, const auto &b) { return a.name < b.name; });
    *out << found;
}

static bool addEmulator(ExportPlan *plan, const QString &program, const QStringList &dataFolders, QString *error)
{
    const QFileInfo f(program);
    if (program.isEmpty() || !f.isExecutable())
        return fail(error, tr("The emulator of this VM is not here, so it cannot go into the export."));
    auto *out = &plan->emulator;
    static const QRegularExpression bundle("^(.*/([^/]+\\.app))/(Contents/MacOS/.+)$");
    if (const auto m = bundle.match(f.absoluteFilePath()); m.hasMatch()) {
        // links in it are kept as links, those between folders too
        const QString top = m.captured(1), to = emulatorFolder + '/' + m.captured(2);
        QDirIterator dirs(top, QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (dirs.hasNext())
            if (const QFileInfo d(dirs.next()); d.isSymLink())
                *out << ExportPlan::Extra{to + '/' + QDir(top).relativeFilePath(d.filePath()), {}, d.readSymLink(), false};
        addTree(top, to, out);
        plan->program = to + '/' + m.captured(3);
    } else {
        plan->program = emulatorFolder + '/' + f.fileName();
        *out << ExportPlan::Extra{plan->program, f.absoluteFilePath(), {}, true};
        const bool lemu = plan->vm.engine.isEmpty();
        if (lemu)
            for (const char *n : {"qemu-img", "qemu-img.exe", "lemu-vmnet"})
                if (const QFileInfo t(f.absolutePath() + '/' + n); t.isExecutable())
                    *out << ExportPlan::Extra{emulatorFolder + '/' + n, t.absoluteFilePath(), {}, true};
        const bool uefi = QStringList{"x86_64", "arm", "ia64"}.contains(plan->vm.arch);
        for (const QString &d : dataFolders)
            if (QFileInfo(d).isDir())
                addTree(d, emulatorFolder + "/qemu-data", out, [&](const QString &n) { return uefi || !n.startsWith("edk2-"); });
    }
    addLibraries(f.absoluteFilePath(), out);
    if (const QString img = f.absolutePath() + "/qemu-img"; QFileInfo(img).isExecutable())
        addLibraries(img, out);
    return true;
}

bool planExport(const Vm &vm, const ExportOptions &what, const Emulators &emus, ExportPlan *plan, QString *error)
{
    *plan = {};
    plan->vm = vm;
    plan->folder = QFileInfo(freeFolder(QDir::rootPath() + "no-such-folder", vm.name)).fileName();
    const QString program = Engine::program(vm, emus);
    const auto lemu = vm.engine.isEmpty() ? Lemu::probe(program) : QSharedPointer<Lemu>();
    plan->qemuImg = emus.tool("qemu-img", vm.engine.isEmpty() && !program.isEmpty() ? program : emus.find(vm.arch));
    plan->label = lemu ? QString(lemu->isLemu ? "lemu %1" : "QEMU %1").arg(lemu->version)
                       : (Engine::label(vm.engine) + ' ' + (vm.engine.isEmpty() || program.isEmpty() ? QString() : Engine::version(vm.engine, program))).trimmed();
    QStringList own;                            // folders with firmware that the VM names itself
    for (const Option &o : vm.options)
        if (o.name == "L")
            own << vm.path(o.value);
    if (what.emulator && !addEmulator(plan, program, own + (lemu ? lemu->dataDirs : QStringList()), error))
        return false;

    QHash<QString, QString> named;              // source -> name
    QSet<QString> taken;
    const auto nameFor = [&](const QString &path, const QString &source) {
        const QString key = QFileInfo(source).exists() ? QFileInfo(source).canonicalFilePath() : source;
        if (named.contains(key))
            return named[key];
        const QString inside = QDir(vm.dir).relativeFilePath(source);
        QString name = isSafe(inside) ? inside : QFileInfo(path).fileName();
        name.replace(QRegularExpression("[\\\\:]"), "-");
        const QFileInfo f(name);
        const QString stem = (f.path() == "." ? QString() : f.path() + '/') + f.completeBaseName(), dot = f.suffix().isEmpty() ? "" : '.' + f.suffix();
        for (int n = 2; taken.contains(name.toLower()) || isOurs(name); ++n)    // names differ in case only on some computers
            name = stem + '-' + QString::number(n) + dot;
        taken << name.toLower();
        named[key] = name;
        return name;
    };
    OptionList &o = plan->vm.options;
    const QList<DriveInfo> drives = vm.options.drives();
    QSet<QString> listed;
    for (const FileRef &f : vm.options.files(vm.arch)) {
        if (f.role == FileRef::Folder) {
            if (o[f.option].name != "L")
                return fail(error, tr("This VM shares a folder of this computer with its guest (%1). Remove that with Edit first.").arg(f.path));
            continue;
        }
        QString source = vm.path(f.path);
        if (!QFileInfo(source).isFile()) {
            source.clear();
            for (const QString &d : own)
                if (source.isEmpty() && QFileInfo(d + '/' + f.path).isFile())
                    source = d + '/' + f.path;
            bool comes = f.role == FileRef::Firmware && !source.isEmpty() && what.emulator;
            if (lemu && source.isEmpty() && f.role == FileRef::Firmware && isSafe(f.path))
                for (const QString &d : lemu->dataDirs)
                    comes |= QFileInfo(d + '/' + f.path).isFile();
            if (comes || (source.isEmpty() && f.role == FileRef::Nvram && !f.required && isSafe(f.path)))
                continue;                       // comes with the emulator, or is made by it
        }
        ExchangeFile x;
        x.role = f.role;
        x.source = source;
        x.name = nameFor(f.path, source.isEmpty() ? vm.path(f.path) : source);
        o.setFile(f, x.name);
        if (listed.contains(x.name))
            continue;
        listed << x.name;
        const bool media = f.role == FileRef::Cdrom || f.role == FileRef::Floppy;
        x.included = !source.isEmpty() && (f.role == FileRef::Disk ? what.disks : media ? what.media
                                           : f.role == FileRef::Firmware || f.role == FileRef::Kernel ? what.roms : true);
        if (!source.isEmpty())
            x.size = QFileInfo(source).size();
        if (f.role == FileRef::Disk) {
            x.capacity = source.isEmpty() ? 0 : diskCapacity(source);
            for (const DriveInfo &d : drives)
                if (d.drive == f.option)
                    x.format = d.format;
            if (x.format.isEmpty() && !source.isEmpty())
                x.format = detectFormat(source);
        }
        if (x.included && !source.isEmpty() && needsOtherFiles(source)) {
            if (plan->qemuImg.isEmpty())
                return fail(error, tr("%1 builds on another disk image. Making one file of them needs qemu-img, which comes with lemu. "
                                      "Add its folder in Settings.").arg(f.path));
            x.flatten = true;
        }
        plan->files << x;
    }
    // What the other emulators keep beside their config file, which is made again at each start.
    if (vm.engine == "iris" || vm.engine == "es40")
        for (const QFileInfo &f : QDir(vm.dir).entryInfoList({vm.engine + "-*"}, QDir::Files)) {
            if (listed.contains(f.fileName()))
                continue;
            ExchangeFile x;
            x.role = f.fileName().contains("flash") || f.fileName().contains("bios") ? FileRef::Firmware : FileRef::Nvram;   // code, not settings
            x.name = f.fileName();
            x.source = f.filePath();
            x.size = f.size();
            x.included = x.role == FileRef::Nvram || what.roms;
            plan->files << x;
        }
    o.removeIf([](const Option &x) { return x.name == "L"; });      // found beside the emulator, wherever that is
    plan->vm.emulator = vm.engine.isEmpty() ? plan->program : QString();
    plan->vm.engineProgram = vm.engine.isEmpty() ? QString() : plan->program;
    plan->vm.dir.clear();
    for (const ExchangeFile &f : std::as_const(plan->files))
        if (f.included)
            plan->bytes += f.size;
    for (const auto &e : std::as_const(plan->emulator))
        if (!e.source.isEmpty())
            plan->bytes += QFileInfo(e.source).size();
    return true;
}

bool writeExport(const ExportPlan &plan, const QString &path, Progress *progress, QString *error)
{
    progress->total = plan.bytes;
    const QString tag = QUuid::createUuid().toString(QUuid::Id128).left(8);
    const QString part = path + '.' + tag + ".part", flat = path + '.' + tag + ".disk";
    const auto give = [&](const QString &text) {
        QFile::remove(part);
        QFile::remove(flat);
        return fail(error, text);
    };
    QJsonArray files;
    for (const ExchangeFile &f : plan.files) {
        QJsonObject x{{"name", f.name}, {"role", roles[f.role]}, {"included", f.included}, {"size", f.size}};
        if (f.capacity)
            x["capacity"] = f.capacity;
        if (!f.format.isEmpty())
            x["format"] = f.format;
        files << x;
    }
    QJsonObject o{{"version", 1}, {"madeBy", "RetroWorkstation " RW_VERSION}, {"ranIn", plan.label}, {"files", files}};
    if (!plan.program.isEmpty())
        o["emulator"] = QJsonObject{{"program", plan.program}, {"platform", thisPlatform()}};
    {
        ArchiveWriter w(part, progress);
        const QString top = plan.folder + '/';
        // these first: reading them must not take long
        bool ok = w.add(top + manifestName, QJsonDocument(o).toJson()) && w.add(top + "vm.json", plan.vm.json());
        for (const ExchangeFile &f : plan.files) {
            if (!ok || !f.included)
                continue;
            if (f.flatten) {
                QProcess p;
                p.setProcessEnvironment(emulatorEnvironment(plan.qemuImg));
                p.setProcessChannelMode(QProcess::MergedChannels);
                p.setWorkingDirectory(QFileInfo(f.source).path());
                p.start(plan.qemuImg, {"convert", "-O", "qcow2", f.source, flat});
                while (!p.waitForFinished(200) && p.state() != QProcess::NotRunning)
                    if (progress->stop) {
                        p.kill();
                        p.waitForFinished(2000);
                        return give(tr("Cancelled."));
                    }
                if (p.error() == QProcess::FailedToStart || p.exitCode())
                    return give(p.error() == QProcess::FailedToStart ? p.errorString() : QString::fromLocal8Bit(p.readAll()).trimmed());
                ok = w.add(top + f.name, flat);
                QFile::remove(flat);
            } else
                ok = w.add(top + f.name, f.source);
        }
        for (const auto &e : plan.emulator)
            ok = ok && (e.link.isEmpty() ? w.add(top + e.name, e.source, e.executable) : w.addLink(top + e.name, e.link));
        if (!ok || !w.finish())
            return give(w.error);
    }
    QFile::remove(path);                        // the user agreed to replace it
    QFile f(part);
    return f.rename(path) || give(path + ": " + f.errorString());
}

// ---- import

qint64 ImportPlan::bytes() const
{
    qint64 n = 0;
    for (const File &f : files)
        n += f.action == Keep ? f.size : 0;
    return n;
}

static QString inner(const QString &name) { return name.section('/', 1); }      // without the top folder

bool readExport(const QString &path, ImportPlan *plan, QString *error)
{
    *plan = {};
    plan->path = path;
    Progress p;
    ArchiveReader r(path, &p);
    QJsonObject o;
    bool vm = false;
    for (int n = 0; n < 8 && (o.isEmpty() || !vm) && r.next(); ++n) {
        if (r.type != ArchiveReader::File)
            continue;
        const QString name = inner(r.name);
        if (name == manifestName)
            o = QJsonDocument::fromJson(r.data(16 << 20)).object();
        else if (name == "vm.json") {
            if (!plan->vm.read(r.data(16 << 20), tr("The VM in %1").arg(path), error))
                return false;
            vm = true;
        } else
            break;
    }
    if (!r.error.isEmpty())
        return fail(error, r.error);
    if (o.isEmpty() || !vm)
        return fail(error, tr("%1 is not a VM that RetroWorkstation exported.").arg(path));
    if (o["version"].toInt() != 1)
        return fail(error, tr("%1: made by a newer RetroWorkstation").arg(path));
    plan->label = o["ranIn"].toString();
    const QJsonObject e = o["emulator"].toObject();
    const QString program = e["program"].toString();
    if (!program.isEmpty()) {
        plan->platform = e["platform"].toString();
        plan->canUseEmulator = plan->platform == thisPlatform() && isSafe(program) && program.startsWith(emulatorFolder + '/');
    }
    // It names programs and files; only those that come with it are believed.
    plan->vm.emulator.clear();
    plan->vm.engineProgram.clear();
    if (plan->canUseEmulator)
        (plan->vm.engine.isEmpty() ? plan->vm.emulator : plan->vm.engineProgram) = program;
    plan->vm.options.removeIf([](const Option &x) { return x.name == "L"; });
    for (const FileRef &f : plan->vm.options.files(plan->vm.arch))
        if (!isSafe(f.path) || isOurs(f.path))
            return fail(error, tr("The VM in %1 uses a file outside its own folder, so it was not imported: %2").arg(path, f.path));
    QSet<QString> seen;
    for (const QJsonValue &v : o["files"].toArray()) {
        const QJsonObject x = v.toObject();
        ImportPlan::File f;
        f.name = x["name"].toString();
        const auto role = roles.indexOf(x["role"].toString());
        if (role < 0 || role == FileRef::Folder || !isSafe(f.name) || isOurs(f.name) || seen.contains(f.name.toLower()))
            return fail(error, tr("%1 is damaged: %2").arg(path, f.name));
        seen << f.name.toLower();
        f.role = FileRef::Role(role);
        f.included = x["included"].toBool();
        f.size = qMax<qint64>(0, x["size"].toInteger());
        f.capacity = qMax<qint64>(0, x["capacity"].toInteger());
        f.format = x["format"].toString();
        f.action = f.included ? ImportPlan::Keep : ImportPlan::Leave;
        plan->files << f;
    }
    return true;
}

bool importExport(const ImportPlan &plan, const QString &library, Progress *progress, QString *folder, QString *error)
{
    const QString temp = library + "/.importing-" + QUuid::createUuid().toString(QUuid::Id128).left(8);
    if (!QDir().mkpath(temp))
        return fail(error, tr("Cannot make the folder %1").arg(temp));
    const auto give = [&](const QString &text) {
        QDir(temp).removeRecursively();         // made above
        return fail(error, text);
    };
    QSet<QString> wanted;
    for (const auto &f : plan.files)
        if (f.action == ImportPlan::Keep)
            wanted << f.name;
    Vm vm = plan.vm;
    const bool emulator = plan.useEmulator && plan.canUseEmulator;
    const QString program = vm.engine.isEmpty() ? vm.emulator : vm.engineProgram;
    if (!wanted.isEmpty() || emulator) {
        ArchiveReader r(plan.path, progress);
        QList<std::pair<QString, QString>> links;       // last, so nothing is written through one
        while (r.next()) {
            const QString name = inner(r.name);
            const bool part = emulator && name.startsWith(emulatorFolder + '/');
            if (r.type == ArchiveReader::Folder || (!part && !wanted.contains(name)))
                continue;
            if (!isSafe(name))
                return give(tr("%1 is damaged: %2").arg(plan.path, name));
            if (r.type == ArchiveReader::Link) {
                const QString to = QDir::cleanPath(QFileInfo(name).path() + '/' + r.target);
                if (!part || !QDir::isRelativePath(r.target) || !to.startsWith(emulatorFolder + '/'))
                    return give(tr("%1 has a link out of its folder: %2").arg(plan.path, name));
                links << std::pair{name, r.target};
                continue;
            }
            r.executable = r.executable && part;
            if (!r.extract(temp + '/' + name))
                break;
            wanted.remove(name);
        }
        if (!r.error.isEmpty())
            return give(r.error);
        if (!wanted.isEmpty())
            return give(tr("%1 is not whole: it lacks %2.").arg(plan.path, *wanted.begin()));
        for (const auto &l : links) {
            QDir().mkpath(QFileInfo(temp + '/' + l.first).path());
            if (!QFile::link(l.second, temp + '/' + l.first))
                return give(tr("Cannot make the link %1").arg(l.first));
        }
        if (emulator && !QFileInfo(temp + '/' + program).isExecutable())
            return give(tr("%1 is not whole: it lacks %2.").arg(plan.path, program));
    }
    if (!emulator) {
        vm.emulator.clear();
        vm.engineProgram.clear();
    }
    QString img = plan.qemuImg;
    if (const QString own = temp + '/' + QFileInfo(program).path() + "/qemu-img"; emulator && img.isEmpty() && QFileInfo(own).isExecutable())
        img = own;
    const auto everywhere = [&](const QString &name, const std::function<void(const FileRef &)> &work) {
        for (const FileRef &f : vm.options.files(vm.arch))      // changes in place only, so these stay right
            if (f.path == name)
                work(f);
    };
    const auto drive = [&](const FileRef &f, const QString &file, const QString &format) {
        for (const DriveInfo &d : vm.options.drives())
            if (d.drive == f.option)
                vm.options.setDriveFile(d, file, format);
    };
    for (const auto &f : plan.files) {
        if (progress->stop)
            return give(tr("Cancelled."));
        const QString here = temp + '/' + f.name;
        const bool media = f.role == FileRef::Cdrom || f.role == FileRef::Floppy, disk = f.role == FileRef::Disk;
        switch (f.action) {
        case ImportPlan::Keep:
            break;
        case ImportPlan::Blank: {
            if (disk) {
                const QString e = createImage(img, here, f.format.isEmpty() ? "raw" : f.format, f.blank);
                if (!e.isEmpty())
                    return give(e);
                break;
            }
            QDir().mkpath(QFileInfo(here).path());
            QFile x(here);
            if (!x.open(QIODevice::WriteOnly) || !x.resize(f.blank))
                return give(here + ": " + x.errorString());
            break;
        }
        case ImportPlan::Use:
            if (disk || media) {
                const QString abs = QFileInfo(f.use).absoluteFilePath();
                everywhere(f.name, [&](const FileRef &x) { drive(x, abs, detectFormat(abs)); });
            } else {                            // small, and each VM writes its own
                QDir().mkpath(QFileInfo(here).path());
                QFile x(f.use);
                if (!x.copy(here))
                    return give(tr("Cannot copy %1: %2").arg(f.use, x.errorString()));
                QFile::setPermissions(here, QFile::permissions(here) | QFile::WriteUser);
            }
            break;
        case ImportPlan::Leave:
            if (media)
                everywhere(f.name, [&](const FileRef &x) { drive(x, {}, {}); });
            break;
        }
    }
    vm.dir = temp;
    if (!vm.save(error))
        return give(*error);
    *folder = freeFolder(library, vm.name);
    if (!QDir().rename(temp, *folder))
        return give(tr("Cannot make the folder %1").arg(*folder));
    return true;
}
