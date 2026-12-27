// SPDX-License-Identifier: GPL-2.0-or-later
#include "options.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonValue>
#include <QRegularExpression>
#include <QSet>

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

// Machines where lemu makes a -drive without if= a SCSI disk.
static bool scsiByDefault(const QString &arch, const QString &machine)
{
    static const QRegularExpression m68k("^(next|macii|q800|hp|atari-tt)"), ppc("^(40p|bebox|pseries|rs6k)"),
        mips("^(magnum|pica61|rm200)");
    return arch == "hppa" || arch == "ia64" || arch == "sparc" || machine == "ultra2"
        || (arch == "m68k" && m68k.match(machine).hasMatch())
        || (arch == "ppc" && ppc.match(machine).hasMatch()) || (arch.startsWith("mips") && mips.match(machine).hasMatch());
}

QList<DriveInfo> OptionList::drives(const QString &arch) const
{
    QList<DriveInfo> out;
    QSet<QString> nvramIds;
    QHash<QString, int> users;
    const bool usual = scsiByDefault(arch, Props(value("M")).type());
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
        {"hda", {FileRef::Disk, "IDE 0:0"}}, {"hdb", {FileRef::Disk, "IDE 0:1"}},
        {"hdc", {FileRef::Disk, "IDE 1:0"}}, {"hdd", {FileRef::Disk, "IDE 1:1"}},
        {"cdrom", {FileRef::Cdrom, {}}}, {"fda", {FileRef::Floppy, "A"}}, {"fdb", {FileRef::Floppy, "B"}},
        {"mtdblock", {FileRef::Nvram, {}}}, {"pflash", {FileRef::Firmware, {}}}};
    for (int i = 0; i < size(); ++i) {
        const Option &o = at(i);
        DriveInfo d;
        d.drive = i;
        if (shorthand.contains(o.name)) {
            d.role = shorthand[o.name].first;
            d.place = shorthand[o.name].second;
            d.file = o.value;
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
        d.scsi = d.device >= 0 ? t.startsWith("scsi-") : bus == "scsi" || (bus.isEmpty() && usual);
        const Props &w = d.device < 0 ? p : dev;
        if (w.has("scsi-id"))
            d.place = "SCSI " + w.get("scsi-id");
        else if (t.startsWith("ide-"))
            d.place = QString("IDE %1:%2").arg(w.get("bus", "ide.0").section('.', -1), w.get("unit", "0"));
        else if (d.device < 0 && !bus.isEmpty() && bus != "none") {
            d.place = bus.toUpper();
            const QString n = w.has("unit") ? w.get("unit") : w.get("index");
            if (!n.isEmpty())
                d.place += ' ' + n;
        } else if (d.device >= 0)
            d.place = t;
        else if (p.has("index"))
            d.place = p.get("index");
        out << d;
    }
    return out;
}

static bool isRemoteName(const QString &f)      // nbd:, fat:, json: - not a file here
{
    static const QRegularExpression re("^[a-z][a-z0-9+.-]+:");
    return re.match(f).hasMatch();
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

int OptionList::freeScsiId(bool fromTop) const
{
    QSet<int> used{7};                          // 7 is the controller's own
    for (const Option &o : *this) {
        const Props p(o.value);
        if (o.name == "device" && p.has("scsi-id"))
            used << p.get("scsi-id").toInt();
        else if (o.name == "drive" && p.get("if") == "scsi")
            used << (p.has("unit") ? p.get("unit") : p.get("index")).toInt();
    }
    for (int n = 0; n < 7; ++n) {
        const int id = fromTop ? 6 - n : n;
        if (!used.contains(id))
            return id;
    }
    return -1;
}

int OptionList::addDisk(const QString &file, const QString &format)
{
    const QList<DriveInfo> all = drives();
    const DriveInfo *model = nullptr;
    for (const DriveInfo &d : all)
        if (d.role == FileRef::Disk && at(d.drive).name == "drive")
            model = &d;
    Props drive;
    drive.set("file", file);
    if (!format.isEmpty())
        drive.set("format", format);

    if (!model) {                               // the machine's usual disk interface
        int index = 0;
        for (const DriveInfo &d : all)
            if (d.role == FileRef::Disk || d.role == FileRef::Cdrom)
                ++index;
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
            const int n = freeScsiId(false);
            if (n < 0)
                return -1;
            dev.set("scsi-id", QString::number(n));
        } else if (dev.type().startsWith("ide-")) {
            QSet<QString> used;
            for (const DriveInfo &d : all)
                used << d.place;
            QString place;
            for (const char *s : {"0:0", "0:1", "1:0", "1:1"})
                if (place.isEmpty() && !used.contains(QString("IDE ") + s))
                    place = s;
            if (place.isEmpty())
                return -1;
            dev.set("bus", "ide." + place.left(1));
            dev.set("unit", place.right(1));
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
    if (like.has("bus"))
        drive.set("bus", like.get("bus"));
    int n = 0;
    if (bus == "scsi")
        n = freeScsiId(false);
    else {
        QSet<int> used;
        for (const DriveInfo &d : all) {
            const Props p(at(d.drive).value);
            if (d.device < 0 && p.get("if") == bus)
                used << (p.has("unit") ? p.get("unit") : p.get("index", "0")).toInt();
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

bool OptionList::nextDiskIsScsi(const QString &arch) const
{
    OptionList with = *this;
    const int n = with.addDisk("new", {});
    for (const DriveInfo &d : with.drives(arch))
        if (n >= 0 && d.drive == n)
            return d.scsi;
    return false;
}

int OptionList::addCdrom(const QString &file, const OptionList &recipe)
{
    const int at0 = size();
    if (!recipe.isEmpty()) {                    // the CD drive its lemu recipe uses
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
        return at0;
    }
    Props drive;
    if (!file.isEmpty())
        drive.set("file", file);
    if (!file.isEmpty())
        drive.set("format", "raw");
    drive.set("media", "cdrom");
    drive.set("readonly", "on");
    for (const DriveInfo &d : drives()) {
        if (d.role != FileRef::Disk || at(d.drive).name != "drive")
            continue;
        const Props like(at(d.drive).value);
        const Props dev(d.device < 0 ? QString() : at(d.device).value);
        if (like.get("if") == "scsi" || dev.type().startsWith("scsi-")) {
            const int n = freeScsiId(true);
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
    for (const DriveInfo &d : drives())
        if (d.role == FileRef::Disk || d.role == FileRef::Cdrom) {
            if (d.place.startsWith("IDE ") && d.place.contains(':'))
                used << d.place.mid(4, 1).toInt() * 2 + d.place.right(1).toInt();
            else
                used << d.place.section(' ', -1).toInt();
        }
    int n = 2;
    while (used.contains(n))
        ++n;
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
