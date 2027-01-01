// SPDX-License-Identifier: GPL-2.0-or-later
#include "combos.h"
#include "runner.h"
#include "traffic.h"
#include "engine.h"
#include "exchange.h"
#include "import.h"
#include "vm.h"
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

class TestCore : public QObject {
    Q_OBJECT
    QList<Template> all;
    OptionList of(const char *id) {
        for (const Template &t : all)
            if (t.id == id)
                return t.options;
        qFatal("no template %s", id);
    }
    static DriveInfo at(const OptionList &o, int drive) {
        for (const DriveInfo &d : o.drives())
            if (d.drive == drive)
                return d;
        return {};
    }
private slots:
    // Running the guest on the computer's CPU, with emulation as the second choice.
    void directCpu() {
        OptionList o{{"M", "pc,usb=off"}, {"cpu", "pentium"}, {"m", "64"}};
        const OptionList before = o;
        QVERIFY(o.direct().isEmpty());
        o.setDirect("");
        QVERIFY(o == before);
        o.setDirect("whpx");
        QCOMPARE(o.direct(), "whpx");
        QCOMPARE(o.arguments().join(' '), "-M pc,usb=off -cpu pentium -accel whpx -accel tcg -m 64");
        o.setDirect("kvm");
        QCOMPARE(o.arguments().join(' '), "-M pc,usb=off -cpu pentium -accel kvm -accel tcg -m 64");
        o.setDirect("");
        QVERIFY(o == before);
        OptionList t{{"M", "pc"}, {"accel", "tcg,thread=multi"}};      // a template's own setting stays
        const OptionList own = t;
        t.setDirect("whpx");
        QCOMPARE(t.arguments().join(' '), "-M pc -accel whpx -accel tcg,thread=multi");
        t.setDirect("");
        QVERIFY(t == own);
        OptionList k{{"M", "pc"}, {"enable-kvm", "", false}};
        QCOMPARE(k.direct(), "kvm");
        k.setDirect("");
        QCOMPARE(k.arguments().join(' '), "-M pc");
    }
    void traffic() {
        const auto le = [](std::initializer_list<quint32> l) {
            QByteArray b;
            for (quint32 v : l)
                b.append(reinterpret_cast<const char *>(&v), 4);
            return b;
        };
        const QByteArray head = le({0xa1b2c3d4, 0x00040002, 0, 0, 1, 1});
        const QByteArray all = head + le({5, 6, 1, 1514}) + "x" + head + le({5, 7, 1, 60}) + "y" + le({5, 8, 1, 90});
        for (int step : {1, 7, 1000}) {         // however the pipe cuts it up
            Traffic::Count c;
            QByteArray rest;
            for (qsizetype i = 0; i < all.size(); i += step)
                rest = Traffic::count(rest + all.mid(i, step), &c);
            QCOMPARE(c.packets.load(), 2u);
            QCOMPARE(c.bytes.load(), 1574u);
            QCOMPARE(rest.size(), 16);          // the last one lacks its byte
        }
        QCOMPARE(Runner::networkNames("lance.0: index=0,type=nic,model=lance\r\n \\ n0: index=0,type=user,net=10.0.2.0\r\n"),
                 QStringList{"n0"});
        QCOMPARE(Runner::networkNames("hub 0\r\n \\ hub0port1: #net121: index=0,type=user\r\n \\ hub0port0: pcnet.0: index=0,type=nic\r\n"
                                      "x: index=0,type=nic\r\n \\ net0: index=0,type=vmnet-bridged,ifname=en0\r\n"),
                 (QStringList{"#net121", "net0"}));
    }
    void specialKeys() {
        QCOMPARE(parseKeys(" Ctrl + Alt+F2 "), (QStringList{"ctrl", "alt", "f2"}));
        QCOMPARE(parseKeys("ctrl-alt-del"), (QStringList{"ctrl", "alt", "delete"}));
        QCOMPARE(parseKeys("L1 a"), (QStringList{"stop", "a"}));
        QCOMPARE(parseKeys("Cmd+`"), (QStringList{"meta_l", "grave_accent"}));
        QCOMPARE(parseKeys("ctrl+-"), (QStringList{"ctrl", "minus"}));
        QVERIFY(parseKeys("  ").isEmpty());
        Vm v;
        const auto first = [&](const char *arch, const char *machine) {
            v.arch = arch;
            v.options = {{"M", machine, true}};
            return combos(v).first().keys;
        };
        QCOMPARE(first("sparc", "SS-20"), (QStringList{"stop", "a"}));
        QCOMPARE(first("sparc64", "ultra2,creator=on"), (QStringList{"stop", "a"}));
        QCOMPARE(first("m68k", "next-cube"), (QStringList{"meta_l", "grave_accent"}));
        QCOMPARE(combos(v)[2].keys, QStringList{"f10"});
        first("m68k", "next-station-turbo-color");
        QCOMPARE(combos(v)[2].keys, QStringList{"power"});
        QCOMPARE(first("ppc", "mac99,via=pmu"), (QStringList{"meta_l", "alt", "esc"}));
        QCOMPARE(first("i386", "pc"), (QStringList{"ctrl", "alt", "delete"}));
    }
    void initTestCase() {
        QString e;
        all = loadTemplates(&e);
        QVERIFY2(e.isEmpty(), qPrintable(e));
        QVERIFY(all.size() > 100);
    }
    void commas() {
        const Props p("file=a,,b.iso,media=cdrom");
        QCOMPARE(p.get("file"), "a,b.iso");
        QCOMPARE(p.toString(), "file=a,,b.iso,media=cdrom");
        Props q("scsi-hd,drive=hd0");
        QCOMPARE(q.type(), "scsi-hd");
        q.setType("scsi-cd");
        q.set("drive", "x");
        q.set("scsi-id", "3");
        QCOMPARE(q.toString(), "scsi-cd,drive=x,scsi-id=3");
    }
    void templatesSurviveParsing() {
        for (const Template &t : all) {
            QVERIFY2(!t.arch.isEmpty() && (!t.engine.isEmpty() || t.options.find("M") >= 0), qPrintable(t.id));
            for (const Option &o : t.options)
                if (o.hasValue)
                    QCOMPARE(Props(o.value).toString(), o.value);
            QCOMPARE(OptionList::fromJson(t.options.toJson()), t.options);
        }
    }
    // A file name the wizard does not know about would only show up as an
    // error from lemu, so every one in the templates has to be found.
    void everyFileIsFound() {
        static const QRegularExpression re("\\.(bin|rom|img|raw|nvram|iso|dsk|hda|qcow2|aif|fd|fw)$",
                                           QRegularExpression::CaseInsensitiveOption);
        for (const Template &t : all) {
            QStringList known;
            for (const FileRef &f : t.options.files(t.arch))
                known << f.path;
            for (const Option &o : t.options) {
                QStringList values{o.value};
                for (const Props::Item &i : Props(o.value).items)
                    values << i.value;
                for (const QString &v : values)
                    if (!v.contains(',') && !v.contains('=') && re.match(v).hasMatch())
                        QVERIFY2(known.contains(v), qPrintable(t.id + ": " + v));
            }
        }
    }
    // The settings NeXTSTEP and OPENSTEP hang or lose the mouse without
    void nextstepSettings() {
        int pcs = 0, suns = 0;
        for (const Template &t : all) {
            if (!t.id.startsWith("nextstep/"))
                continue;
            QStringList v;
            for (const Option &o : t.options)
                v << o.value;
            if (t.arch == "i386") {
                ++pcs;
                QVERIFY2(v.contains("i8042.mouse-throttle=on") && v.contains("isa-i8259.cascade-drop=on"), qPrintable(t.id));
            } else if (t.arch == "sparc") {
                ++suns;
                QVERIFY2(v.contains("sysbus-esp.irq-latency-us=250"), qPrintable(t.id));
                QVERIFY2(!v.filter("scsi-hd,scsi-id=3,").isEmpty(), qPrintable(t.id));     // the PROM's disk
            }
        }
        QVERIFY(pcs >= 5 && suns == 4);
    }
    void roles() {
        QHash<QString, FileRef> f;
        const OptionList o = of("sun4m/sol21");
        for (const FileRef &r : o.files("sparc"))
            f[r.path] = r;
        QCOMPARE(f["nvram.bin"].role, FileRef::Nvram);
        QCOMPARE(f["nvram.bin"].blankSize, 8192);
        // Sun's PROM starts from the network on an empty one
        const QByteArray sun = o.newNvram(8192);
        QCOMPARE(sun.size(), 8192);
        QVERIFY(sun.contains("disk net"));
        QCOMPARE(of("next/ns33turbocolor").newNvram(64), QByteArray(64, 0));
        QCOMPARE(f["sol21.qcow2"].role, FileRef::Disk);
        QCOMPARE(f["ss20-obp-2.25.bin"].role, FileRef::Firmware);
        QVERIFY(!of("jensen/osf32c").files("alpha").first().path.isEmpty());
    }
    void scsiDisks() {
        const auto next = [](const char *arch, OptionList o) { return o.nextDiskIsScsi(arch); };
        QVERIFY(next("sparc", {{"M", "SS-20", true}}));
        QVERIFY(next("sparc", {{"M", "SS-20", true}, {"drive", "file=a,if=scsi,bus=0,unit=3", true}}));
        QVERIFY(next("ia64", {{"M", "hp-rx2660", true}, {"drive", "file=a", true}}));
        QVERIFY(next("i386", {{"M", "pc", true}, {"drive", "file=a,if=none,id=hd0", true},
                              {"device", "scsi-hd,scsi-id=0,drive=hd0", true}}));
        QVERIFY(!next("i386", {{"M", "pc", true}}));
        QVERIFY(!next("i386", {{"M", "pc", true}, {"drive", "file=a,if=ide,index=0", true}}));
        QVERIFY(!next("sparc64", {{"M", "sun4u", true}, {"drive", "file=a,if=none,id=hd0", true},
                                  {"device", "ide-hd,bus=ide.0,unit=0,drive=hd0", true}}));
        QVERIFY(!next("m68k", {{"M", "lisa2", true}}));
        QVERIFY(next("sparc64", {{"M", "ultra2", true}}));
    }
    void scsiCards() {
        const auto places = [](const OptionList &o) {
            QStringList l;
            for (const DriveInfo &d : o.drives("i386"))
                l << d.group + '/' + d.place;
            return l.join(", ");
        };
        OptionList o{{"M", "pc", true}, {"drive", "file=a,if=ide,index=0", true}, {"drive", "media=cdrom,index=2", true}};
        QVERIFY(o.hasIde("i386") && o.scsiCards().isEmpty());
        const QString bus = o.addScsiCard("lsi53c810");
        QCOMPARE(bus, "scsi0.0");
        QVERIFY(!o.nextDiskIsScsi("i386") && !o.nextDiskIsScsi("i386", OptionList::ide) && o.nextDiskIsScsi("i386", bus));
        QVERIFY(!o.usesBus(o.scsiCards()[0], "i386"));
        o.addDisk("b", "raw", "i386", bus);
        QCOMPARE(o.last().value, "scsi-hd,bus=scsi0.0,drive=hd0,scsi-id=0");
        QVERIFY(o.usesBus(o.scsiCards()[0], "i386"));
        o.addDisk("c", "raw", "i386", bus);
        o.addCdrom({}, {}, "i386", bus);
        // back to IDE, though the last disk is SCSI
        o.addDisk("d", "raw", "i386", OptionList::ide);
        o.addCdrom({}, {}, "i386", OptionList::ide);
        QCOMPARE(places(o), "/IDE 0:0, /IDE 1:0, scsi0.0/SCSI 0, scsi0.0/SCSI 1, scsi0.0/SCSI 6, /IDE 0:1, /IDE 1:1");
        QCOMPARE(o.addDisk("e", "raw", "i386", OptionList::ide), -1);
        QCOMPARE(o.addCdrom({}, {}, "i386", OptionList::ide), -1);
        // a second card has its own IDs
        const QString two = o.addScsiCard("aha154x", "bios.bin");
        QCOMPARE(o.last().value, "aha154x,id=scsi1,irq=9,romfile=bios.bin");
        for (int i = 0; i < 7; ++i)
            QVERIFY(o.addDisk("f", "raw", "i386", two) >= 0);
        QCOMPARE(o.addDisk("f", "raw", "i386", two), -1);
        QCOMPARE(o.addCdrom({}, {}, "i386", two), -1);
        QVERIFY(o.addDisk("g", "raw", "i386", bus) >= 0);
        // no disk yet on IDE: four places, no more
        OptionList none{{"M", "pc", true}};
        for (int i = 0; i < 4; ++i)
            QVERIFY(none.addDisk("a", "raw", "i386", OptionList::ide) >= 0);
        QCOMPARE(none.addDisk("a", "raw", "i386"), -1);
        // cards without an id, and drives that name no bus
        OptionList plain{{"M", "pc", true}, {"device", "lsi", true}, {"drive", "file=a,if=none,id=a", true},
                         {"device", "scsi-hd,drive=a", true}};
        QCOMPARE(plain.scsiCards().size(), 1);
        QCOMPARE(plain.scsiCards()[0].type, "lsi53c895a");
        plain.addDisk("b", "raw", "i386", plain.scsiCards()[0].bus);
        QCOMPARE(places(plain), "/SCSI 0, /SCSI 1");
        OptionList named{{"M", "pc", true}, {"device", "aha154x,id=s", true}, {"drive", "file=a,if=none,id=a", true},
                         {"device", "scsi-hd,drive=a", true}};
        QCOMPARE(places(named), "s.0/SCSI 0");
        QVERIFY(!OptionList({{"M", "sequent-els", true}}).hasIde("i386") && !OptionList({{"M", "microvm", true}}).hasIde("i386"));
    }
    void cpuLayout() {
        struct { const char *smp; int count; bool given; int sockets, cores, threads; } all[] = {
            {"", 0, false, 1, 1, 1}, {"4", 4, false, 1, 4, 1}, {"cpus=4", 4, false, 1, 4, 1},
            {"2,sockets=2,cores=1", 2, true, 2, 1, 1}, {"4,sockets=2", 4, true, 2, 2, 1}, {"4,cores=2", 4, true, 2, 2, 1},
            {"8,threads=2", 8, true, 1, 4, 2}, {"8,sockets=2,cores=2", 8, true, 2, 2, 2}, {"sockets=2,cores=3", 6, true, 2, 3, 1},
            {"8,sockets=2,dies=2", 8, true, 2, 2, 1}, {"2,maxcpus=4,sockets=4", 2, true, 4, 1, 1}};
        for (const auto &x : all) {
            const CpuLayout c(x.smp);
            QVERIFY2(c.count == x.count && c.given == x.given && c.sockets == x.sockets && c.cores == x.cores && c.threads == x.threads, x.smp);
        }
        QCOMPARE(CpuLayout::with("", 2, 1, 1), "2,sockets=2,cores=1,threads=1");
        QCOMPARE(CpuLayout::with("cpus=2,cores=2", 2, 2, 1), "cpus=4,cores=2,sockets=2,threads=1");
        QCOMPARE(CpuLayout::with("2,maxcpus=4,dies=2", 1, 3, 1), "6,dies=2,sockets=1,cores=3,threads=1");
        QCOMPARE(CpuLayout::without("4,sockets=2,cores=2,threads=1"), "4");
        QCOMPARE(CpuLayout::without("sockets=2,cores=3"), "6");
        QCOMPARE(CpuLayout::withCount("4", 0), QString());
        QCOMPARE(CpuLayout("4,sockets=2,cores=2").text(), "4 (2 sockets, 2 cores in each, 1 thread per core)");
        QCOMPARE(CpuLayout("4").text(), "4");
    }
    void changeController() {
        const auto places = [](const OptionList &o) {
            QStringList l;
            for (const DriveInfo &d : o.drives("i386"))
                l << d.file + '@' + d.group + '/' + d.place;
            return l.join(", ");
        };
        const auto move = [](OptionList &o, const QString &file, const QString &on) {
            for (const DriveInfo &d : o.drives("i386"))
                if (d.file == file) {
                    const int n = o.setController(d, on, "i386");
                    return n >= 0 && Props(o[n].value).get("file") == file;
                }
            return false;
        };
        OptionList o{{"M", "pc", true}, {"hda", "a", true}, {"device", "aha154x,id=x", true}, {"device", "virtio-scsi-pci,id=y", true},
                     {"drive", "file=b,if=none,id=b", true}, {"device", "scsi-hd,drive=b,bus=x.0,scsi-id=2,product=RZ28", true},
                     {"drive", "file=c,if=none,id=c", true}, {"device", "scsi-hd,drive=c,bus=y.0,scsi-id=2", true},
                     {"drive", "file=e,media=cdrom", true}};
        QVERIFY(move(o, "b", "y.0"));                       // 2 is in use there
        QCOMPARE(o[5].value, "scsi-hd,drive=b,bus=y.0,scsi-id=0,product=RZ28");
        QVERIFY(move(o, "c", "x.0"));                       // here it is free
        QCOMPARE(places(o), "a@/IDE 0:0, b@y.0/SCSI 0, c@x.0/SCSI 2, e@/IDE 0:1");
        QVERIFY(move(o, "a", "x.0"));                       // e stays, though 0:0 is free now
        QCOMPARE(places(o), "a@x.0/SCSI 0, b@y.0/SCSI 0, c@x.0/SCSI 2, e@/IDE 0:1");
        QCOMPARE(o.last().value, "scsi-hd,bus=x.0,drive=hd0,scsi-id=0");
        QVERIFY(move(o, "e", "y.0"));
        QCOMPARE(o.last().value, "scsi-cd,bus=y.0,drive=cd0,scsi-id=6");
        const auto size = o.size();
        QVERIFY(move(o, "e", OptionList::ide) && move(o, "b", OptionList::ide));
        QCOMPARE(o.size(), size - 2);
        QCOMPARE(places(o), "a@x.0/SCSI 0, b@/IDE 0:1, c@x.0/SCSI 2, e@/IDE 0:0");
        for (const DriveInfo &d : o.drives("i386"))
            QCOMPARE(d.role, d.file == "e" ? FileRef::Cdrom : FileRef::Disk);
        // full
        while (o.addDisk("f", "raw", "i386", "x.0") >= 0) ;
        const OptionList before = o;
        QVERIFY(!move(o, "b", "x.0"));
        QCOMPARE(o, before);
    }
    void addDiskCopiesTheAttachment() {
        OptionList o = of("jensen/osf32c");                 // -device scsi-hd on a named bus
        const int n = o.addDisk("new.qcow2", "qcow2");
        const DriveInfo d = at(o, n);
        const Props dev(o[d.device].value);
        QCOMPARE(dev.get("bus"), "scsi0.0");
        QCOMPARE(dev.get("product"), "RZ28");
        QCOMPARE(dev.get("scsi-id"), "1");
        QVERIFY(d.id != "hd0");

        o = of("hppa/hpux1020");                            // -drive if=scsi,index=6
        const Props p(o[o.addDisk("b.qcow2", "qcow2")].value);
        QCOMPARE(p.get("if"), "scsi");
        QCOMPARE(p.get("index"), "0");

        o = of("pc/dellunix");                              // -device ide-hd with a geometry
        const Props ide(o[at(o, o.addDisk("c.img", "raw")).device].value);
        QCOMPARE(ide.get("unit"), "1");
        QVERIFY(!ide.has("cyls"));
    }
    void scsiIdsRunOut() {
        OptionList o = of("next/ns33station");
        int added = 0;
        while (o.addDisk("x.qcow2", "qcow2") >= 0)
            QVERIFY(++added < 10);
        QCOMPARE(added, 6);
        QSet<QString> places;
        for (const DriveInfo &d : o.drives())
            if (d.role == FileRef::Disk)
                places << d.place;
        QCOMPARE(places.size(), 7);
        QCOMPARE(o.addCdrom("cd.iso", {}), -1);
    }
    void addCdFollowsTheRecipe() {
        const Template *t = nullptr;
        for (const Template &x : all)
            if (x.id == "sun4m/sunos414")
                t = &x;
        OptionList o = t->options;
        const DriveInfo d = at(o, o.addCdrom("my,cd.iso", t->cd));
        QCOMPARE(d.role, FileRef::Cdrom);
        QCOMPARE(d.file, "my,cd.iso");
        QCOMPARE(Props(o[d.device].value).get("physical_block_size"), "512");
        OptionList h = of("hppa/hpux1020");
        const DriveInfo e = at(h, h.addCdrom({}, {}));
        QCOMPARE(e.place, "SCSI 5");
        const int before = h.size();
        h.removeDrive(e);
        QCOMPARE(h.size(), before - 1);
    }
    void positions() {
        const auto places = [](const OptionList &o, const char *arch) {
            QStringList l;
            for (const DriveInfo &d : o.drives(arch))
                l << d.place;
            return l.join(", ");
        };
        const auto move = [](OptionList &o, const char *arch, int drive, const QString &to) {
            const DriveInfo d = o.drives(arch)[drive];
            for (const Position &p : o.positions(d, arch))
                if (p.place == to)
                    return o.setPosition(d, p, arch), true;
            return false;
        };
        // PC: -hda and -cdrom become -drive, and trade places
        OptionList pc{{"M", "pc", true}, {"hda", "a,,b.img", true}, {"cdrom", "", true}, {"drive", "file=c", true}};
        QCOMPARE(places(pc, "i386"), "IDE 0:0, IDE 1:0, IDE 0:1");
        QCOMPARE(pc.positions(pc.drives("i386")[0], "i386").size(), 4);
        QVERIFY(move(pc, "i386", 0, "IDE 1:0"));
        QCOMPARE(places(pc, "i386"), "IDE 1:0, IDE 0:0, IDE 0:1");
        QCOMPARE(pc[1].name, "drive");
        QCOMPARE(pc.drives("i386")[1].role, FileRef::Cdrom);
        QCOMPARE(pc[3].value, "file=c,index=1");            // stays where it was
        QVERIFY(!move(pc, "i386", 0, "IDE 2:0"));
        // a new drive takes a free place, whatever was moved
        const int n = pc.addDisk("d", {}, "i386");
        QCOMPARE(Props(pc[n].value).get("index"), "3");
        QCOMPARE(pc.addCdrom({}, {}, "i386"), -1);
        // SATA has one drive on each port
        OptionList q{{"M", "q35", true}, {"drive", "file=a,index=0", true}, {"drive", "media=cdrom,index=2", true}};
        QCOMPARE(places(q, "x86_64"), "IDE 0:0, IDE 2:0");
        QVERIFY(move(q, "x86_64", 1, "IDE 5:0"));
        QCOMPARE(q[2].value, "media=cdrom,index=5");
        // -device
        OptionList ide{{"M", "pc", true}, {"drive", "file=a,if=none,id=a", true}, {"device", "ide-hd,drive=a,bus=ide.0,unit=0,cyls=9", true},
                       {"drive", "if=none,id=c", true}, {"device", "ide-cd,drive=c,bus=ide.1,unit=0", true}};
        QVERIFY(move(ide, "i386", 0, "IDE 1:0"));
        QCOMPARE(ide[2].value, "ide-hd,drive=a,bus=ide.1,unit=0,cyls=9");
        QCOMPARE(ide[4].value, "ide-cd,drive=c,bus=ide.0,unit=0");
        // each controller has its own IDs, and some have 16
        OptionList two{{"M", "pc", true}, {"device", "aha154x,id=s", true}, {"device", "virtio-scsi-pci,id=w", true},
                       {"drive", "file=a,if=none,id=a", true}, {"device", "scsi-hd,drive=a,bus=s.0,scsi-id=0", true},
                       {"drive", "if=none,id=c", true}, {"device", "scsi-cd,drive=c,bus=w.0,scsi-id=0", true}};
        QCOMPARE(two.positions(two.drives("i386")[0], "i386").size(), 7);
        QCOMPARE(two.positions(two.drives("i386")[1], "i386").size(), 15);
        QCOMPARE(two.positions(two.drives("i386")[1], "i386")[0].taken, -1);
        QVERIFY(move(two, "i386", 1, "SCSI 12"));
        QCOMPARE(two[6].value, "scsi-cd,drive=c,bus=w.0,scsi-id=12");
        // HP and Sun
        OptionList hp{{"M", "715", true}, {"drive", "if=scsi,bus=0,index=6,file=a", true}, {"drive", "if=scsi,bus=0,unit=2,media=cdrom", true}};
        QVERIFY(move(hp, "hppa", 1, "SCSI 6"));
        QCOMPARE(hp[1].value, "if=scsi,bus=0,index=2,file=a");
        QCOMPARE(hp[2].value, "if=scsi,bus=0,unit=6,media=cdrom");
        // an SGI keeps 0 for itself
        OptionList sgi{{"M", "indy", true}, {"drive", "file=a,if=scsi,unit=1", true}};
        QCOMPARE(sgi.positions(sgi.drives("mips64")[0], "mips64").first().place, "SCSI 1");
        QCOMPARE(at(sgi, sgi.addDisk("b", {}, "mips64")).unit, 2);
        // the recipe's CD drive goes elsewhere when its ID is in use
        const OptionList cd{{"drive", "if=none,id=cd0,media=cdrom", true}, {"device", "scsi-cd,drive=cd0,scsi-id=3", true}};
        OptionList sun{{"M", "SS-20", true}, {"drive", "file=a,if=scsi,unit=3", true}};
        sun.addCdrom({}, cd, "sparc");
        sun.addCdrom({}, cd, "sparc");
        QCOMPARE(places(sun, "sparc"), "SCSI 3, SCSI 6, SCSI 5");
        // floppies and unknown interfaces have none
        OptionList other{{"M", "virt", true}, {"drive", "file=a", true}, {"drive", "if=floppy,index=0", true}};
        for (const DriveInfo &d : other.drives("arm"))
            QVERIFY(other.positions(d, "arm").isEmpty());
        // every template: all free places can be chosen and give no clash
        for (const Template &t : all)
            for (int i = 0; i < t.options.drives(t.arch).size(); ++i)
                for (const Position &p : t.options.positions(t.options.drives(t.arch)[i], t.arch, t.engine)) {
                    OptionList o = t.options;
                    o.setPosition(o.drives(t.arch)[i], p, t.arch);
                    QCOMPARE(o.drives(t.arch)[i].place, p.place);
                    QSet<QString> seen;
                    for (const DriveInfo &d : o.drives(t.arch))
                        if (d.bus != DriveInfo::Other)
                            QVERIFY2(d.fixed || p.current || d.drive != i, qPrintable(t.id));
                    for (const DriveInfo &d : o.drives(t.arch))
                        if (d.bus != DriveInfo::Other) {
                            const QString k = d.group + d.place;
                            QVERIFY2(!seen.contains(k), qPrintable(t.id + ' ' + k));
                            seen << k;
                        }
                }
    }
    void natInsteadOfBridge() {
        Vm v;
        v.arch = "sparc";
        v.options = {{"M", "SS-20", true}, {"netdev", "vmnet-bridged,id=net0,ifname=en0", true},
                     {"net", "nic,netdev=net0,macaddr=08:00:20:01:02:03", true}, {"nic", "vmnet-bridged,ifname=en0,model=lance", true}};
        QVERIFY(v.useNat());
        QCOMPARE(v.options[1].value, "user,id=net0");
        QCOMPARE(v.options[3].value, "user,model=lance");
        QVERIFY(!v.useNat());
    }
    void engines() {
        QTemporaryDir tmp;
        const auto vm = [&](const char *id) {
            for (const Template &t : all)
                if (t.id == id) {
                    Vm v = t.instantiate();
                    v.dir = tmp.path();
                    return v;
                }
            qFatal("no template %s", id);
        };
        const auto has = [](const QByteArray &text, std::initializer_list<const char *> l) {
            for (const char *s : l)
                if (!text.contains(s)) {
                    qWarning() << "missing:" << s << "in" << text.constData();
                    return false;
                }
            return true;
        };
        Vm v = vm("indy/irix65");
        QCOMPARE(Engine::choices(v), (QStringList{QString(), "iris"}));
        v.engine = "iris";
        QCOMPARE(v.missing().size(), 1);            // the disk; IRIS has PROMs
        QVERIFY(has(Engine::config(v, 5000), {"banks = [128, 128, 0, 0]", "profile = \"indy_ip24\"", "cpu = \"r5000\"",
            "at = \"scsi0/t1\"", "irix65.qcow2", "type = \"cdrom\"\nat = \"scsi0/t4\"\n", "monitor_port = 5000",
            "host_port = 45365\nguest_port = 23\nbind = \"localhost\""}));
        v.settings.set("machine.profile", "octane_ip30");
        v.settings.set("graphics", "vpro v12");
        v.settings.set("no_audio", "on");
        v.options.setValue("m", "3G");
        QVERIFY(has(Engine::config(v, 0), {"banks = [2048, 1024, 0, 0]", "at = \"scsi1/t4\"", "type = \"vpro\"\nmodel = \"v12\"",
                                           "no_audio = true"}));
        QVERIFY(v.dir.size() && v.save());
        Vm again;
        QVERIFY(again.load(v.dir));
        QCOMPARE(again.engine, "iris");
        QCOMPARE(again.settings.get("graphics"), "vpro v12");

        v = vm("es40/tru64");
        QCOMPARE(Engine::choices(v), (QStringList{QString(), "es40"}));
        v.engine = "es40";
        v.settings.set("cpu0/idle_detect", "tru64");
        v.settings.set("serial0/port", "21264");
        v.settings.set("pci1.1/class", "es1371");
        v.settings.set("gui/video.linear", "off");
        QVERIFY(has(Engine::config(v, 5001), {"sys0 = clipper", "memory.bits = 30;", "qmp.port = 5001;", "cl67srmrom.exe\";",
            "disk0.0 = file", "disk0.4 = file", "cdrom = true;", "type = \"slirp\";", "mac = \"52-54-00-4f-53-64\";",
            "idle_detect = \"tru64\";", "wait_for_connection = false;", "pci1.1 = es1371", "video.linear = false;"}));
        QVERIFY(!Engine::config(v, 0).contains("pci0.2"));      // no BIOS here for either card
        {
            QTemporaryDir tmp;
            v.dir = tmp.path();
            const auto put = [&](const QString &name) { QFile f(v.path(name)); QVERIFY(f.open(QIODevice::WriteOnly) && f.write("x") == 1); };
            for (const FileRef &f : v.missing())
                QVERIFY(f.path != "86c764x1.bin");
            QString e;
            Launch l;
            QVERIFY(!Engine::prepare(v, "es40", &l, &e) && e.contains("86c764x1.bin"));
            put("free.bin");
            l.vgaBios = v.path("free.bin");
            QVERIFY2(Engine::prepare(v, "es40", &l, &e), qPrintable(e));
            QVERIFY(has(Engine::config(v, 0), {"pci0.2 = vga", "es40-vgabios.bin\";"}));
            put("86c764x1.bin");
            QVERIFY(has(Engine::config(v, 0), {"pci0.2 = s3", "86c764x1.bin\";"}));
        }
        v = vm("jensen/osf32c");
        v.engine = "es40";
        QVERIFY(has(Engine::config(v, 0), {"sys0 = jensen", "memory.bits = 27;", "cpu0 = ev4", "isa0.2 = aha1742", "isa0.3 = de422",
                                           "network = \"192.168.1.0/24\";"}));

        v = vm("next/ns33turbocolor");
        QCOMPARE(Engine::choices(v), (QStringList{QString(), "previous"}));
        v.engine = "previous";
        v.options.setValue("m", "72");
        QByteArray c = Engine::config(v, 0, "[Sound]\nbEnableSound = FALSE\n\n[System]\nbTurbo = FALSE\n");
        QVERIFY(has(c, {"[Sound]\nbEnableSound = FALSE", "bTurbo = TRUE", "bColor = TRUE", "nMachineType = 2",
                        "nMemoryBankSize1 = 32\nnMemoryBankSize2 = 8\nnMemoryBankSize3 = 0", "nDeviceType0 = 1", "bShowConfigDialogAtStartup = FALSE"}));
        QCOMPARE(c.count("bTurbo"), 1);
        QCOMPARE(Engine::choices(vm("jazz/nt40")), QStringList{QString()});
        QCOMPARE(Engine::choices(vm("iris/o2-irix65")), QStringList{"iris"});
        for (const Template &t : all)
            for (const QString &e : Engine::choices(t.instantiate())) {
                Vm x = t.instantiate();
                x.engine = e;
                x.dir = tmp.path();
                QCOMPARE(Engine::config(x, 1).isEmpty(), e.isEmpty());
                if (!e.isEmpty())
                    QVERIFY(!Engine::machineName(x).isEmpty() && !Engine::settings(x).isEmpty());
            }
    }
    void importsScripts() {
#ifdef Q_OS_WIN
        QSKIP("shell scripts");
#endif
        QTemporaryDir tmp;
        const QString kit = tmp.path() + "/my kit";
        QDir().mkpath(kit + "/fw");
        const auto put = [&](const QString &name, const QByteArray &text, bool run = false) {
            QFile f(kit + '/' + name);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(text) == text.size());
            if (run)
                f.setPermissions(f.permissions() | QFile::ExeOwner);
        };
        // The real one must never run.
        put("qemu-system-m68k", "#!/bin/sh\ntouch \"$(dirname \"$0\")/RAN\"\n", true);
        put("root.img", "disk");
        put("fw/rom.bin", "rom");
        put("my, cd.iso", "cd");
        put("start.sh", R"SH(#!/bin/sh
# My cube.
#   ./start.sh -cd   with the CD
cd "$(dirname "$0")" || exit 1
: "${NET:=vmnet-shared}"
cd="if=none,id=cd0,media=cdrom,readonly=on"
if [ "$1" = -cd ]; then shift; [ -r "my, cd.iso" ] || exit 1; cd="$cd,file=$PWD/my,, cd.iso"; fi
sleep 30 &
exec sudo -E ./qemu-system-m68k -L fw -name "Cube,, mine" -M next-cube \
  -bios fw/rom.bin -drive file=root.img,if=none,id=hd0,format=raw -device scsi-hd,scsi-id=0,drive=hd0 \
  -drive "$cd" -device scsi-cd,scsi-id=6,drive=cd0 -nic "$NET" -monitor stdio -serial mon:stdio \
  -display cocoa,zoom-to-fit=off -snapshot "$@"
)SH", true);
        QCOMPARE(findScripts(tmp.path()), QStringList{kit + "/start.sh"});
        ScriptImport a, b;
        QString e;
        QElapsedTimer t;
        t.start();
        QVERIFY2(importScript(kit + "/start.sh", {}, &a, &e), qPrintable(e));
        QVERIFY(t.elapsed() < 5000);
        QCOMPARE(a.vm.name, "Cube, mine");
        QCOMPARE(a.vm.arch, "m68k");
        QCOMPARE(a.vm.emulator, kit + "/qemu-system-m68k");
        QCOMPARE(a.vm.display, "cocoa,zoom-to-fit=off");
        QVERIFY(a.vm.notes.startsWith("My cube."));
        QCOMPARE(a.vm.options.value("bios"), kit + "/fw/rom.bin");
        QCOMPARE(a.vm.options.value("L"), kit + "/fw");
        QCOMPARE(a.vm.options.value("serial"), "vc");
        QCOMPARE(a.vm.options.find("monitor"), -1);
        QVERIFY(!a.vm.options[a.vm.options.find("snapshot")].hasValue);
        QCOMPARE(a.vm.options.drives()[0].file, kit + "/root.img");
        QCOMPARE(a.vm.options.drives()[0].place, "SCSI 0");
        QVERIFY(a.vm.options.drives()[1].file.isEmpty());
        QCOMPARE(a.remarks.size(), 1);
        QVERIFY2(importScript(kit + "/start.sh", "NET=user -cd", &b, &e), qPrintable(e));
        QCOMPARE(b.vm.options.value("nic"), "user");
        QCOMPARE(b.vm.options.drives()[1].file, kit + "/my, cd.iso");
        QVERIFY(b.vm.missing().isEmpty());
        QVERIFY(!QFile::exists(kit + "/RAN"));

