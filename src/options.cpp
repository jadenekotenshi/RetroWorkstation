// SPDX-License-Identifier: GPL-2.0-or-later
#include "options.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>

Props::Props(const QString &text)
{
    if (text.isEmpty())
        return;
    QStringList parts{QString()};
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] != ',')
            parts.last() += text[i];
        else if (i + 1 < text.size() && text[i + 1] == ',') {
            parts.last() += ',';
            ++i;
        } else
            parts << QString();
    }
    for (const QString &p : parts) {
        const int eq = p.indexOf('=');
        items << (eq < 0 ? Item{p, {}, true} : Item{p.left(eq), p.mid(eq + 1), false});
    }
}

QString Props::toString() const
{
    QStringList out;
    for (const Item &i : items) {
        QString s = i.bare ? i.key : i.key + '=' + i.value;
        out << s.replace(',', ",,");
    }
    return out.join(',');
}

bool Props::has(const QString &key) const
{
    for (const Item &i : items)
        if (!i.bare && i.key == key)
            return true;
    return false;
}

QString Props::get(const QString &key, const QString &def) const
{
    for (int n = items.size() - 1; n >= 0; --n)     // the last one wins, as in lemu
        if (!items[n].bare && items[n].key == key)
            return items[n].value;
    return def;
}

void Props::set(const QString &key, const QString &value)
{
    for (int n = items.size() - 1; n >= 0; --n)
        if (!items[n].bare && items[n].key == key) {
            items[n].value = value;
            return;
        }
    items << Item{key, value, false};
}

void Props::remove(const QString &key)
{
    items.removeIf([&](const Item &i) { return !i.bare && i.key == key; });
}

QString Props::type() const
{
    if (!items.isEmpty() && items.first().bare)
        return items.first().key;
    for (const char *k : {"driver", "type"})
        if (has(QLatin1String(k)))
            return get(QLatin1String(k));
    return {};
}

void Props::setType(const QString &type)
{
    if (!items.isEmpty() && items.first().bare)
        items.first().key = type;
    else {
        remove("driver");
        remove("type");
        items.prepend(Item{type, {}, true});
    }
}

// Fills in what is not named as lemu does: cores first, then sockets.
CpuLayout::CpuLayout(const QString &smp)
{
    const Props p(smp);
    const auto number = [&](const char *k) { return qMax(0, p.get(QLatin1String(k)).toInt()); };
    count = p.type().isEmpty() ? number("cpus") : qMax(0, p.type().toInt());
    sockets = number("sockets");
    cores = number("cores");
    threads = number("threads");
    given = sockets || cores || threads;
    for (const char *k : {"drawers", "books", "dies", "clusters", "modules"})
        others *= qMax(1, number(k));
    const int all = qMax(number("maxcpus"), count);
    const auto rest = [&](int a, int b) { return qMax(1, all / (a * b * others)); };
    if (!cores) {
        sockets = qMax(1, sockets);
        threads = qMax(1, threads);
        cores = rest(sockets, threads);
    } else if (!sockets) {
        threads = qMax(1, threads);
        sockets = rest(cores, threads);
    } else if (!threads)
        threads = rest(sockets, cores);
    if (!count && given)
        count = number("maxcpus") ? number("maxcpus") : total();
}

QString CpuLayout::text() const
{
    if (!count)
        return {};
    if (!given)
        return QString::number(count);
    const auto some = [](int n, const QString &one, const QString &many) { return QString::number(n) + ' ' + (n == 1 ? one : many); };
    return QCoreApplication::translate("CpuLayout", "%1 (%2, %3 in each, %4 per core)")
        .arg(QString::number(count), some(sockets, QCoreApplication::translate("CpuLayout", "socket"), QCoreApplication::translate("CpuLayout", "sockets")),
             some(cores, QCoreApplication::translate("CpuLayout", "core"), QCoreApplication::translate("CpuLayout", "cores")),
             some(threads, QCoreApplication::translate("CpuLayout", "thread"), QCoreApplication::translate("CpuLayout", "threads")));
}

QString CpuLayout::withCount(const QString &smp, int count)
{
    if (count <= 0)
        return {};
    Props p(smp);
    if (p.has("cpus"))
        p.set("cpus", QString::number(count));
    else
        p.setType(QString::number(count));
    return p.toString();
}

QString CpuLayout::with(const QString &smp, int sockets, int cores, int threads)
{
    Props p(smp);
    p.set("sockets", QString::number(sockets));
    p.set("cores", QString::number(cores));
    p.set("threads", QString::number(threads));
    p.remove("maxcpus");                            // room for CPUs plugged in later: every one is there now
    return withCount(p.toString(), sockets * cores * threads * CpuLayout(smp).others);
}

QString CpuLayout::without(const QString &smp)
{
    Props p(smp);
    const int count = CpuLayout(smp).count;
    for (const char *k : {"sockets", "cores", "threads"})
        p.remove(QLatin1String(k));
    return withCount(p.toString(), count);
}

QString roleName(FileRef::Role role)
{
    switch (role) {
    case FileRef::Disk: return QObject::tr("Hard disk");
    case FileRef::Cdrom: return QObject::tr("CD-ROM");
    case FileRef::Floppy: return QObject::tr("Floppy");
    case FileRef::Nvram: return QObject::tr("NVRAM");
    case FileRef::Firmware: return QObject::tr("Firmware");
    case FileRef::Folder: return QObject::tr("Folder");
    case FileRef::Kernel: return QObject::tr("Kernel");
    }
    return {};
}

OptionList OptionList::fromJson(const QJsonArray &a)
{
    OptionList l;
    for (const QJsonValue &v : a) {
        const QJsonArray p = v.toArray();
        if (p.isEmpty() || p[0].toString().isEmpty())
            continue;
        l << Option{p[0].toString(), p[1].toString(), p.size() > 1 && !p[1].isNull()};
    }
    return l;
}

QJsonArray OptionList::toJson() const
{
    QJsonArray a;
    for (const Option &o : *this)
        a << QJsonArray{o.name, o.hasValue ? QJsonValue(o.value) : QJsonValue()};
    return a;
}

