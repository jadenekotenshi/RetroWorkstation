// SPDX-License-Identifier: GPL-2.0-or-later
#include "lemu.h"
#include "options.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QSysInfo>
#include <memory>

#ifdef Q_OS_WIN
static const QString exe = ".exe";
#else
static const QString exe;
#endif

QProcessEnvironment emulatorEnvironment([[maybe_unused]] const QString &binary)
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifndef Q_OS_WIN
    QDir d(QFileInfo(binary).absolutePath());
    if (d.path().endsWith(".app/Contents/MacOS"))
        d.setPath(QDir::cleanPath(d.path() + "/../../.."));
    if (QFileInfo(d.filePath(libraryFolder)).isDir()) {
#ifdef Q_OS_MACOS
        const QString key = "DYLD_FALLBACK_LIBRARY_PATH", usual = ":/usr/local/lib:/usr/lib";  // only for those not in their place
#else
        const QString key = "LD_LIBRARY_PATH", usual;
#endif
        const QString was = env.value(key);
        env.insert(key, d.filePath(libraryFolder) + (was.isEmpty() ? usual : ':' + was));
    }
#endif
    return env;
}

QList<QJsonObject> askQmp(const QString &binary, const QList<QJsonObject> &commands, QString *error)
{
    QProcess p;
    p.setProcessEnvironment(emulatorEnvironment(binary));
    p.start(binary, {"-M", "none", "-display", "none", "-monitor", "none", "-serial", "none", "-qmp", "stdio"});
    QList<QJsonObject> all = commands;
    all.prepend({{"execute", "qmp_capabilities"}});
    all.append({{"execute", "quit"}});
    QList<QJsonObject> out(commands.size());
    // One at a time: on Windows lemu loses what arrives while it is busy. And stdin
    // stays open, since lemu may stop reading once it sees the end.
    bool ok = p.waitForStarted(5000);
    QElapsedTimer time;
    time.start();
    for (int i = 0; ok && i < all.size(); ++i) {
        all[i]["id"] = i;
        ok = p.write(QJsonDocument(all[i]).toJson(QJsonDocument::Compact) + '\n') > 0;
        for (bool answered = i + 1 == all.size(); ok && !answered;) {
            while (!answered && p.canReadLine())
                if (const QJsonObject o = QJsonDocument::fromJson(p.readLine()).object(); o["id"].toInt(-1) == i) {
                    answered = true;
                    if (i > 0)
                        out[i - 1] = o;
                }
            if (!answered)
                ok = p.waitForReadyRead(int(qMax<qint64>(1, 15000 - time.elapsed())));
        }
    }
    if (!ok || !p.waitForFinished(15000)) {
        if (error) {
            *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
            if (error->isEmpty())
                *error = p.errorString();
        }
        p.kill();
        p.waitForFinished(1000);
        return out;
    }
    if (error && p.exitCode() != 0)
        *error = QString::fromLocal8Bit(p.readAllStandardError()).trimmed();
    return out;
}

static QList<Property> properties(const QJsonObject &answer)
{
    QList<Property> out;
    for (const QJsonValue &v : answer["return"].toArray()) {
        const QJsonObject o = v.toObject();
        const QString type = o["type"].toString();
        if (type.startsWith("link<") || type.startsWith("child<") || o["name"] == "type")
            continue;
        const QJsonValue d = o["default-value"];
        QString def = d.isString() ? d.toString() : d.isBool() ? (d.toBool() ? "on" : "off")
                    : d.isDouble() ? QString::number(d.toInteger()) : QString();
        if (def == "4294967295")                // -1: chosen by lemu
            def.clear();
        out << Property{o["name"].toString(), type, o["description"].toString(), def};
    }
    std::sort(out.begin(), out.end(), [](const Property &a, const Property &b) { return a.name < b.name; });
    return out;
}