        put("odd.sh", "q=qemu-system-$(uname -m)\nexec ./$q -M none\n", true);
        QVERIFY(!importScript(kit + "/odd.sh", {}, &a, &e));
        put("none.sh", "#!/bin/sh\n# qemu-system-ppc\necho hello\n", true);
        QVERIFY(!importScript(kit + "/none.sh", {}, &a, &e));
        put("fails.sh", "echo no disk here >&2; exit 1\nqemu-system-ppc\n", true);
        QVERIFY(!importScript(kit + "/fails.sh", {}, &a, &e));
        QVERIFY(e.contains("no disk here"));
    }
    void clocks() {
        const QString s = expandClock("base={utcnow-28y},clock=vm");
        QVERIFY2(s.startsWith(QString("base=%1-").arg(QDate::currentDate().year() - 28)) ||
                 s.startsWith(QString("base=%1-").arg(QDateTime::currentDateTimeUtc().date().year() - 28)), qPrintable(s));
        QVERIFY(s.endsWith(",clock=vm") && !s.contains('{'));
    }
    void saveAndLoad() {
        QTemporaryDir tmp;
        Vm v = all.first().instantiate();
        v.name = "A, \"quoted\" / name";
        v.dir = freeFolder(tmp.path(), v.name);
        QVERIFY(v.save());
        QVERIFY(freeFolder(tmp.path(), v.name) != v.dir);
        const QList<Vm> l = loadLibrary(tmp.path());
        QCOMPARE(l.size(), 1);
        QCOMPARE(l[0].name, v.name);
        QCOMPARE(l[0].options, v.options);
        QCOMPARE(l[0].arguments().mid(0, 2), QStringList({"-name", "A,, \"quoted\" / name"}));
        QVERIFY(!l[0].missing().isEmpty());
        QFile bad(tmp.path() + "/bad/vm.json");
        QDir().mkpath(tmp.path() + "/bad");
        QVERIFY(bad.open(QIODevice::WriteOnly) && bad.write("{oops"));
        bad.close();
        QStringList errors;
        QCOMPARE(loadLibrary(tmp.path(), &errors).size(), 1);
        QCOMPARE(errors.size(), 1);
    }
    static bool put(const QString &path, const QByteArray &data) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path);
        return f.open(QIODevice::WriteOnly) && f.write(data) == data.size();
    }
    static QByteArray get(const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("(none)");
    }
    void archive() {
        QTemporaryDir tmp;
        QHash<QString, QByteArray> files{{"empty", {}}, {"a/one", "1"}, {"a/block", QByteArray(512, 'b')},
            {"a/" + QString(150, 'n'), "long name"}, {QString::fromUtf8("a/Grüße 日本"), "utf-8"},
            {"disk", QByteArray(3 << 20, '\0') + "x" + QByteArray((2 << 20) + 7, '\0')}};
        const QString path = tmp.path() + "/t.tar.zst";
        Progress p;
        {
            ArchiveWriter w(path, &p);
            for (auto i = files.cbegin(); i != files.cend(); ++i) {
                QVERIFY(put(tmp.path() + "/in/" + i.key(), i.value()));
                QVERIFY2(w.add(i.key(), tmp.path() + "/in/" + i.key(), i.key() == "a/one"), qPrintable(w.error));
            }
            QVERIFY(w.addLink("a/link", "one") && w.finish());
        }
        ArchiveReader r(path, &p);
        int n = 0;
        while (r.next()) {
            if (r.type == ArchiveReader::Link) {
                QCOMPARE(r.name + r.target, "a/linkone");
                continue;
            }
            ++n;
            QVERIFY(files.contains(r.name));
            QCOMPARE(r.executable, r.name == "a/one");
            if (r.name == "a/block")
                continue;                       // skipped ones must not upset the next
            QVERIFY2(r.extract(tmp.path() + "/out/" + r.name), qPrintable(r.error));
            QVERIFY(get(tmp.path() + "/out/" + r.name) == files[r.name]);
        }
        QVERIFY2(r.error.isEmpty(), qPrintable(r.error));
        QCOMPARE(n, files.size());
        // others' tools read it
        const QString zstd = QStandardPaths::findExecutable("zstd");
        if (!zstd.isEmpty()) {
            QDir().mkpath(tmp.path() + "/tar");
            QCOMPARE(QProcess::execute("sh", {"-c", "\"$0\" -dc \"$1\" | tar -xf - -C \"$2\"", zstd, path, tmp.path() + "/tar"}), 0);
            for (auto i = files.cbegin(); i != files.cend(); ++i)
                QVERIFY2(get(tmp.path() + "/tar/" + i.key()) == i.value(), qPrintable(i.key()));
        }
        // cut short or altered
        const QByteArray whole = get(path);
        for (const QByteArray &bad : {whole.left(whole.size() / 2), whole.left(whole.size() - 30), QByteArray("hello"), QByteArray()}) {
            QVERIFY(put(tmp.path() + "/bad", bad));
            ArchiveReader b(tmp.path() + "/bad", &p);
            while (b.next()) {}
            QVERIFY(!b.error.isEmpty() || bad.size() == whole.size() - 30);
        }
    }
    void exchange() {
        QTemporaryDir tmp;
        const QString lib = tmp.path() + "/lib", away = tmp.path() + "/away", file = tmp.path() + "/x.rwvm.tar.zst";
        Vm v;
        v.dir = lib + "/mine";
        v.name = "My VM";
        v.arch = "sparc";
        v.notes = "n";
        v.options = {{"M", "SS-20", true}, {"L", away, true}, {"bios", "ss20.bin", true},
                     {"drive", "if=none,id=a,format=raw,file=disk.raw", true}, {"device", "scsi-hd,drive=a", true},
                     {"drive", "if=none,id=b,format=raw,file=" + away + "/disk.raw", true}, {"device", "scsi-hd,drive=b", true},
                     {"drive", "if=none,id=c,media=cdrom,format=raw,file=" + away + "/cd.iso", true}, {"device", "scsi-cd,drive=c", true}};
        QVERIFY(put(v.path("disk.raw"), QByteArray(1 << 20, 'i')) && put(away + "/disk.raw", QByteArray(2 << 20, 'o'))
                && put(away + "/cd.iso", "cd") && put(away + "/ss20.bin", "rom") && v.save());
        const QByteArray before = get(v.path("vm.json"));
        ExportPlan plan;
        QString e;
        const auto out = [&](const ExportOptions &o) {
            Progress p;
            return planExport(v, o, Emulators(), &plan, &e) && writeExport(plan, file, &p, &e);
        };
        const auto in = [&](std::function<void(ImportPlan *)> change = {}) -> Vm {
            ImportPlan i;
            Progress p;
            QString folder;
            Vm n;
            if (!readExport(file, &i, &e))
                return n;
            if (change)
                change(&i);
            if (importExport(i, tmp.path() + "/new", &p, &folder, &e))
                n.load(folder, &e);
            return n;
        };
        const auto files = [](const Vm &n) {
            QStringList l;
            for (const FileRef &f : n.options.files(n.arch))
                l << f.path;
            return l;
        };
        QVERIFY2(out({true, true, true, false}), qPrintable(e));
        Vm n = in();
        QVERIFY2(!n.dir.isEmpty(), qPrintable(e));
        QCOMPARE(n.name, "My VM");
        QCOMPARE(n.notes, "n");
        QCOMPARE(files(n), QStringList({"disk.raw", "disk-2.raw", "cd.iso", "ss20.bin"}));
        QVERIFY(get(n.path("disk.raw")) == QByteArray(1 << 20, 'i') && get(n.path("disk-2.raw")) == QByteArray(2 << 20, 'o'));
        QCOMPARE(get(n.path("ss20.bin")), "rom");
        QVERIFY(n.missing().isEmpty());
        // without the big ones; the names and sizes are still known
        QVERIFY2(out({false, false, false, false}), qPrintable(e));
        QVERIFY(QFileInfo(file).size() < 4000);
        n = in([&](ImportPlan *i) {
            QCOMPARE(i->files.size(), 4);
            for (auto &f : i->files) {
                QVERIFY(!f.included && f.action == ImportPlan::Leave);
                if (f.role == FileRef::Disk) {
                    f.action = ImportPlan::Blank;
                    f.blank = f.capacity;
                } else if (f.role == FileRef::Firmware) {
                    f.action = ImportPlan::Use;
                    f.use = away + "/ss20.bin";
                }
            }
        });
        QVERIFY2(!n.dir.isEmpty(), qPrintable(e));
        QCOMPARE(files(n), QStringList({"disk.raw", "disk-2.raw", "ss20.bin"}));      // and an empty CD drive
        QCOMPARE(n.options.drives().size(), 3);
        QVERIFY(get(n.path("disk.raw")) == QByteArray(1 << 20, '\0') && QFileInfo(n.path("disk-2.raw")).size() == 2 << 20);
        QCOMPARE(get(n.path("ss20.bin")), "rom");
        // another file in place of one that is in there
        QVERIFY(out({}));
        n = in([&](ImportPlan *i) { i->files[1].action = ImportPlan::Use; i->files[1].use = away + "/cd.iso"; });
        QCOMPARE(files(n).value(1), QFileInfo(away + "/cd.iso").absoluteFilePath());
        QVERIFY(!QFile::exists(n.path("disk-2.raw")));
        QCOMPARE(get(v.path("vm.json")), before);
        QCOMPARE(QDir(tmp.path()).entryList({"*.part", "*.disk"}, QDir::Files), QStringList());
    }
    // What a file from a stranger might try.
    void hostileExchange() {
        QTemporaryDir tmp;
        const QString file = tmp.path() + "/x.tar.zst", lib = tmp.path() + "/deep/lib";
        const auto make = [&](const QByteArray &options, const QString &named, const std::function<void(ArchiveWriter &)> &more = {}) {
            Progress p;
            ArchiveWriter w(file, &p);
            const QJsonObject o{{"version", 1}, {"files", QJsonArray{QJsonObject{{"name", named}, {"role", "disk"}, {"included", true}, {"size", 1}}}},
                                {"emulator", QJsonObject{{"program", "emulator/e"}, {"platform", thisPlatform()}}}};
            w.add("t/retroworkstation-export.json", QJsonDocument(o).toJson());
            w.add("t/vm.json", R"({"version":1,"name":"x","arch":"i386","emulator":"/bin/sh","options":)" + options + "}");
            if (more)
                more(w);
            return w.finish();
        };
        ImportPlan plan;
        QString e, folder;
        const QByteArray good = R"([["hda","d.img"]])";
        QVERIFY(make(good, "d.img"));
        QVERIFY2(readExport(file, &plan, &e), qPrintable(e));
        QCOMPARE(plan.vm.emulator, "emulator/e");                       // never one of this computer
        for (const char *bad : {"../d.img", "/etc/d", "a/../../d", "vm.json", "emulator/e", "", "a\\b", "c:d"}) {
            QVERIFY(make(good, bad));
            QVERIFY2(!readExport(file, &plan, &e), bad);
        }
        for (const char *bad : {R"([["hda","/etc/passwd"]])", R"([["hda","../../x"]])", R"([["drive","if=ide,file=../x"]])"}) {
            QVERIFY(make(bad, "d.img"));
            QVERIFY2(!readExport(file, &plan, &e), bad);
        }
        const auto fails = [&](const std::function<void(ArchiveWriter &)> &more) {
            Progress p;
            e.clear();
            if (!make(good, "d.img", more) || !readExport(file, &plan, &e))
                return false;
            plan.useEmulator = true;
            return !importExport(plan, lib, &p, &folder, &e) && !e.isEmpty()
                && QDir(lib).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty()
                && QDir(tmp.path() + "/deep").entryList(QDir::AllEntries | QDir::NoDotAndDotDot) == QStringList{"lib"};
        };
        QVERIFY(fails([](ArchiveWriter &) {}));                         // listed, but not in it
        QVERIFY(fails([](ArchiveWriter &w) { w.add("t/d.img", QByteArray("d")); w.add("t/emulator/../../../evil", QByteArray("e")); }));
        QVERIFY(fails([](ArchiveWriter &w) { w.add("t/d.img", QByteArray("d")); w.addLink("t/emulator/l", "/etc"); }));
        QVERIFY(fails([](ArchiveWriter &w) { w.add("t/d.img", QByteArray("d")); w.addLink("t/emulator/l", "../../.."); }));
        QVERIFY(fails([](ArchiveWriter &w) { w.addLink("t/d.img", "/etc/passwd"); }));
        QVERIFY(fails([](ArchiveWriter &w) { w.addLink("t/emulator/l", "sub"); w.add("t/emulator/l/x", QByteArray("e")); w.add("t/d.img", QByteArray("d")); }));
        QVERIFY(fails([](ArchiveWriter &w) { w.add("t/d.img", QByteArray("d")); w.add("t/d.img", QByteArray("e")); }));
    }
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