int OptionList::find(const QString &name, int from) const
{
    for (int i = from; i < size(); ++i)
        if (at(i).name == name)
            return i;
    return -1;
}

QString OptionList::value(const QString &name) const
{
    const int i = find(name);
    return i < 0 ? QString() : at(i).value;
}

void OptionList::setValue(const QString &name, const QString &value)
{
    const int i = find(name);
    if (value.isEmpty()) {
        if (i >= 0)
            removeAt(i);
    } else if (i >= 0)
        (*this)[i].value = value;
    else
        insert(name == "M" ? 0 : qMin<int>(size(), find("M") + 1), Option{name, value, true});
}

static bool isDirect(const Option &o)
{
    return o.name == "enable-kvm" || (o.name == "accel" && OptionList::directAccels().contains(Props(o.value).type()));
}

QString OptionList::direct() const
{
    for (const Option &o : *this)
        if (isDirect(o))
            return o.name == "enable-kvm" ? "kvm" : Props(o.value).type();
    return {};
}

void OptionList::setDirect(const QString &accel)
{
    const bool was = removeIf(isDirect) > 0;
    if (accel.isEmpty()) {
        if (was)
            removeIf([](const Option &o) { return o.name == "accel" && o.value == "tcg"; });
        return;
    }
    int at = find("accel");
    if (at < 0) {
        at = qMax(find("M"), find("cpu")) + 1;
        insert(at, {"accel", "tcg"});
    }
    insert(at, {"accel", accel});
}

QStringList OptionList::arguments() const
{
    QStringList out;
    for (const Option &o : *this) {
        out << '-' + o.name;
        if (o.hasValue)
            out << expandClock(o.value);
    }
    return out;
}

// What lemu makes of a -drive without if= on this machine.
static DriveInfo::Bus defaultBus(const QString &arch, const QString &machine, bool cd)
{
    static const QRegularExpression m68k("^(next|macii|q800|hp|atari-?tt|tower32)"), ppc("^(40p|bebox|pseries|rs6k|7006)"),
        mips("^(magnum|pica61|mips-jazz|r3kjazz|rs2030|(sni-)?rm[23]00|indy)"), arm("^(versatile|realview)"),
        ide("^(lisa|macxl|tower1632|stride|malta|fuloong|loongson3|boston|mac99|g3beige|pegasos|amigaone|sam4|clipper)");
    const auto is = [&](const QRegularExpression &re) { return re.match(machine).hasMatch(); };
    if (arch == "ia64")
        return machine == "hp-zx2000" || (cd && (machine == "hp-zx6000" || machine == "hp-i2000")) ? DriveInfo::Ide : DriveInfo::Scsi;
    if (arch == "hppa" || arch == "sparc" || machine == "ultra2" || machine.startsWith("sequent") || (arch == "m68k" && is(m68k))
        || (arch.startsWith("ppc") && is(ppc)) || (arch.startsWith("mips") && is(mips)) || (arch == "arm" && is(arm)))
        return DriveInfo::Scsi;
    if (((arch == "i386" || arch == "x86_64") && machine != "microvm")
        || (arch == "sparc64" && (machine.isEmpty() || machine.startsWith("sun4u"))) || is(ide))
        return DriveInfo::Ide;
    return DriveInfo::Other;
}

// An SGI's SCSI controller has ID 0, all others have 7.
static bool isSgi(const QString &arch, const QString &machine)
{
    return arch.startsWith("mips") && (machine.isEmpty() || machine.startsWith("indy"));
}

static QString placeName(DriveInfo::Bus bus, int channel, int unit)
{
    return bus == DriveInfo::Scsi ? QString("SCSI %1").arg(unit) : QString("IDE %1:%2").arg(channel).arg(unit);
}

const QList<ScsiCard> &ScsiCard::known()
{
    // Which can start a guest was tried with a test disk on lemu's own BIOS.
    static const auto t = [](const char *s) { return QCoreApplication::translate("ScsiCard", s); };
    static const QString starts = ' ' + t("The PC can start from its disks.");
    static const QString later = ' ' + t("The PC's BIOS cannot start from its disks: start from IDE or a floppy.");
    static const QList<ScsiCard> l{
        {-1, "aha154x", {}, t("Adaptec AHA-1540B (ISA)"),
         t("For systems up to the mid-1990s: NeXTSTEP, SVR4, OS/2, early Linux and BSD. The PC can start from its disks "
           "only with the card's own BIOS, which reaches the first 1 GB. It is set to IRQ 9, which no PCI card uses.")},
        {-1, "lsi53c810", {}, t("Symbios 53C810 (PCI)"), t("For systems of the mid-1990s, such as Windows NT 4, Linux and BSD.") + later},
        {-1, "lsi53c875", {}, t("Symbios 53C875 (PCI, Ultra Wide)"), t("For systems of the late 1990s.") + later},
        {-1, "lsi53c895a", {}, t("LSI 53C895A (PCI, Ultra2)"), t("For systems from about 1999: Linux, BSD, Solaris.") + starts},
        {-1, "am53c974", {}, t("AMD Am53C974 PCscsi (PCI)"), t("For systems of the mid-1990s with an AMD PCscsi driver.") + starts},
        {-1, "dc390", {}, t("Tekram DC-390 (PCI)"), t("An Am53C974 with Tekram's settings memory, for Tekram's own drivers.") + starts},
        {-1, "lsi53c1030", {}, t("LSI 53C1030 (PCI, Ultra320)"), t("For systems from about 2002.") + starts},
        {-1, "mptsas1068", {}, t("LSI SAS 1068 (PCI)"), t("For systems from about 2005.") + starts},
        {-1, "megasas", {}, t("LSI MegaRAID SAS 1078 (PCI)"), t("For systems from about 2007.") + starts},
        {-1, "pvscsi", {}, t("VMware PVSCSI (PCI)"), t("For newer systems with VMware drivers.") + starts},
        {-1, "virtio-scsi-pci", {}, t("virtio SCSI (PCI)"), t("Fastest, for newer systems with virtio drivers.") + starts}};
    return l;
}

