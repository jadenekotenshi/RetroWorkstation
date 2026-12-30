// SPDX-License-Identifier: GPL-2.0-or-later
#include "engine.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTcpServer>

namespace {
QString tr(const char *s) { return QCoreApplication::translate("Engine", s); }

bool isSgi(const Vm &v) { return v.arch == "mips64" && (v.machine().isEmpty() || v.machine() == "indy"); }
bool isDec(const Vm &v)
{
    return v.arch == "alpha" && (v.machine().isEmpty() || v.machine() == "es40" || v.machine() == "jensen");
}
bool isNext(const Vm &v) { return v.arch == "m68k" && (v.machine().startsWith("next-")); }

int megabytes(const Vm &v)
{
    const QString m = Props(v.options.value("m")).items.value(0).bare ? Props(v.options.value("m")).type()
                                                                     : Props(v.options.value("m")).get("size");
    static const QRegularExpression re("^(\\d+)([kKmMgG]?)");
    const auto x = re.match(m);
    const int n = x.captured(1).toInt();
    const QString unit = x.captured(2).toUpper();
    return unit == "G" ? n * 1024 : unit == "K" ? n / 1024 : n;
}

// Every disk and CD with a SCSI number the machine can have.
struct Target { DriveInfo drive; int id; };
QList<Target> targets(const Vm &v, int lowest, int highest)
{
    QList<Target> out;
    QSet<int> used;
    for (const DriveInfo &d : v.options.drives(v.arch)) {
        if (d.role != FileRef::Disk && d.role != FileRef::Cdrom)
            continue;
        int id = d.bus == DriveInfo::Ide ? d.channel * 2 + d.unit : d.unit;
        if (!d.fixed || id < lowest || id > highest || used.contains(id)) {
            id = lowest;
            if (d.role == FileRef::Cdrom && highest >= 4)
                id = 4;
            for (int n = 0; used.contains(id) && n <= highest; ++n)
                id = lowest + n;
        }
        if (used.contains(id))
            continue;
        used << id;
        out << Target{d, id};
    }
    return out;
}

const QString plainVga = "es40-vgabios.bin";              // a copy of lemu's, in the VM's folder

QString firmware(const Vm &v, const QString &path)      // absolute if it is there
{
    const QString p = v.path(path);
    return !path.isEmpty() && QFileInfo(p).isFile() ? p : QString();
}

QString machineProp(const Vm &v, const QString &key) { return Props(v.options.value("M")).get(key); }

// Values are typed by people: numbers, switches and anything already quoted
// go in as they are, the rest as text.
QString literal(const QString &value, const char *on, const char *off, bool toml)
{
    if (value == "on" || value == "true")
        return on;
    if (value == "off" || value == "false")
        return off;
    static const QRegularExpression plain("^([+-]?\\d+(\\.\\d+)?|\".*\"|\\[.*\\])$");
    if (plain.match(value).hasMatch())
        return value;
    QString s = value;
    if (toml)
        s.replace('\\', "\\\\").replace('"', "\\\"");
    else
        s.replace('"', "\"\"");
    return '"' + s + '"';
}
QString toml(const QString &v) { return literal(v, "true", "false", true); }
QString tomlText(QString v) { return '"' + v.replace('\\', "\\\\").replace('"', "\\\"") + '"'; }

// ---- IRIS

struct Sgi { const char *profile, *name; const char *graphics; };
const Sgi sgi[] = {{"indy_ip24", "SGI Indy (IP24)", "newport"}, {"indigo2_ip22", "SGI Indigo2 (IP22)", "newport"},
                   {"indigo2_ip28", "SGI Indigo2 IMPACT (IP28)", "impact"}, {"o2_ip32", "SGI O2 (IP32)", ""},
                   {"octane_ip30", "SGI Octane (IP30)", "impact"}, {"origin200_ip29", "SGI Origin 200 (IP29)", ""},
                   {"origin2000_ip27", "SGI Origin 2000 (IP27)", ""}, {"onyx2_ip27", "SGI Onyx2 (IP27)", ""},
                   {"fuel_ip34", "SGI Fuel (IP34)", "vpro"}, {"tezro_ip53", "SGI Tezro (IP53)", "vpro"},
                   {"origin3200_ip35", "SGI Origin 3200 (IP35)", ""}, {"onyx3000_ip35", "SGI Onyx 3000 (IP35)", "kona"}};

QString profile(const Vm &v) { return v.settings.get("machine.profile", "indy_ip24"); }

QList<int> bankSizes(const QString &p)          // largest first
{
    if (p == "octane_ip30") return {2048, 1024, 512, 256, 128, 64};
    if (p == "origin200_ip29" || p == "origin2000_ip27" || p == "onyx2_ip27") return {512, 256, 128, 64};
    if (p == "o2_ip32") return {256, 128, 64, 32};
    if (p == "indigo2_ip28") return {512, 256, 128, 64, 32, 16, 8};
    if (p == "fuel_ip34") return {256};
    if (p == "tezro_ip53") return {1024, 512};
    if (p == "origin3200_ip35" || p == "onyx3000_ip35") return {512, 256};
    return {128, 64, 32, 16, 8};
}

QList<int> fill(int mb, const QList<int> &sizes, int banks)
{
    QList<int> out;
    int cap = sizes.first();                    // never a larger bank after a smaller one
    for (int b = 0; b < banks; ++b) {
        int pick = 0;
        for (int s : sizes)
            if (s <= mb && s <= cap) {
                pick = s;
                break;
            }
        out << pick;
        mb -= pick;
        cap = pick ? pick : cap;
    }
    if (!out.first())
        out[0] = sizes.last();
    return out;
}

QByteArray irisConfig(const Vm &v, int port)
{
    using Table = QList<std::pair<QString, QString>>;
    QMap<QString, Table> tables;                // "" sorts first, as TOML needs
    const auto set = [&](const QString &where, const QString &key, const QString &value) {
        Table &t = tables[where];
        for (auto &i : t)
            if (i.first == key) {
                i.second = value;
                return;
            }
        t << std::pair{key, value};
    };
    const QString p = profile(v);
    set("", "nvram", tomlText("iris-nvram.bin"));
    if (p.startsWith("indigo2"))
        set("", "nveeprom", tomlText("iris-nveeprom.bin"));
    if (p == "octane_ip30" || p.startsWith("origin") || p.startsWith("onyx") || p == "fuel_ip34" || p == "tezro_ip53")
        set("machine", "flash", tomlText("iris-flash.bin"));
    if (port)
        set("", "monitor_port", QString::number(port));
    if (const int mb = megabytes(v)) {
        QStringList l;
        for (int b : fill(mb, bankSizes(p), p == "fuel_ip34" ? 2 : p == "tezro_ip53" || p.endsWith("ip35") ? 8 : 4))
            l << QString::number(b);
        set("", "banks", '[' + l.join(", ") + ']');
    }
    set("machine", "profile", tomlText(p));
    const QString cpu = v.options.value("cpu").toLower();
    if ((p == "indy_ip24" || p == "indigo2_ip22") && (cpu == "r5000" || cpu == "r4400"))
        set("machine", "cpu", tomlText(cpu));

    QList<Table> devices;
    for (const Target &t : targets(v, 1, 7)) {
        const bool cd = t.drive.role == FileRef::Cdrom;
        // an Octane looks for discs on the outside bus only
        const QString bus = cd && p == "octane_ip30" ? "scsi1" : "scsi0";
        Table d{{"type", tomlText(cd ? "cdrom" : "hdd")}, {"at", tomlText(QString("%1/t%2").arg(bus).arg(t.id))}};
        if (!t.drive.file.isEmpty())
            d << std::pair{QString("path"), tomlText(v.path(t.drive.file))};
        else if (!cd)
            continue;
        devices << d;
    }
    const QList<NetInfo> nics = v.options.nics();
    QStringList forwards;
    if (nics.isEmpty() && !v.machine().isEmpty())
        devices << Table{{"type", tomlText("none")}, {"at", tomlText("ethernet")}};
    else {
        const NetInfo n = nics.value(0);
        Table d{{"type", tomlText("net")}, {"at", tomlText("ethernet")}};
        const Props net(n.backend < 0 ? QString() : v.options[n.backend].value);
        d << std::pair{QString("backend"),
                       tomlText(n.type == "vmnet-bridged" ? "pcap:" + net.get("ifname", "en0") : QString("nat"))};
        const QString mac = v.settings.get("mac", n.mac);
        if (!mac.isEmpty())
            d << std::pair{QString("mac"), tomlText(mac)};
        devices << d;
        static const QRegularExpression fwd("^(tcp|udp|):([^:]*):(\\d+)-([^:]*):(\\d+)$");
        for (const Props::Item &i : net.items)
            if (const auto m = fwd.match(i.value); i.key == "hostfwd" && m.hasMatch()) {
                const QString from = m.captured(2);
                forwards << QString("[[port_forward]]\nproto = \"%1\"\nhost_port = %2\nguest_port = %3\nbind = \"%4\"\n")
                                .arg(m.captured(1).isEmpty() ? "tcp" : m.captured(1), m.captured(3), m.captured(5),
                                     from == "127.0.0.1" || from == "localhost" ? "localhost" : "any");
            }
    }
    for (const Props::Item &i : v.settings.items) {
        if (i.key == "mac")
            continue;
        if (i.key == "graphics") {              // "vpro v12", "newport", "none"
            const QString type = i.value.section(' ', 0, 0), model = i.value.section(' ', 1, 1);
            Table d{{"type", tomlText(type)}};
            if (!model.isEmpty())
                d << std::pair{QString("model"), tomlText(model)};
            if (type == "none")
                d << std::pair{QString("at"), tomlText("graphics")};
            devices << d;
        } else
            set(i.key.contains('.') ? i.key.section('.', 0, -2) : QString(), i.key.section('.', -1), toml(i.value));
    }

    QString out = "# Written by RetroWorkstation at each start: change the VM there.\n";
    for (auto t = tables.begin(); t != tables.end(); ++t) {
        if (!t.key().isEmpty())
            out += "\n[" + t.key() + "]\n";
        for (const auto &[k, val] : t.value())
            out += k + " = " + val + '\n';
    }
    for (const Table &d : devices) {
        out += "\n[[devices]]\n";
        for (const auto &[k, val] : d)
            out += k + " = " + val + '\n';
    }
    for (const QString &f : forwards)
        out += '\n' + f;
    return out.toUtf8();
}

// ---- es40

struct Node {
    QString kind;
    QList<std::pair<QString, QString>> values;
    QList<std::pair<QString, Node>> parts;
    Node &part(const QString &name, const QString &kind = {})
    {
        for (auto &p : parts)
            if (p.first == name) {
                if (!kind.isEmpty())
                    p.second.kind = kind;
                return p.second;
            }
        parts << std::pair{name, Node{kind, {}, {}}};
        return parts.last().second;
    }
    void set(const QString &key, const QString &value)
    {
        for (auto &v : values)
            if (v.first == key) {
                v.second = value;
                return;
            }
        values << std::pair{key, value};
    }
    void text(const QString &key, QString v) { set(key, '"' + v.replace('"', "\"\"") + '"'); }
    QString write(const QString &name, const QString &in = {}) const
    {
        QString s = in + name + " = " + kind + "\n" + in + "{\n";
        for (const auto &[k, v] : values)
            s += in + "  " + k + " = " + v + ";\n";
        for (const auto &[k, p] : parts)
            s += p.write(k, in + "  ");
        return s + in + "}\n";
    }
};

QString es40Machine(const Vm &v)
{
    return v.settings.get("class", v.machine() == "jensen" ? "jensen" : "clipper");
}

QByteArray es40Config(const Vm &v, int port)
{
    const QString machine = es40Machine(v);
    const bool jensen = machine == "jensen", clipper = machine == "clipper";
    Node gui{"sdl", {}, {}}, sys{machine, {}, {}};
    int bits = 24;                              // a power of two, not more than asked
    const int mb = megabytes(v) ? megabytes(v) : jensen ? 128 : clipper ? 1024 : 64;
    while ((2 << (bits - 20)) <= mb && bits < (jensen ? 27 : clipper ? 35 : 30))
        ++bits;
    if (clipper)
        bits = qMax(bits, 26);
    sys.set("memory.bits", QString::number(bits));
    if (port)
        sys.set("qmp.port", QString::number(port));
    sys.text("rom.toy", v.path("es40-toy.rom"));
    const QString cpu = clipper ? "ev68cb" : "ev4";
    const int cpus = clipper ? qBound(1, Props(v.options.value("smp")).type().toInt(), 4) : 1;
    for (int n = 0; n < cpus; ++n)
        sys.part("cpu" + QString::number(n), cpu);

    QStringList flash;
    for (const DriveInfo &d : v.options.drives())
        if (Props(v.options[d.drive].value).get("if") == "pflash")
            flash << d.file;
    if (jensen) {
        for (int n = 0; n < flash.size() && n < 2; ++n)
            if (const QString f = firmware(v, flash[n]); !f.isEmpty()) {
                const QString key = "rom.flash" + QString::number(n);
                sys.text(key, f);
                if (QFileInfo(f).size() == 1 << 20)     // changes go beside it, never into it
                    sys.text(key + ".nvram", v.path(QString("es40-feprom%1.nvram").arg(n)));
            }
    } else if (clipper) {
        sys.text("rom.srm", v.path(v.options.value("bios").isEmpty() ? "cl67srmrom.exe" : v.options.value("bios")));
        sys.text("rom.flash", v.path("es40-flash.rom"));
        sys.text("rom.dpr", v.path("es40-dpr.rom"));
        sys.part("pci0.7", "ali").set("vga_console", "true");
        sys.part("pci0.15", "ali_ide");
        sys.part("pci0.17", "ali_pmu");
        sys.part("pci0.19", "ali_usb");
    }

    QString video = machineProp(v, "s3-romfile");
    for (const Option &o : v.options)
        if (const Props d(o.value); o.name == "device" && d.type() == "s3-trio64")
            video = d.get("romfile");
    if (const QString f = firmware(v, video); !f.isEmpty() && (jensen || clipper))
        sys.part(jensen ? "isa0.1" : "pci0.2", jensen ? "number9_gxe" : "s3").text("rom", f);
    else if (const QString plain = firmware(v, plainVga); clipper && !video.isEmpty() && !plain.isEmpty())
        sys.part("pci0.2", "vga").text("rom", plain);      // the S3 stays dark with this BIOS

    Node &scsi = clipper ? sys.part("pci0.3", "sym53c810") : jensen ? sys.part("isa0.2", "aha1742")
               : machine == "ruby" ? sys.part("kdm70", "kdm70") : sys.part("scsi0", "tcds");
    for (const Target &t : targets(v, 0, 6)) {
        const bool cd = t.drive.role == FileRef::Cdrom;
        if (t.drive.file.isEmpty() && !cd)
            continue;
        Node &d = scsi.part("disk0." + QString::number(t.id), "file");
        if (!t.drive.file.isEmpty())
            d.text("file", v.path(t.drive.file));
        d.set("read_only", cd ? "true" : "false");
        d.set("cdrom", cd ? "true" : "false");
    }
    if (clipper) {
        int n = 0;
        for (const DriveInfo &d : v.options.drives())
            if (d.role == FileRef::Floppy && n < 2) {
                Node &f = sys.part("fdc0", "floppy").part("disk0." + QString::number(n++), "file");
                if (!d.file.isEmpty())
                    f.text("file", v.path(d.file));
            }
    }
    const QList<NetInfo> nics = v.options.nics();
    if (!nics.isEmpty() && machine != "ruby") {
        const NetInfo &n = nics.first();
        const Props net(v.options[n.backend].value);
        Node &card = clipper ? sys.part("pci0.4", "dec21143") : jensen ? sys.part("isa0.3", "de422")
                                                                       : sys.part("onboard.net0", "lance");
        if (n.type == "vmnet-bridged") {
            card.text("type", "vmnet");
            card.text("adapter", net.get("ifname", "en0"));
        } else {
            card.text("type", "slirp");
            if (net.has("net")) {
                card.text("network", net.get("net"));
                if (net.has("host"))
                    card.text("gateway", net.get("host"));
            }
        }
        if (!n.mac.isEmpty())
            card.text("mac", QString(n.mac).replace(':', '-'));
    }

    // "cpu0/idle_detect", "gui/video.linear"; "pci1.1/class" puts a card in.
    for (const Props::Item &i : v.settings.items) {
        if (i.key == "class")
            continue;
        Node *n = &sys;
        QStringList path = i.key.split('/');
        const QString key = path.takeLast();
        if (path.value(0) == "gui") {
            n = &gui;
            path.removeFirst();
        }
        for (const QString &s : path) {
            n = &n->part(s);
            if (n->kind.isEmpty())
                n->kind = s.startsWith("serial") ? "serial" : s.startsWith("cpu") ? cpu : s.startsWith("disk") ? "file" : "none";
            if (n->kind == "serial" && n->values.isEmpty()) {
                n->text("listen_address", "127.0.0.1");
                n->set("wait_for_connection", "false");
            }
        }
        if (key == "class")                     // "gui/class = null": no window
            n->kind = i.value;
        else
            n->set(key, literal(i.value, "true", "false", false));
    }
    return ("// Written by RetroWorkstation at each start: change the VM there.\n" + gui.write("gui") + sys.write("sys0")).toUtf8();
}

// ---- Previous

QByteArray previousConfig(const Vm &v, const QByteArray &before)
{
    const QString m = v.machine();
    const bool turbo = m.contains("turbo"), colour = m.endsWith("color"), station = m.contains("station"),
               first = m == "next-computer";
    // What is set in Previous's own dialogs stays, except what the VM decides.
    QStringList order;
    QMap<QString, QList<std::pair<QString, QString>>> file;
    QString section;
    const auto set = [&](const QString &where, const QString &key, const QString &value) {
        if (!order.contains(where))
            order << where;
        for (auto &i : file[where])
            if (i.first == key) {
                i.second = value;
                return;
            }
        file[where] << std::pair{key, value};
    };
    for (const QString &line : QString::fromUtf8(before).split('\n')) {
        if (line.startsWith('['))
            section = line.trimmed().mid(1).chopped(1);
        else if (!section.isEmpty() && line.contains('='))
            set(section, line.section('=', 0, 0).trimmed(), line.section('=', 1).trimmed());
    }
    const auto yes = [](bool b) { return QString(b ? "TRUE" : "FALSE"); };
    set("ConfigDialog", "bShowConfigDialogAtStartup", "FALSE");
    set("System", "nMachineType", first ? "0" : station ? "2" : "1");
    set("System", "bColor", yes(colour));
    set("System", "bTurbo", yes(turbo));
    set("System", "bNBIC", yes(!station));
    set("System", "bADB", yes(turbo));
    set("System", "nSCSI", yes(!first));
    set("System", "nRTC", yes(turbo));
    set("System", "nCpuLevel", first ? "3" : "4");
    set("System", "nCpuFreq", turbo ? "33" : "25");
    set("System", "n_FPUType", first ? "68882" : "68040");
    set("System", "nDSPType", "2");
    set("System", "bDSPMemoryExpansion", yes(!first));
    set("System", "bMMU", "TRUE");
    const int banks = station && !turbo && !colour ? 2 : 4;
    const QList<int> sizes = turbo ? QList<int>{32, 8, 2} : colour ? QList<int>{8, 2} : QList<int>{16, 4, 1};
    const int mb = megabytes(v) ? megabytes(v) : sizes.first() * banks;
    QList<int> bank = fill(mb, sizes, banks);
    while (bank.size() < 4)
        bank << 0;
    for (int n = 0; n < 4; ++n)
        set("Memory", "nMemoryBankSize" + QString::number(n), QString::number(bank[n]));
    set("Boot", "nBootDevice", "1");
    if (const QString rom = firmware(v, v.options.value("bios")); !rom.isEmpty())
        set("ROM", first ? "szRom030FileName" : turbo ? "szRomTurboFileName" : "szRom040FileName", rom);

    for (int n = 0; n < 7; ++n) {
        const QString i = QString::number(n);
        set("HardDisk", "szImageName" + i, "/");
        set("HardDisk", "nDeviceType" + i, "0");
        set("HardDisk", "bDiskInserted" + i, "FALSE");
        set("HardDisk", "bWriteProtected" + i, "FALSE");
    }
    for (const Target &t : targets(v, 0, 6)) {
        const QString i = QString::number(t.id);
        const bool cd = t.drive.role == FileRef::Cdrom;
        if (t.drive.file.isEmpty() && !cd)
            continue;
        set("HardDisk", "nDeviceType" + i, cd ? "2" : "1");
        set("HardDisk", "bDiskInserted" + i, yes(!t.drive.file.isEmpty()));
        set("HardDisk", "bWriteProtected" + i, yes(cd));
        if (!t.drive.file.isEmpty())
            set("HardDisk", "szImageName" + i, v.path(t.drive.file));
    }
    int floppies = 0;
    for (const DriveInfo &d : v.options.drives())
        if (d.role == FileRef::Floppy && floppies < 2) {
            const QString i = QString::number(floppies++);
            set("Floppy", "bDriveConnected" + i, "TRUE");
            set("Floppy", "bDiskInserted" + i, yes(!d.file.isEmpty()));
            set("Floppy", "szImageName" + i, d.file.isEmpty() ? "/" : v.path(d.file));
        }
    const QList<NetInfo> nics = v.options.nics();
    set("Ethernet", "bEthernetConnected", yes(!nics.isEmpty()));
    set("Ethernet", "bTwistedPair", yes(!first));
    if (!nics.isEmpty()) {
        const NetInfo &n = nics.first();
        const bool bridged = n.type == "vmnet-bridged";
        set("Ethernet", "nHostInterface", bridged ? "1" : "0");
        if (bridged)
            set("Ethernet", "szInterfaceName", Props(v.options[n.backend].value).get("ifname", "en0"));
        const QStringList mac = n.mac.split(':');
        set("ROM", "bUseCustomMac", yes(mac.size() == 6));
        for (int b = 0; b < 6 && mac.size() == 6; ++b)
            set("ROM", "nRomCustomMac" + QString::number(b), QString::number(mac[b].toInt(nullptr, 16)));
    }
    for (const Props::Item &i : v.settings.items)
        set(i.key.section('.', 0, 0), i.key.section('.', 1),
            i.value == "on" || i.value == "true" ? "TRUE" : i.value == "off" || i.value == "false" ? "FALSE" : i.value);

    QString out;
    for (const QString &s : order) {
        out += '[' + s + "]\n";
        for (const auto &[k, val] : file[s])
            out += k + " = " + val + '\n';
        out += '\n';
    }
    return out.toUtf8();
}

int freePort()
{
    QTcpServer s;
    return s.listen(QHostAddress::LocalHost) ? s.serverPort() : 0;
}
}