QSharedPointer<Lemu> Lemu::probe(const QString &binary, QString *error)
{
    static QHash<QString, QSharedPointer<Lemu>> known;
    const QFileInfo fi(binary);
    if (binary.isEmpty() || !fi.isExecutable()) {
        if (error)
            *error = QCoreApplication::translate("Lemu", "%1 is not a program").arg(binary);
        return {};
    }
    const QString key = fi.canonicalFilePath() + '@' + QString::number(fi.lastModified().toMSecsSinceEpoch());
    if (known.contains(key))
        return known[key];

    // The help lists are separate runs; all at once this takes about 0.2 s.
    const QList<QStringList> questions{{"-version"}, {"-help"}, {"-M", "help"}, {"-M", "none", "-device", "help"},
                                       {"-display", "help"}, {"-L", "help"}, {"-vga", "help"},
                                       {"-netdev", "help"}};
    std::vector<std::unique_ptr<QProcess>> runs;
    for (const QStringList &q : questions) {
        runs.push_back(std::make_unique<QProcess>());
        runs.back()->setProcessEnvironment(emulatorEnvironment(binary));
        runs.back()->start(binary, q);
    }
    QStringList text;
    for (auto &r : runs) {
        if (!r->waitForFinished(15000)) {
            r->kill();
            r->waitForFinished(1000);
        }
        text << QString::fromUtf8(r->readAllStandardOutput()).remove('\r');
    }
    auto l = QSharedPointer<Lemu>::create();
    l->binary = binary;
    l->version = text[0].section('\n', 0, 0).remove("QEMU emulator version ").trimmed();
    l->isLemu = text[1].contains("\n-mcp ");

    QHash<QString, QString> described;
    static const QRegularExpression twoColumns("^(\\S+)\\s{2,}(.*)$|^(\\S+) (.*)$");
    for (const QString &line : text[2].split('\n').mid(1)) {
        const auto m = twoColumns.match(line);
        if (m.hasMatch())
            described[m.captured(1) + m.captured(3)] = (m.captured(2) + m.captured(4)).trimmed();
    }
    QString category;
    static const QRegularExpression field("(name|bus|desc) \"([^\"]*)\"|bus ([^,]+)");
    for (const QString &line : text[3].split('\n')) {
        if (line.endsWith(" devices:"))
            category = line.chopped(9);
        else if (line.startsWith("name ")) {
            Device d;
            d.category = category;
            for (auto it = field.globalMatch(line); it.hasNext();) {
                const auto m = it.next();
                if (m.captured(1) == "name") d.name = m.captured(2);
                else if (m.captured(1) == "desc") d.description = m.captured(2);
                else if (d.bus.isEmpty()) d.bus = m.captured(2) + m.captured(3);
            }
            l->devices << d;
        }
    }
    for (const QString &line : text[4].split('\n'))
        if (!line.isEmpty() && !line.contains(' '))
            l->displays << line.trimmed();
    l->dataDirs = text[5].split('\n', Qt::SkipEmptyParts);
    // a binary copied out of its build finds no firmware by itself
    for (const char *d : {"qemu-data", "pc-bios"}) {
        const QString p = fi.absolutePath() + '/' + QLatin1String(d);
        if (QFileInfo(p).isDir()) {
            l->launchArgs << "-L" << p;
            l->dataDirs << p;
        }
    }
    for (const QString &line : text[6].split('\n', Qt::SkipEmptyParts))
        l->vgas << line.section(' ', 0, 0);
    for (const QString &line : text[7].split('\n', Qt::SkipEmptyParts))
        if (!line.contains(' '))                // after a title
            l->netdevs << line;

    QString e;
    const auto r = askQmp(binary, {{{"execute", "query-machines"}},
                                   {{"execute", "qom-list-types"}, {"arguments", QJsonObject{{"implements", "cpu"}}}}}, &e);
    for (const QJsonValue &v : r[0]["return"].toArray()) {
        const QJsonObject o = v.toObject();
        Machine m{o["name"].toString(), o["alias"].toString(), described.value(o["name"].toString()),
                  o["cpu-max"].toInt(1), o["is-default"].toBool()};
        if (m.name == "sun4u" && l->isLemu)     // which sun4u it is, next to the Ultra 2
            m.description = "Sun Ultra 5 (sun4u, PCI)";
        if (m.name != "none")
            l->machines << m;
    }
    if (l->machines.isEmpty()) {
        if (error)
            *error = e.isEmpty() ? QCoreApplication::translate("Lemu", "%1 lists no machines").arg(binary) : e;
        return {};
    }
    std::sort(l->machines.begin(), l->machines.end(),
              [](const Machine &a, const Machine &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
    static const QRegularExpression cpuSuffix("-[a-z0-9_]+-cpu$");
    for (const QJsonValue &v : r[1]["return"].toArray()) {
        const QString n = v.toObject()["name"].toString();
        if (n.contains(cpuSuffix))
            l->cpus << QString(n).remove(cpuSuffix);
    }
    l->cpus.removeDuplicates();
    l->cpus.sort(Qt::CaseInsensitive);
    known[key] = l;
    return l;
}

const Machine *Lemu::machine(const QString &name) const
{
    for (const Machine &m : machines)
        if (m.name == name || (!m.alias.isEmpty() && m.alias == name))
            return &m;
    return nullptr;
}

QList<Property> Lemu::machineProperties(const QString &name)
{
    const Machine *m = machine(name);
    if (!m)
        return {};
    const QString key = m->name + "-machine";
    if (!cache.contains(key)) {
        const auto ask = [](const QString &t) {
            return QJsonObject{{"execute", "qom-list-properties"}, {"arguments", QJsonObject{{"typename", t}}}};
        };
        const auto r = askQmp(binary, {ask(key), ask("none-machine")});
        QSet<QString> common;
        for (const Property &p : properties(r[1]))
            common << p.name;
        // Every machine takes these two, but few do anything with them.
        static const QRegularExpression usb("^(pc|microvm|g3beige|realview|versatile)");
        QList<Property> own;
        for (Property p : properties(r[0])) {
            const bool isUsb = p.name == "usb" || p.name == "usb1";
            if (isUsb && p.def.isEmpty())
                p.def = "off";
            if (p.name == "usb")
                p.description = QCoreApplication::translate("Lemu", "USB controller. Some older systems need it off, or keyboard and mouse do not work");
            if (!common.contains(p.name) || p.name == "graphics" || (isUsb && usb.match(m->name).hasMatch()))
                own << p;
        }
        cache[key] = own;
    }
    return cache[key];
}

QList<Property> Lemu::deviceProperties(const QString &device)
{
    if (!cache.contains(device))
        cache[device] = properties(askQmp(binary, {{{"execute", "device-list-properties"},
                                                    {"arguments", QJsonObject{{"typename", device}}}}})[0]);
    return cache[device];
}

QStringList directAccels(const QString &binary)
{
    static QHash<QString, QStringList> known;
    const QFileInfo fi(binary);
    const QString key = fi.canonicalFilePath() + '@' + QString::number(fi.lastModified().toMSecsSinceEpoch());
    if (binary.isEmpty() || !fi.isExecutable())
        return {};
    if (!known.contains(key)) {
        QProcess p;
        p.setProcessEnvironment(emulatorEnvironment(binary));
        p.start(binary, {"-accel", "help"});
        if (!p.waitForFinished(15000)) {
            p.kill();
            p.waitForFinished(1000);
        }
        QStringList l;
        for (const QString &line : QString::fromUtf8(p.readAllStandardOutput()).remove('\r').split('\n'))
            if (OptionList::directAccels().contains(line.trimmed()))
                l << line.trimmed();
        known[key] = l;
    }
    QStringList l = known[key];
    if (!QFileInfo("/dev/kvm").isWritable())        // may change while this runs
        l.removeAll("kvm");
    return l;
}

QString thisPlatform()
{
#if defined(Q_OS_MACOS)
    const QString os = "macos";
#elif defined(Q_OS_WIN)
    const QString os = "windows";
#else
    const QString os = "linux";
#endif
    const QString cpu = QSysInfo::currentCpuArchitecture();
    return os + '-' + (os == "linux" && cpu == "arm64" ? "aarch64" : cpu);
}

static QStringList places(const QString &folder)
{
    return {folder, folder + "/build", folder + "/bin/" + thisPlatform(), folder + "/bin"};
}

QString Emulators::tool(const QString &name, const QString &nextTo) const
{
    if (!nextTo.isEmpty()) {
        const QFileInfo f(QFileInfo(nextTo).absolutePath() + '/' + name + exe);
        if (f.isExecutable())
            return f.filePath();
    }
    return all(name).value(0);
}

// The folders themselves first: they were chosen by hand.
QStringList Emulators::everywhere() const
{
    QStringList l;
    for (const QString &f : folders)
        l << places(f);
    for (const QString &f : folders)
        for (const QString &sub : QDir(f).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            l << places(f + '/' + sub);
#ifdef Q_OS_WIN
    l << places(QDir::cleanPath(QCoreApplication::applicationDirPath() + "/../lemu"));     // installed side by side
#endif
    l.removeDuplicates();
    return l;
}

QStringList Emulators::all(const QString &name) const
{
    QStringList l;
    for (const QString &p : everywhere())
        if (const QFileInfo f(p + '/' + name + exe); f.isFile() && f.isExecutable())
            l << f.absoluteFilePath();
    if (const QString p = QStandardPaths::findExecutable(name); !p.isEmpty())
        l << p;
    return l;
}

QString Emulators::find(const QString &arch, const QString &machine) const
{
    const QStringList l = all("qemu-system-" + arch);
    if (!machine.isEmpty() && l.size() > 1)
        for (const QString &bin : l)
            if (const auto q = Lemu::probe(bin); q && q->machine(machine))
                return bin;
    return l.value(0);
}

QString Emulators::findDirect(const QString &arch, const QString &machine, const QString &accel) const
{
    if (arch != "i386" && arch != "x86_64")
        return {};
    const auto normal = Lemu::probe(find(arch, machine));
    QStringList l = all("qemu-system-" + arch);
    if (arch == "i386")
        l << all("qemu-system-x86_64");
    for (const QString &bin : l) {
        const QStringList a = directAccels(bin);
        if (accel.isEmpty() ? a.isEmpty() : !a.contains(accel))
            continue;
        const auto q = Lemu::probe(bin);
        if (q && q->machine(machine) && (!normal || q->isLemu == normal->isLemu))
            return bin;
    }
    return {};
}

bool Emulators::has(const QString &arch, const QString &machine) const
{
    const auto l = Lemu::probe(find(arch, machine));
    return l && (machine.isEmpty() || l->machine(machine));
}

QString Emulators::vgaBios() const
{
    QStringList where;
    for (const QString &f : folders)
        where << places(f);
    for (const QString &a : arches())
        where << QFileInfo(find(a)).canonicalPath();
    for (const QString &w : where)
        for (const char *d : {"/qemu-data", "/pc-bios", "/../pc-bios", "/../share/qemu"})
            if (const QFileInfo f(w + QLatin1String(d) + "/vgabios.bin"); f.isFile())
                return f.absoluteFilePath();
    return {};
}

QStringList Emulators::arches() const
{
    QSet<QString> s;
    QStringList where = QString::fromLocal8Bit(qgetenv("PATH")).split(QDir::listSeparator(), Qt::SkipEmptyParts);
    where << everywhere();
    static const QRegularExpression re("^qemu-system-([a-z0-9_]+)(\\.exe)?$");
    for (const QString &w : where)
        for (const QString &n : QDir(w).entryList({"qemu-system-*"}, QDir::Files | QDir::Executable))
            if (const auto m = re.match(n); m.hasMatch() && !(m.hasCaptured(2) && m.captured(1).endsWith('w')))    // the ones without a console
                s << m.captured(1);
    QStringList l(s.begin(), s.end());
    l.sort();
    return l;
}