ScsiCard ScsiCard::find(const QString &type)
{
    const QString name = type == "lsi" ? "lsi53c895a" : type == "virtio-scsi" ? "virtio-scsi-pci" : type;
    for (const ScsiCard &c : known())
        if (c.type == name)
            return c;
    return {};
}

QList<ScsiCard> OptionList::scsiCards() const
{
    QList<ScsiCard> out;
    bool unnamed = false;
    for (int i = 0; i < size(); ++i) {
        const Props p(at(i).value);
        ScsiCard c = at(i).name == "device" ? ScsiCard::find(p.type()) : ScsiCard();
        if (c.type.isEmpty())
            continue;
        const QString id = p.get("id");
        if (id.isEmpty() && unnamed)            // nothing tells its bus from the first one's
            continue;
        unnamed |= id.isEmpty();
        c.option = i;
        c.bus = (id.isEmpty() ? "scsi" : id) + ".0";
        out << c;
    }
    return out;
}

QString OptionList::addScsiCard(const QString &type, const QString &rom)
{
    const QString id = newId("scsi");
    Props p(type);
    p.set("id", id);
    if (type == "aha154x")                      // PCI cards share 10 and 11, where its interrupts get lost
        p.set("irq", "9");
    if (!rom.isEmpty())
        p.set("romfile", rom);
    append({"device", p.toString(), true});
    return id + ".0";
}

bool OptionList::usesBus(const ScsiCard &card, const QString &arch) const
{
    for (const Option &o : *this)
        if (const Props p(o.value); o.name == "device" && (p.has("scsi-id") || p.type().startsWith("scsi-"))
                                        && scsiGroup(p.get("bus"), arch) == card.group())
            return true;
    return false;
}

bool OptionList::hasIde(const QString &arch) const
{
    return defaultBus(arch, Props(value("M")).type(), false) == DriveInfo::Ide;
}

// lemu gives a device without bus= the first one there is.
QString OptionList::scsiGroup(const QString &bus, const QString &arch) const
{
    if (bus.isEmpty() && (arch == "i386" || arch == "x86_64"))
        if (const QList<ScsiCard> l = scsiCards(); !l.isEmpty())
            return l.first().group();
    return bus == "scsi.0" ? QString() : bus;
}

QString OptionList::controller(const QString &group) const
{
    if (!group.isEmpty())
        for (const Option &o : *this)
            if (const Props p(o.value); o.name == "device" && p.has("id")
                                            && (group == p.get("id") || group.startsWith(p.get("id") + '.')))
                return p.type();
    return {};
}

QPair<int, int> OptionList::ideShape(const QString &group) const
{
    static const QRegularExpression one("^(lisa|macxl)"), channel("^(a3|a4|a5|r140|riscpc|bebox|tower)");
    const QString m = Props(value("M")).type();
    if (group.isEmpty() ? m.contains("q35") : controller(group).contains("ahci"))
        return {6, 1};                          // SATA: one drive on each port
    if (group.isEmpty() && one.match(m).hasMatch())
        return {1, 1};
    return {group.isEmpty() && channel.match(m).hasMatch() ? 1 : 2, 2};
}