QStringList Engine::choices(const Vm &vm)
{
    QStringList l;
    if (!vm.machine().isEmpty())
        l << QString();
    if (isSgi(vm))
        l << "iris";
    if (isDec(vm))
        l << "es40";
    if (isNext(vm))
        l << "previous";
    return l;
}

QString Engine::suggested(const Vm &vm, const Emulators &emus)
{
    const QStringList l = choices(vm);
    for (const QString &e : l)
        if ((e == "iris" || e == "es40") && !find(e, emus).isEmpty())
            return e;
    return l.value(0);
}

QString Engine::label(const QString &e)
{
    return e == "iris" ? "IRIS" : e == "es40" ? "es40" : e == "previous" ? "Previous" : "lemu";
}

QString Engine::home(const QString &e)
{
    return e == "iris" ? "https://github.com/techomancer/iris" : e == "es40" ? "https://github.com/ES40-Emu/es40"
         : e == "previous" ? "https://sourceforge.net/projects/previous/" : "https://github.com/tenox7/lemu";
}

QString Engine::find(const QString &e, const Emulators &emus)
{
    // as installed, or in a build or source folder; newer kinds of build first
    static const QHash<QString, QStringList> names{
        {"iris", {"iris", "target/release/iris"}},
        {"es40", {"build/es40", "es40", "src/es40"}},
        {"previous", {"Previous.app/Contents/MacOS/Previous", "build/src/Previous.app/Contents/MacOS/Previous",
                      "trunk/build/src/Previous.app/Contents/MacOS/Previous", "build/src/previous", "build/src/Previous",
                      "trunk/build/src/previous", "trunk/build/src/Previous", "previous", "Previous"}}};
    QStringList places;
    for (const QString &f : emus.folders) {
        places << f;
        for (const QString &sub : QDir(f).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            places << f + '/' + sub;
    }
#ifdef Q_OS_MACOS
    places << "/Applications" << QDir::homePath() + "/Applications";
    const QString exe;
#elif defined(Q_OS_WIN)
    const QString exe = ".exe";
#else
    const QString exe;
#endif
    for (const QString &p : places)
        for (const QString &n : names.value(e))
            if (const QFileInfo f(p + '/' + n + exe); f.isFile() && f.isExecutable())
                return f.absoluteFilePath();
    for (const QString &n : names.value(e))
        if (!n.contains('/'))
            if (const QString f = QStandardPaths::findExecutable(n); !f.isEmpty())
                return f;
    return {};
}

QString Engine::program(const Vm &vm, const Emulators &emus)
{
    // relative ones came with the VM
    if (vm.engine.isEmpty()) {
        if (!vm.emulator.isEmpty())
            return vm.path(vm.emulator);
        const QString accel = vm.options.direct();
        const QString p = accel.isEmpty() ? QString() : emus.findDirect(vm.arch, vm.machine(), accel);
        return p.isEmpty() ? emus.find(vm.arch, vm.machine()) : p;
    }
    return vm.engineProgram.isEmpty() ? find(vm.engine, emus) : vm.path(vm.engineProgram);
}

QString Engine::version(const QString &e, const QString &program)
{
    if (e == "previous") {
        QFile f(QFileInfo(program).absolutePath() + "/../Info.plist");
        static const QRegularExpression re("CFBundleShortVersionString</key>\\s*<string>([^<]+)");
        return f.open(QIODevice::ReadOnly) ? re.match(QString::fromUtf8(f.readAll())).captured(1) : QString();
    }
    QProcess p;
    p.setProcessEnvironment(emulatorEnvironment(program));
    p.start(program, {"--version"});
    if (!p.waitForFinished(3000)) {
        p.kill();
        p.waitForFinished(500);
        return {};
    }
    static const QRegularExpression re("(?:ES40|iris) (\\S+)");
    return re.match(QString::fromUtf8(p.readAllStandardOutput())).captured(1);
}

QString Engine::machineName(const Vm &v)
{
    if (v.engine == "iris") {
        for (const Sgi &s : sgi)
            if (profile(v) == s.profile)
                return s.name;
        return profile(v);
    }
    if (v.engine == "es40") {
        static const QHash<QString, QString> names{
            {"clipper", "AlphaServer ES40"}, {"jensen", "DECpc AXP 150 (Jensen)"}, {"pelican", "DEC 3000 Model 300"},
            {"sandpiper", "DEC 3000 Model 400"}, {"flamingo", "DEC 3000 Model 500"}, {"ruby", "DEC 7000/10000 AXP"}};
        return names.value(es40Machine(v), es40Machine(v));
    }
    if (v.engine == "previous") {
        const QString m = v.machine();
        return m == "next-computer" ? "NeXT Computer" : QString(m.contains("station") ? "NeXTstation" : "NeXTcube") +
               (m.contains("turbo") ? " Turbo" : "") + (m.endsWith("color") ? " Color" : "");
    }
    return v.machine();
}

QList<Property> Engine::settings(const Vm &v)
{
    if (v.engine == "iris") {
        QStringList profiles;
        for (const Sgi &s : sgi)
            profiles << s.profile;
        const QString p = profile(v);
        const QStringList cpus = p == "octane_ip30" ? QStringList{"r10000", "r12000", "r14000"}
                               : p == "o2_ip32" ? QStringList{"r5000", "r10000", "r12000"}
                               : p == "indigo2_ip28" ? QStringList{"r10000"}
                               : p == "fuel_ip34" ? QStringList{"r14000"}
                               : p == "tezro_ip53" ? QStringList{"r16000_700", "r16000_800", "r16000_900", "r16000_1000"}
                               : p.contains("ip24") || p.contains("ip22") ? QStringList{"r4400", "r5000"} : QStringList{"r10000", "r12000"};
        return {{"machine.profile", "str", tr("Which SGI it is"), "indy_ip24", profiles},
                {"machine.cpu", "str", tr("Processor"), {}, cpus},
                {"machine.cpus", "int", tr("Number of processors, on machines that take several"), "1", {}},
                {"graphics", "str", tr("Graphics board and model. Boards only fit some machines"), {},
                 {"newport", "express xz", "express elan", "express extreme", "impact solid", "impact high", "impact max",
                  "vpro v6", "vpro v8", "vpro v10", "vpro v12", "kona ir2", "kona ir3", "none"}},
                {"scale", "int", tr("Window size: 1 to 4"), "1", {}},
                {"no_audio", "bool", tr("No sound"), "off", {}},
                {"headless", "bool", tr("No window: use the serial console on port 8881"), "off", {}},
                {"nat_subnet", "str", tr("Private network; the guest is .2 and the way out .1"), "192.168.0.0/24", {}},
                {"nfs.shared_dir", "str", tr("Folder to share: mount 192.168.0.1:/ in IRIX"), {}, {}},
                {"rtc_offset.years", "int", tr("Shift the clock, eg -28"), "0", {}},
                {"clock.fixed_mhz", "int", tr("Timer speed, for guests that need another one"), {}, {}},
                {"jitv2.threads", "int", tr("Compiler threads, in builds with jitv2"), {}, {}},
                {"prom", "str", tr("Another PROM file. IRIS has one built in for each machine"), {}, {}}};
    }
    if (v.engine == "es40")
        return {{"class", "str", tr("Which Alpha it is. The DEC 3000 and 7000 need ROM files of their own"),
                 v.machine() == "jensen" ? "jensen" : "clipper",
                 {"clipper", "jensen", "pelican", "sandpiper", "flamingo", "ruby"}},
                {"cpu0/idle_detect", "str", tr("Sleep while this system idles, to spare your computer"), "off",
                 {"off", "vms", "tru64", "netbsd"}},
                {"cpu0/speed", "str", tr("Processor speed the guest is told, eg 500M"), {}, {}},
                {"time", "str", tr("Start with this date, eg 1997-05-01"), {}, {}},
                {"exit_on_pal_halt", "bool", tr("Turn off when the guest halts"), "off", {}},
                {"serial0/port", "int", tr("Serial console on this telnet port"), {}, {}},
                {"gui/video.scale_ratio", "int", tr("Window size: 1 to 8, 0 follows the screen"), "0", {}},
                {"gui/video.linear", "bool", tr("Smooth scaling"), "on", {}},
                {"gui/mouse.speed", "str", tr("Mouse speed, 0.1 to 10"), "1.0", {}},
                {"pci1.1/class", "str", tr("Sound card, on an ES40"), {}, {"es1370", "es1371"}},
                {"rom.srom", "str", tr("Processor boot ROM, for machines that need one"), {}, {}},
                {"rom.flash0", "str", tr("Console ROM in the first socket"), {}, {}},
                {"rom.flash2", "str", tr("Console ROM in the third socket (DEC 3000)"), {}, {}}};
    if (v.engine == "previous")
        return {{"System.nCpuFreq", "int", tr("Processor speed in MHz; 40 on a Turbo is the Nitro board"), v.machine().contains("turbo") ? "33" : "25",
                 {"16", "20", "25", "33", "40"}},
                {"System.bRealtime", "bool", tr("Run in step with real time"), "off", {}},
                {"Dimension.bEnabled0", "bool", tr("NeXTdimension board, in a cube"), "off", {}},
                {"Boot.nBootDevice", "int", tr("0 ROM monitor, 1 SCSI disk, 2 network, 3 optical, 4 floppy"), "1", {"0", "1", "2", "3", "4"}},
                {"Boot.bVerbose", "bool", tr("Show the boot messages"), "on", {}},
                {"Sound.bEnableSound", "bool", tr("Sound"), "on", {}},
                {"Sound.bEnableMicrophone", "bool", tr("Microphone"), "on", {}},
                {"Screen.bFullScreen", "bool", tr("Full screen"), "off", {}},
                {"Screen.bShowStatusbar", "bool", tr("Status bar under the picture"), "on", {}},
                {"Keyboard.bSwapCmdAlt", "bool", tr("Swap Command and Alternate"), "off", {}},
                {"Mouse.bEnableAutoGrab", "bool", tr("Take the mouse when you click in the window"), "on", {}},
                {"Ethernet.szNFSPathName0", "str", tr("Folder to share with the guest over NFS"), {}, {}},
                {"Ethernet.bNetworkTime", "bool", tr("Offer a time server"), "off", {}}};
    return {};
}

QString Engine::about(const Vm &v)
{
    if (v.engine == "iris")
        return tr("Disks, CDs, memory and network come from the other pages. IRIS brings its own PROMs. "
                  "Change discs in its window with Ctrl+F12. Forwarded ports go to the guest at 192.168.0.2.");
    if (v.engine == "es40")
        return tr("Disks, CDs, memory, ROMs and network come from the other pages. es40 has no port forwarding, "
                  "and its memory is always a power of two. Without an S3 BIOS an ES40 gets a plain VGA card, with "
                  "standard VGA modes only.");
    if (v.engine == "previous")
        return tr("Machine, disks, CDs, memory and network come from the other pages. Previous brings its own ROMs. "
                  "Press F12 in its window to change discs. The guest's telnet is always on port 42323.");
    return {};
}

bool Engine::uses(const Vm &v, const FileRef &f)
{
    if (!f.required)
        return false;
    const bool media = f.role == FileRef::Disk || f.role == FileRef::Cdrom;
    if (v.engine.isEmpty())
        return true;
    if (v.engine == "iris")
        return media;
    if (v.engine == "previous")
        return media || f.role == FileRef::Floppy;
    if (f.role == FileRef::Firmware)            // an ES40 makes its own flash; a Jensen boots from it
        return es40Machine(v) == "jensen" || v.options[f.option].name != "drive";
    return media || f.role == FileRef::Floppy;
}

bool Engine::replaceable(const Vm &v, const FileRef &f)
{
    return v.engine == "es40" && es40Machine(v) == "clipper" && f.role == FileRef::Firmware
        && Props(v.options[f.option].value).type() == "s3-trio64";
}

bool Engine::readsQcow2(const QString &e) { return e.isEmpty() || e == "es40"; }

QList<DriveInfo> Engine::toConvert(const Vm &v)
{
    QList<DriveInfo> out;
    if (v.engine.isEmpty())
        return out;
    for (const DriveInfo &d : v.options.drives()) {
        if (d.role != FileRef::Disk || d.file.isEmpty())
            continue;
        const QString f = detectFormat(v.path(d.file));
        if (!f.isEmpty() && f != "raw" && !(f == "qcow2" && readsQcow2(v.engine)))
            out << d;
    }
    return out;
}

QString Engine::configFile(const Vm &v)
{
    return v.engine == "iris" ? v.path("iris.toml") : v.engine == "es40" ? v.path("es40.cfg")
         : v.engine == "previous" ? v.path("previous/.previous/previous.cfg") : QString();
}

QByteArray Engine::config(const Vm &v, int port, const QByteArray &before)
{
    return v.engine == "iris" ? irisConfig(v, port) : v.engine == "es40" ? es40Config(v, port)
         : v.engine == "previous" ? previousConfig(v, before) : QByteArray();
}

bool Engine::prepare(const Vm &v, const QString &program, Launch *out, QString *error)
{
    out->program = program;
    out->label = label(v.engine);
    if (v.engine.isEmpty()) {
        out->qmpSocket = true;
        out->args = v.arguments();
        out->environment["SDL_MOUSE_FOCUS_CLICKTHROUGH"] = "1";     // as lemu's kits do
        return true;
    }
    if (v.options.find("snapshot") >= 0) {      // it would write to the disks after all
        *error = tr("This VM has lemu's -snapshot option, which keeps its disks unchanged. %1 has nothing like it and would "
                    "write to them. Choose lemu under Emulator, or remove the option there first.").arg(out->label);
        return false;
    }
    for (const FileRef &f : v.options.files(v.arch))
        if (replaceable(v, f) && firmware(v, f.path).isEmpty() && firmware(v, plainVga).isEmpty()
            && !QFile::copy(out->vgaBios, v.path(plainVga))) {
            *error = tr("The graphics card needs a BIOS: either a real S3 Trio64 one as %1, or the free one that comes with "
                        "lemu. For that, add a lemu folder in Settings.").arg(v.path(f.path));
            return false;
        }
    const QString file = configFile(v);
    QDir().mkpath(QFileInfo(file).path());
    QByteArray before;
    if (QFile f(file); f.open(QIODevice::ReadOnly))
        before = f.readAll();
    const int port = v.engine == "previous" ? 0 : freePort();
    QSaveFile f(file);
    const QByteArray text = config(v, port, before);
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
        *error = file + ": " + f.errorString();
        return false;
    }
    if (v.engine == "iris")
        out->args = QStringList{"--config", file};
    else if (v.engine == "es40") {
        out->args = QStringList{file};
        out->qmpPort = port;
    } else {
        // It takes no arguments: its config file is found through the home folder.
        out->environment["HOME"] = v.path("previous");
        if (qEnvironmentVariableIsEmpty("XAUTHORITY"))
            if (const QString x = QDir::homePath() + "/.Xauthority"; QFileInfo::exists(x))
                out->environment["XAUTHORITY"] = x;
    }
    return true;
}