QList<DriveInfo> OptionList::drives(const QString &arch) const
{
    QList<DriveInfo> out;
    QSet<QString> nvramIds;
    QHash<QString, int> users;
    const QString machine = Props(value("M")).type();
    for (int i = 0; i < size(); ++i) {
        const Option &o = at(i);
        const Props p(o.value);
        if (o.name == "device" && p.has("drive"))
            users[p.get("drive")] = i;
        // -global isa-m48t59.drive=nvram
        if (o.name == "global" && !p.items.isEmpty() && p.items.first().key.endsWith(".drive"))
            nvramIds << p.items.first().value;
    }
    static const QHash<QString, QPair<FileRef::Role, QString>> shorthand{
        {"hda", {FileRef::Disk, "0"}}, {"hdb", {FileRef::Disk, "1"}},
        {"hdc", {FileRef::Disk, "2"}}, {"hdd", {FileRef::Disk, "3"}},
        {"cdrom", {FileRef::Cdrom, "2"}}, {"fda", {FileRef::Floppy, "A"}}, {"fdb", {FileRef::Floppy, "B"}},
        {"mtdblock", {FileRef::Nvram, {}}}, {"pflash", {FileRef::Firmware, {}}}};
    for (int i = 0; i < size(); ++i) {
        const Option &o = at(i);
        DriveInfo d;
        d.drive = i;
        if (shorthand.contains(o.name)) {
            d.role = shorthand[o.name].first;
            d.place = shorthand[o.name].second;
            d.file = o.value;
            if (d.role == FileRef::Disk || d.role == FileRef::Cdrom) {
                d.bus = defaultBus(arch, machine, d.role == FileRef::Cdrom);
                d.scsi = d.bus == DriveInfo::Scsi;
                d.fixed = true;
                const int per = d.bus == DriveInfo::Ide ? ideShape({}).second : 7;
                d.channel = d.place.toInt() / per;
                d.unit = d.place.toInt() % per;
            }
            out << d;
            continue;
        }
        if (o.name != "drive")
            continue;
        const Props p(o.value);
        const QString bus = p.get("if");
        d.id = p.get("id");
        d.file = p.get("file");
        d.format = p.get("format");
        d.device = d.id.isEmpty() ? -1 : users.value(d.id, -1);
        const Props dev(d.device < 0 ? QString() : at(d.device).value);
        const QString t = dev.type();
        if (nvramIds.contains(d.id) && !d.id.isEmpty())
            d.role = FileRef::Nvram;
        else if (p.get("media") == "cdrom" || t.endsWith("-cd") || t.endsWith("cdrom"))
            d.role = FileRef::Cdrom;
        else if (bus == "floppy" || t == "floppy" || t == "swim-drive")
            d.role = FileRef::Floppy;
        else if (bus == "mtd")
            d.role = FileRef::Nvram;
        else if (bus == "pflash")
            d.role = FileRef::Firmware;
        if (d.role == FileRef::Disk || d.role == FileRef::Cdrom) {
            if (d.device >= 0)
                d.bus = t.startsWith("scsi-") ? DriveInfo::Scsi : t.startsWith("ide-") ? DriveInfo::Ide : DriveInfo::Other;
            else
                d.bus = bus == "scsi" ? DriveInfo::Scsi : bus == "ide" ? DriveInfo::Ide
                      : bus.isEmpty() ? defaultBus(arch, machine, d.role == FileRef::Cdrom) : DriveInfo::Other;
        }
        d.scsi = d.bus == DriveInfo::Scsi;
        if (d.bus != DriveInfo::Other && d.device >= 0) {
            const QString on = dev.get("bus");
            if (d.scsi) {
                d.group = scsiGroup(on, arch);
                d.fixed = dev.has("scsi-id");
                d.unit = dev.get("scsi-id", "-1").toInt();
            } else {
                d.group = on.section('.', 0, -2);
                if (d.group == "ide")
                    d.group.clear();
                d.channel = on.isEmpty() ? -1 : on.section('.', -1).toInt();
                d.fixed = dev.has("unit") && !on.isEmpty();
                d.unit = dev.get("unit", "-1").toInt();
            }
        } else if (d.bus != DriveInfo::Other) {
            const int per = d.scsi ? 7 : ideShape({}).second;
            d.channel = p.get("bus", "0").toInt();
            d.unit = p.get("unit", "-1").toInt();
            if (p.has("index")) {
                d.channel = p.get("index").toInt() / per;
                d.unit = p.get("index").toInt() % per;
            }
            d.fixed = d.unit >= 0;
        } else if (p.has("unit") || p.has("index")) {
            d.unit = (p.has("unit") ? p.get("unit") : p.get("index")).toInt();
            d.fixed = true;
        }
        if (d.bus != DriveInfo::Other)
            ;                                   // named below
        else if (d.device < 0 && !bus.isEmpty() && bus != "none") {
            d.place = bus.toUpper();
            const QString n = p.has("unit") ? p.get("unit") : p.get("index");
            if (!n.isEmpty())
                d.place += ' ' + n;
        } else if (d.device >= 0)
            d.place = t;
        else if (p.has("index"))
            d.place = p.get("index");
        out << d;
    }

    // Drives without a position get the first free one: first those the
    // machine makes itself, then each -device.
    const auto busy = [&](const DriveInfo &d, int channel, int unit, int before) {
        for (int i = 0; i < before; ++i)
            if (const DriveInfo &x = out[i]; &x != &d && x.bus == d.bus && x.group == d.group && x.unit == unit
                                             && (d.scsi || x.channel == channel) && (d.device < 0 ? x.device < 0 : true))
                return true;
        return false;
    };
    for (const bool devices : {false, true}) {
        QList<int> order;
        for (int i = 0; i < out.size(); ++i)
            if ((out[i].device >= 0) == devices && out[i].bus != DriveInfo::Other)
                order << i;
        std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return out[a].device < out[b].device; });
        for (const int i : order) {
            DriveInfo &d = out[i];
            if (d.unit < 0) {
                const auto [channels, units] = d.scsi ? qMakePair(1, 7) : ideShape(d.group);
                const int only = d.scsi ? 0 : devices ? d.channel : -1;
                for (int c = qMax(0, only); d.unit < 0 && c < (only < 0 ? channels : only + 1); ++c)
                    for (int u = 0; d.unit < 0 && u < units; ++u)
                        if (!busy(d, c, u, devices ? out.size() : i)) {
                            d.channel = c;
                            d.unit = u;
                        }
            }
            d.channel = qMax(0, d.channel);
        }
    }
    // A numbered legacy SCSI bus beyond the first is a controller of its own.
    for (DriveInfo &d : out) {
        if (d.scsi && d.device < 0 && d.channel > 0)
            d.group = QString::number(d.channel);
        if (d.scsi)
            d.channel = 0;
        if (d.bus != DriveInfo::Other)
            d.place = d.unit < 0 ? QString() : placeName(d.bus, d.channel, d.unit);
        else if (d.device < 0 && at(d.drive).name != "drive" && (d.role == FileRef::Disk || d.role == FileRef::Cdrom))
            d.place.clear();
    }
    return out;
}

QList<Position> OptionList::positions(const DriveInfo &d, const QString &arch, const QString &engine) const
{
    QList<Position> out;
    if (d.bus == DriveInfo::Other)
        return out;
    const auto add = [&](int channel, int unit) {
        out << Position{channel, unit, placeName(d.bus, channel, unit), -1, channel == d.channel && unit == d.unit};
    };
    if (d.bus == DriveInfo::Ide) {
        const auto [channels, units] = ideShape(d.group);
        for (int c = 0; c < channels; ++c)
            for (int u = 0; u < units; ++u)
                add(c, u);
    } else {
        // Controllers with 16 IDs. lemu's -drive if=scsi stops at 6 even there.
        static const QRegularExpression wide("^(virtio-scsi|megasas|pvscsi|spapr-vscsi|isp1|qla1|mptspi|lsi53c1030)");
        const QString machine = Props(value("M")).type();
        const QString card = controller(d.group);
        const bool ids16 = engine.isEmpty() && d.device >= 0
            && (wide.match(card).hasMatch() || (d.group.isEmpty() && machine == "ultra2"));
        for (int id = engine == "iris" || isSgi(arch, machine) ? 1 : 0; id < (ids16 ? 16 : 7); ++id)
            if (id != 7)
                add(0, id);
    }
    const auto here = [](const Position &p) { return p.current; };
    if (d.unit >= 0 && std::none_of(out.begin(), out.end(), here))
        add(d.channel, d.unit);                 // whatever it is, it stays possible
    for (const DriveInfo &x : drives(arch))
        for (Position &p : out)
            if (x.drive != d.drive && x.bus == d.bus && x.group == d.group && x.channel == p.channel && x.unit == p.unit)
                p.taken = x.drive;
    // no swap when the other one cannot have the ID d leaves
    if (d.scsi && d.unit > 6)
        out.removeIf([&](const Position &p) { return p.taken >= 0 && !p.current && at(p.taken).value.contains("if=scsi"); });
    return out;
}

void OptionList::writePosition(int drive, int device, DriveInfo::Bus bus, int channel, int unit)
{
    const bool scsi = bus == DriveInfo::Scsi;
    if (device >= 0) {
        Option &o = (*this)[device];
        Props p(o.value);
        if (scsi)
            p.set("scsi-id", QString::number(unit));
        else {
            const QString on = p.get("bus").section('.', 0, -2);
            p.set("bus", (on.isEmpty() ? "ide" : on) + '.' + QString::number(channel));
            p.set("unit", QString::number(unit));
        }
        o.value = p.toString();
        return;
    }
    Option &o = (*this)[drive];
    Props p(o.name == "drive" ? o.value : QString());
    if (o.name != "drive") {                    // -hda file, -cdrom file
        if (!o.value.isEmpty())
            p.set("file", o.value);
        p.set("media", o.name == "cdrom" ? "cdrom" : "disk");
        if (o.name == "cdrom")
            p.set("readonly", "on");
        o.name = "drive";
        o.hasValue = true;
    }
    if (p.has("unit") || p.has("bus")) {        // lemu takes these or an index, not both
        const bool first = p.get("bus", "0") == "0";
        if (p.has("index") && scsi && first)
            p.set("index", QString::number(unit));
        else {
            p.remove("index");
            if (!scsi)
                p.set("bus", QString::number(channel));
            p.set("unit", QString::number(unit));
        }
    } else
        p.set("index", QString::number(scsi ? unit : channel * ideShape({}).second + unit));
    o.value = p.toString();
}

void OptionList::setPosition(const DriveInfo &d, const Position &to, const QString &arch)
{
    if (d.bus == DriveInfo::Other)
        return;
    for (const DriveInfo &x : drives(arch)) {
        if (x.drive == d.drive)
            writePosition(x.drive, x.device, x.bus, to.channel, to.unit);
        else if (x.bus != d.bus || x.group != d.group || x.unit < 0)
            continue;
        else if (x.channel == to.channel && x.unit == to.unit)
            writePosition(x.drive, x.device, x.bus, d.channel, d.unit);
        else if (!x.fixed)                      // or it would move into the gap
            writePosition(x.drive, x.device, x.bus, x.channel, x.unit);
    }
}

int OptionList::setController(const DriveInfo &d, const QString &on, const QString &arch)
{
    const bool scsi = on != ide;
    DriveInfo there;                            // some new drive on that controller
    there.bus = scsi ? DriveInfo::Scsi : DriveInfo::Ide;
    there.scsi = scsi;
    there.group = scsi ? scsiGroup(on, arch) : QString();
    if (d.bus == DriveInfo::Other)
        return -1;
    if (there.bus == d.bus && there.group == d.group)
        return d.drive;
    there.device = scsi ? 0 : -1;               // so that cards with 16 IDs have them all
    const Position *to = nullptr;
    const QList<Position> places = positions(there, arch);
    for (const Position &p : places) {
        if (p.taken >= 0)
            continue;
        if (scsi && d.scsi && p.unit == d.unit) {
            to = &p;
            break;
        }
        // like new ones: disks from the first ID up, CD drives from 6 down
        if (!to || (scsi && d.role == FileRef::Cdrom && p.unit < 7))
            to = &p;
    }
    if (!to)
        return -1;
    const Position place = *to;
    for (const DriveInfo &x : drives(arch))     // the others stay where they are
        if (x.drive != d.drive && x.bus != DriveInfo::Other && x.unit >= 0 && !x.fixed)
            writePosition(x.drive, x.device, x.bus, x.channel, x.unit);
    if (scsi && d.scsi && d.device >= 0) {
        Props p(at(d.device).value);
        p.set("bus", on);
        p.set("scsi-id", QString::number(place.unit));
        (*this)[d.device].value = p.toString();
        return d.drive;
    }
    writePosition(d.drive, -1, d.bus, qMax(0, d.channel), qMax(0, d.unit));     // -hda becomes -drive
    Props drive(at(d.drive).value);
    const Props old(d.device < 0 ? QString() : at(d.device).value);
    for (const char *k : {"index", "bus", "unit", "if"})
        drive.remove(QLatin1String(k));
    if (scsi) {
        const QString id = d.id.isEmpty() ? newId(d.role == FileRef::Cdrom ? "cd" : "hd") : d.id;
        drive.set("if", "none");
        drive.set("id", id);
        Props dev(d.role == FileRef::Cdrom ? "scsi-cd" : "scsi-hd");
        dev.set("bus", on);
        dev.set("drive", id);
        dev.set("scsi-id", QString::number(place.unit));
        for (const char *k : {"bootindex", "serial"})
            if (old.has(k))
                dev.set(k, old.get(k));
        (*this)[d.drive].value = drive.toString();
        append({"device", dev.toString(), true});       // after its card
    } else {
        drive.set("media", d.role == FileRef::Cdrom ? "cdrom" : "disk");
        drive.set("if", "ide");
        drive.set("index", QString::number(place.channel * ideShape({}).second + place.unit));
        (*this)[d.drive].value = drive.toString();
    }
    if (d.device >= 0)
        removeAt(d.device);
    return d.drive - (d.device >= 0 && d.device < d.drive);
}

static bool isRemoteName(const QString &f)      // nbd:, fat:, json: - not a file here
{
    static const QRegularExpression re("^[a-z][a-z0-9+.-]+:");
    return re.match(f).hasMatch();
}

QByteArray OptionList::newNvram(int size) const
{
    // Sun's OpenBoot of the SS-20 turns its diagnostic switch on when it finds an
    // empty NVRAM, and then starts from the network. This one has its other defaults.
    if (size == 8192 && value("bios") == "ss20-obp-2.25.bin")
        if (QFile f(":/templates/ss20-nvram.bin"); f.open(QIODevice::ReadOnly))
            return f.readAll();
    return QByteArray(size, 0);
}

QList<FileRef> OptionList::files(const QString &arch) const
{
    QList<FileRef> out;
    const auto add = [&](int i, const QString &key, const QString &path, FileRef::Role role, bool required) {
        if (!path.isEmpty() && path != "none" && !isRemoteName(path))
            out << FileRef{i, key, path, role, required, 0};
    };
    for (const DriveInfo &d : drives()) {
        add(d.drive, at(d.drive).name == "drive" ? "file" : QString(), d.file, d.role, true);
        if (d.role != FileRef::Nvram || out.isEmpty() || out.last().option != d.drive)
            continue;
        // sizes the chips in lemu insist on
        const QString chip = [&] {
            for (const Option &o : *this)
                if (o.name == "global" && !d.id.isEmpty() && o.value.endsWith(".drive=" + d.id))
                    return o.value.section('.', 0, 0);
            return QString();
        }();
        if (chip.endsWith("m48t08") || chip.endsWith("m48t59") || arch == "sparc")
            out.last().blankSize = 8192;
        else if (arch == "m68k" && value("M").startsWith("next-"))
            out.last().blankSize = 64;
        else if (arch == "m68k" || arch == "arm")       // Mac PRAM, Archimedes CMOS
            out.last().blankSize = 256;
    }
    for (int i = 0; i < size(); ++i) {
        const Option &o = at(i);
        if (o.name == "bios" || o.name == "option-rom")
            add(i, {}, o.value, FileRef::Firmware, true);
        else if (o.name == "kernel" || o.name == "initrd" || o.name == "dtb")
            add(i, {}, o.value, FileRef::Kernel, true);
        else if (o.name == "L" && o.value != "help")
            add(i, {}, o.value, FileRef::Folder, true);
        else if (o.name == "M" || o.name == "machine" || o.name == "device" || o.name == "global" || o.name == "chardev") {
            const Props p(o.value);
            for (const Props::Item &it : p.items) {
                if (it.bare)
                    continue;
                const QString leaf = it.key.section('.', -1);
                if (leaf.endsWith("romfile") || leaf == "vrom" || leaf.endsWith("-rom"))
                    add(i, it.key, it.value, FileRef::Firmware, true);
                else if ((leaf == "nvram" && o.name != "device") || leaf == "pram" || leaf == "rtc-ram-file" ||
                         (leaf == "filename" && it.key.startsWith("ds1225y")))
                    add(i, it.key, it.value, FileRef::Nvram, false);
                else if (leaf == "nfs-share" || (o.name == "chardev" && leaf == "dir"))
                    add(i, it.key, it.value, FileRef::Folder, true);
            }
        }
    }
    return out;
}

void OptionList::setFile(const FileRef &ref, const QString &path)
{
    Option &o = (*this)[ref.option];
    if (ref.key.isEmpty()) {
        o.value = path;
        return;
    }
    Props p(o.value);
    p.set(ref.key, path);
    o.value = p.toString();
}

void OptionList::setDriveFile(const DriveInfo &d, const QString &file, const QString &format)
{
    Option &o = (*this)[d.drive];
    if (o.name != "drive") {
        o.value = file;
        return;
    }
    Props p(o.value);
    if (file.isEmpty()) {
        p.remove("file");
        p.remove("format");
    } else {
        p.set("file", file);
        if (format.isEmpty())
            p.remove("format");
        else
            p.set("format", format);
    }
    o.value = p.toString();
}

QString OptionList::newId(const QString &stem) const
{
    QSet<QString> used;
    for (const Option &o : *this)
        for (const Props::Item &i : Props(o.value).items)
            if (i.key == "id")
                used << i.value;
    int n = 0;
    while (used.contains(stem + QString::number(n)))
        ++n;
    return stem + QString::number(n);
}

int OptionList::freeScsiId(bool fromTop, const QString &arch, const QString &on) const
{
    QSet<int> used{isSgi(arch, Props(value("M")).type()) ? 0 : 7};    // the controller's own
    for (const Option &o : *this)
        if (const Props p(o.value); o.name == "device" && p.has("scsi-id")
                                        && (on.isEmpty() || scsiGroup(p.get("bus"), arch) == scsiGroup(on, arch)))
            used << p.get("scsi-id").toInt();
    for (const DriveInfo &d : drives(arch))
        if (d.scsi && (on.isEmpty() || d.group == scsiGroup(on, arch)))
            used << d.unit;
    for (int n = 0; n < 7; ++n) {
        const int id = fromTop ? 6 - n : n;
        if (!used.contains(id))
            return id;
    }
    return -1;
}

// Its number as lemu's index= counts, for drives without a controller of their own.
static int legacyIndex(const DriveInfo &d, const Props &p, int perChannel)
{
    if (d.device >= 0)
        return -1;
    if (d.bus == DriveInfo::Other)
        return (p.has("unit") ? p.get("unit") : p.get("index", "0")).toInt();
    return d.scsi ? d.unit : d.channel * perChannel + d.unit;
}

int OptionList::addDisk(const QString &file, const QString &format, const QString &arch, const QString &on)
{
    const QList<DriveInfo> all = drives(arch);
    const DriveInfo *model = nullptr;
    for (const DriveInfo &d : all)
        if (d.role == FileRef::Disk && at(d.drive).name == "drive"
            && (on.isEmpty() || (on == ide ? d.bus == DriveInfo::Ide && d.group.isEmpty()
                                           : d.scsi && d.device >= 0 && d.group == scsiGroup(on, arch))))
            model = &d;
    Props drive;
    drive.set("file", file);
    if (!format.isEmpty())
        drive.set("format", format);

    if (!model && !on.isEmpty() && on != ide) { // the first on this card
        const int n = freeScsiId(false, arch, on);
        if (n < 0)
            return -1;
        const QString id = newId("hd");
        drive.set("if", "none");
        drive.set("id", id);
        append({"drive", drive.toString(), true});
        append({"device", QString("scsi-hd,bus=%1,drive=%2,scsi-id=%3").arg(on, id).arg(n), true});
        return size() - 2;
    }
    if (!model) {                               // the machine's usual disk interface
        QSet<int> used;
        for (const DriveInfo &d : all)
            if (d.role == FileRef::Disk || d.role == FileRef::Cdrom)
                used << (d.bus != DriveInfo::Other && d.group.isEmpty() ? (d.scsi ? d.unit : d.channel * ideShape({}).second + d.unit)
                         : at(d.drive).name == "drive" ? legacyIndex(d, Props(at(d.drive).value), ideShape({}).second)
                                                     : QStringList{"hda", "hdb", "cdrom", "hdd"}.indexOf(at(d.drive).name));
        if (find("hdc") >= 0)
            used << 2;
        int index = 0;
        while (used.contains(index))
            ++index;
        if (hasIde(arch) && index >= ideShape({}).first * ideShape({}).second)
            return -1;
        drive.set("media", "disk");
        drive.set("index", QString::number(index));
        append({"drive", drive.toString(), true});
        return size() - 1;
    }
    const Props like(at(model->drive).value);
    if (model->device >= 0) {
        Props dev(at(model->device).value);
        // belongs to that one disk
        for (const char *k : {"id", "cyls", "heads", "secs", "lcyls", "lheads", "lsecs", "bios-chs-trans",
                              "serial", "wwn", "bootindex"})
            dev.remove(QLatin1String(k));
        const QString id = newId("hd");
        dev.set("drive", id);
        if (dev.has("scsi-id") || dev.type().startsWith("scsi-")) {
            const int n = freeScsiId(false, arch, on);
            if (n < 0)
                return -1;
            dev.set("scsi-id", QString::number(n));
        } else if (dev.type().startsWith("ide-")) {
            const Position *place = nullptr;
            const QList<Position> l = positions(*model, arch);
            for (const Position &p : l)
                if (!place && p.taken < 0 && !p.current)
                    place = &p;
            if (!place)
                return -1;
            dev.set("bus", (model->group.isEmpty() ? "ide" : model->group) + '.' + QString::number(place->channel));
            dev.set("unit", QString::number(place->unit));
        }
        drive.set("if", "none");
        drive.set("id", id);
        append({"drive", drive.toString(), true});
        append({"device", dev.toString(), true});
        return size() - 2;
    }
    const QString bus = like.get("if");
    if (!bus.isEmpty())
        drive.set("if", bus);
    int n = 0;
    if (model->bus == DriveInfo::Ide) {
        const QList<Position> l = positions(*model, arch);
        const auto free = std::find_if(l.begin(), l.end(), [](const Position &p) { return p.taken < 0 && !p.current; });
        if (free == l.end())
            return -1;
        drive.set("index", QString::number(free->channel * ideShape({}).second + free->unit));
        append({"drive", drive.toString(), true});
        return size() - 1;
    }
    if (like.has("bus"))
        drive.set("bus", like.get("bus"));
    if (model->scsi)
        n = freeScsiId(false, arch);
    else {
        QSet<int> used;
        for (const DriveInfo &d : all) {
            const Props p(at(d.drive).value);
            if (d.device < 0 && p.get("if") == bus)
                used << legacyIndex(d, p, 2);
        }
        while (used.contains(n))
            ++n;
    }
    if (n < 0)
        return -1;
    drive.set(like.has("unit") ? "unit" : "index", QString::number(n));
    append({"drive", drive.toString(), true});
    return size() - 1;
}

bool OptionList::nextDiskIsScsi(const QString &arch, const QString &on) const
{
    OptionList with = *this;
    const int n = with.addDisk("new", {}, arch, on);
    for (const DriveInfo &d : with.drives(arch))
        if (n >= 0 && d.drive == n)
            return d.scsi;
    return false;
}

int OptionList::addCdrom(const QString &file, const OptionList &recipe, const QString &arch, const QString &on)
{
    const int at0 = size();
    if (!on.isEmpty() && on != ide) {
        const int n = freeScsiId(true, arch, on);
        if (n < 0)
            return -1;
        const QString id = newId("cd");
        Props p;
        if (!file.isEmpty()) {
            p.set("file", file);
            p.set("format", "raw");
        }
        for (const auto &[k, v] : {std::pair{"media", QString("cdrom")}, {"readonly", "on"}, {"if", "none"}, {"id", id}})
            p.set(k, v);
        append({"drive", p.toString(), true});
        append({"device", QString("scsi-cd,bus=%1,drive=%2,scsi-id=%3").arg(on, id).arg(n), true});
        return at0;
    }
    const QList<DriveInfo> inRecipe = recipe.drives(arch);
    if (!recipe.isEmpty() && (on.isEmpty() || (!inRecipe.isEmpty() && inRecipe.first().bus == DriveInfo::Ide))) {                    // the CD drive its lemu recipe uses
        QString id;
        for (Option o : recipe) {
            Props p(o.value);
            if (o.name == "drive") {
                id = newId("cd");
                if (p.has("id"))
                    p.set("id", id);
                if (file.isEmpty()) {
                    p.remove("file");
                    p.remove("format");
                } else
                    p.set("file", file);
            } else if (p.has("drive"))
                p.set("drive", id);
            o.value = p.toString();
            append(o);
        }
        for (const DriveInfo &d : drives(arch)) {       // its usual place may be taken
            if (d.drive < at0 || d.role != FileRef::Cdrom)
                continue;
            const QList<Position> l = positions(d, arch);
            if (std::none_of(l.begin(), l.end(), [](const Position &p) { return p.current && p.taken >= 0; }))
                break;
            const auto free = std::find_if(l.rbegin(), l.rend(), [](const Position &p) { return p.taken < 0; });
            if (free == l.rend()) {
                resize(at0);
                return -1;
            }
            writePosition(d.drive, d.device, d.bus, free->channel, free->unit);
            break;
        }
        return at0;
    }
    Props drive;
    if (!file.isEmpty())
        drive.set("file", file);
    if (!file.isEmpty())
        drive.set("format", "raw");
    drive.set("media", "cdrom");
    drive.set("readonly", "on");
    for (const DriveInfo &d : drives(arch)) {
        if (on == ide || d.role != FileRef::Disk || at(d.drive).name != "drive")
            continue;
        const Props like(at(d.drive).value);
        const Props dev(d.device < 0 ? QString() : at(d.device).value);
        if ((d.scsi && (d.device >= 0 || like.has("if"))) || dev.type().startsWith("scsi-")) {
            const int n = freeScsiId(true, arch);
            if (n < 0)
                return -1;
            if (d.device < 0) {
                drive.set("if", "scsi");
                if (like.has("bus"))
                    drive.set("bus", like.get("bus"));
                drive.set(like.has("unit") ? "unit" : "index", QString::number(n));
                append({"drive", drive.toString(), true});
                return at0;
            }
            const QString id = newId("cd");
            drive.set("if", "none");
            drive.set("id", id);
            Props cd("scsi-cd");
            if (dev.has("bus"))
                cd.set("bus", dev.get("bus"));
            cd.set("drive", id);
            cd.set("scsi-id", QString::number(n));
            append({"drive", drive.toString(), true});
            append({"device", cd.toString(), true});
            return at0;
        }
    }
    QSet<int> used;                             // machine's usual interface, after the disks
    const DriveInfo::Bus usual = defaultBus(arch, Props(value("M")).type(), true);
    const auto [channels, units] = ideShape({});
    for (const DriveInfo &d : drives(arch))
        if (d.bus == usual && d.group.isEmpty() && (d.role == FileRef::Disk || d.role == FileRef::Cdrom))
            used << (usual == DriveInfo::Scsi ? d.unit : usual == DriveInfo::Ide ? d.channel * units + d.unit
                                              : legacyIndex(d, Props(at(d.drive).value), units));
    const int places = usual == DriveInfo::Scsi ? 7 : usual == DriveInfo::Ide ? channels * units : 1000;
    int n = -1;
    for (int i = 0; n < 0 && i < places; ++i)   // 2 is where lemu's own CD drive is
        if (const int at = (i + 2) % places; !used.contains(at))
            n = at;
    if (n < 0)
        return -1;
    drive.set("index", QString::number(n));
    append({"drive", drive.toString(), true});
    return at0;
}

int OptionList::addFloppy(const QString &file, const QString &format)
{
    QSet<int> used;
    for (const DriveInfo &d : drives())
        if (d.role == FileRef::Floppy)
            used << Props(at(d.drive).value).get("index", "0").toInt();
    const int n = used.contains(0) ? 1 : 0;
    if (used.contains(n))
        return -1;
    Props p;
    p.set("if", "floppy");
    p.set("index", QString::number(n));
    p.set("id", newId("fd"));
    if (!file.isEmpty())
        p.set("file", file);
    if (!file.isEmpty() && !format.isEmpty())
        p.set("format", format);
    append({"drive", p.toString(), true});
    return size() - 1;
}

void OptionList::removeDrive(const DriveInfo &d)
{
    const int hi = qMax(d.drive, d.device), lo = qMin(d.drive, d.device);
    removeAt(hi);
    if (lo >= 0)
        removeAt(lo);
}

QList<NetInfo> OptionList::nics() const
{
    QList<NetInfo> out;
    QHash<QString, int> users;
    for (int i = 0; i < size(); ++i) {
        const Props p(at(i).value);
        if (p.has("netdev") && (at(i).name == "device" || (at(i).name == "net" && p.type() == "nic")))
            users[p.get("netdev")] = i;
    }
    for (int i = 0; i < size(); ++i) {
        const Props p(at(i).value);
        NetInfo n;
        n.backend = i;
        n.type = p.type();
        if (at(i).name == "nic") {
            if (n.type == "none")
                continue;
            n.nic = true;
            n.model = p.get("model");
            n.mac = p.get("mac");
        } else if (at(i).name == "netdev") {
            n.id = p.get("id");
            n.device = users.value(n.id, -1);
            const Props d(n.device < 0 ? QString() : at(n.device).value);
            const bool net = n.device >= 0 && at(n.device).name == "net";
            n.model = net ? d.get("model") : d.type();
            n.mac = d.get(net ? "macaddr" : "mac");
        } else
            continue;
        out << n;
    }
    return out;
}

QString expandClock(const QString &value)
{
    static const QRegularExpression re("\\{(utc)?now-(\\d+)y\\}");
    QString out = value;
    for (auto m = re.match(out); m.hasMatch(); m = re.match(out)) {
        QDateTime t = m.captured(1).isEmpty() ? QDateTime::currentDateTime() : QDateTime::currentDateTimeUtc();
        t = t.addYears(-m.captured(2).toInt());
        out.replace(m.capturedStart(), m.capturedLength(), t.toString("yyyy-MM-ddTHH:mm:ss"));
    }
    return out;
}

QString detectFormat(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QByteArray h = f.read(16);
    if (h.startsWith("QFI\xfb"))
        return "qcow2";
    if (h.startsWith("KDMV"))
        return "vmdk";
    if (h.startsWith("vhdxfile"))
        return "vhdx";
    if (h.startsWith("conectix"))
        return "vpc";
    if (h.startsWith("AARUFRMT") || h.startsWith("DICMFRMT") || h.startsWith("AARUFORMAT"))
        return "aaruformat";
    static const QSet<QString> plain{"img", "raw", "iso", "disk", "dsk", "hda", "bin", "ima", "image", "cdr", "fd"};
    return plain.contains(QFileInfo(path).suffix().toLower()) ? "raw" : QString();
}

QString shellQuote(const QString &arg)
{
    static const QRegularExpression safe("^[A-Za-z0-9_@%+=:,./-]+$");
    if (safe.match(arg).hasMatch())
        return arg;
    return '\'' + QString(arg).replace('\'', "'\\''") + '\'';
}
