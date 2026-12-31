// SPDX-License-Identifier: GPL-2.0-or-later
// Against real lemu binaries. RW_TEST_LEMU: folders, separated by ':'.
#include "exchange.h"
#include "lemu.h"
#include "runner.h"
#include "localsocket.h"
#include <QElapsedTimer>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <QTest>

class TestLemu : public QObject {
    Q_OBJECT
    Emulators emus;
    // Stand-in files: right names and sizes, no contents.
    static void standIns(const Vm &v, const QString &img) {
        for (const FileRef &f : v.options.files(v.arch)) {
            const QString p = v.path(f.path);
            QDir().mkpath(QFileInfo(p).path());
            if (f.role == FileRef::Folder)
                QDir().mkpath(p);
            else if (f.role == FileRef::Disk) {
                const QString fmt = Props(v.options[f.option].value).get("format", "raw");
                QProcess::execute(img, {"create", "-q", "-f", fmt == "aaruformat" ? "raw" : fmt, p, "600M"});
            } else if (f.required) {
                QFile o(p);
                (void)o.open(QIODevice::WriteOnly);
                o.resize(f.blankSize ? f.blankSize : 131072);
            }
        }
    }
    static bool start(Runner &r, const Vm &v, const QString &program, const QStringList &extra, QString *e) {
        Launch l;
        if (!Engine::prepare(v, program, &l, e))
            return false;
        l.args << extra;
        return r.start(l, e);
    }
private slots:
    void initTestCase() {
        emus.folders = qEnvironmentVariable("RW_TEST_LEMU").split(':', Qt::SkipEmptyParts);
        if (emus.folders.isEmpty())
            QSKIP("RW_TEST_LEMU is not set");
    }
    void asksTheBinary() {
        for (const QString &a : emus.arches()) {
            const QString b = emus.find(a);
            if (!b.startsWith(emus.folders.first().left(6)))
                continue;
            QString e;
            const auto l = Lemu::probe(b, &e);
            QVERIFY2(l, qPrintable(b + ": " + e));
            if (!l->isLemu)
                continue;
            qInfo() << a << l->machines.size() << "machines" << l->devices.size() << "devices" << l->cpus.size()
                    << "cpus" << l->displays << l->version;
            QVERIFY(!l->devices.isEmpty() && !l->cpus.isEmpty() && l->displays.contains("none"));
        }
    }
    void machineOptions() {
        const auto l = Lemu::probe(emus.find("hppa"));
        if (!l || !l->isLemu)
            QSKIP("no lemu for hppa");
        QStringList names;
        for (const Property &p : l->machineProperties("B160L"))
            names << p.name;
        qInfo() << names;
        QVERIFY(names.contains("hpux-idle"));
        QVERIFY(!names.contains("dtb") && !names.contains("usb"));
        QCOMPARE(l->machine("715")->description, "HP 715/64 workstation");
        QVERIFY(!l->deviceProperties("scsi-hd").isEmpty());
    }
    void usbOption() {
        const auto l = Lemu::probe(emus.find("i386"));
        if (!l)
            QSKIP("no lemu for i386");
        const auto has = [&](const QString &machine) {
            const QList<Property> all = l->machineProperties(machine);
            return std::any_of(all.begin(), all.end(), [](const Property &p) { return p.name == "usb" && p.def == "off"; });
        };
        QVERIFY(has("pc") && has("q35"));
        QVERIFY(!has("isapc"));
    }
    // The whole life of a VM, with a second Runner standing in for a
    // RetroWorkstation that was quit and opened again.
    void run_data() {
        QTest::addColumn<bool>("direct");
        QTest::newRow("emulated") << false;
        QTest::newRow("on this computer's CPU") << true;
    }
    void run() {
        QFETCH(bool, direct);
        // its BIOS waits for a disk; HP's powers off
        const QString b = direct ? emus.findDirect("i386", "pc") : emus.find("i386");
        if (b.isEmpty())
            QSKIP("no lemu for i386");
        QTemporaryDir tmp;
        Vm v;
        v.dir = tmp.path() + "/vm";
        v.name = "test, one";
        v.arch = "i386";
        v.display = "none";
        v.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "none", true},
                     {"drive", "if=ide,index=2,media=cdrom,readonly=on", true}};
        if (direct) {
            v.options.setDirect(directAccels(b).value(0));
            QCOMPARE(Engine::program(v, emus), b);
        }
        QVERIFY(v.save());
        QString e;
        auto first = std::make_unique<Runner>(v.dir);
        QVERIFY2(start(*first, v, b, Lemu::probe(b)->launchArgs, &e), qPrintable(e));
        QVERIFY(!start(*first, v, b, Lemu::probe(b)->launchArgs, &e));
        QTRY_COMPARE_WITH_TIMEOUT(first->state(), Runner::Running, 8000);
        if (direct) {                           // not fallen back to emulation
            QFile log(v.dir + "/lemu.log");
            QVERIFY(log.open(QIODevice::ReadOnly));
            QVERIFY(!log.readAll().contains("falling back"));
        }
        first->pause();
        QTRY_COMPARE(first->state(), Runner::Paused);
        first.reset();

        Runner r(v.dir);
        QSignalSpy failed(&r, &Runner::failed);
        QVERIFY(r.attach());
        QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Paused, 5000);
        r.resume();
        QTRY_COMPARE(r.state(), Runner::Running);

        QFile iso(tmp.path() + "/a, b.iso");
        QVERIFY(iso.open(QIODevice::WriteOnly) && iso.resize(1 << 20));
        QList<Medium> media;
        const auto look = [&] { r.media([&](QList<Medium> m) { media = m; }); };
        look();
        QTRY_VERIFY(!media.isEmpty());
        Medium cd;
        for (const Medium &m : media)
            if (m.label.contains("cd"))
                cd = m;
        QVERIFY(!cd.device.isEmpty());
        r.insert(cd, iso.fileName());
        const auto holds = [&](const QString &f) {
            look();
            QTest::qWait(50);
            for (const Medium &m : media)
                if (m.device == cd.device)
                    return m.file == f;
            return false;
        };
        QTRY_VERIFY(holds(iso.fileName()));
        r.eject(cd);
        QTRY_VERIFY(holds({}));
        r.powerOff();
        QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Stopped, 5000);
        QCOMPARE(failed.count(), 0);
        QVERIFY(!QFile::exists(v.dir + "/run.json"));
        QVERIFY(!r.attach());
    }
    // It answers one program at a time. To another it is still running, and stays on record.
    void busyVm() {
        const QString b = emus.find("i386");
        if (b.isEmpty())
            QSKIP("no lemu for i386");
        QTemporaryDir tmp;
        Vm v;
        v.dir = tmp.path() + "/vm";
        v.name = "busy";
        v.arch = "i386";
        v.display = "none";
        v.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "none", true}};
        QVERIFY(v.save());
        QString e;
        auto first = std::make_unique<Runner>(v.dir);
        QVERIFY2(start(*first, v, b, Lemu::probe(b)->launchArgs, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(first->state(), Runner::Running, 8000);

        const QString file = v.dir + "/run.json";
        const auto read = [&] {
            QFile f(file);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
        };
        const auto write = [&](const QJsonObject &o) {
            QFile f(file);
            return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0;
        };
        const QJsonObject good = read();
        QVERIFY(!good["started"].toString().isEmpty());
        std::vector<std::unique_ptr<LocalSocket>> waiting;      // until it refuses
        bool refused = false;
        for (int i = 0; i < 20 && !refused; ++i) {
            waiting.push_back(std::make_unique<LocalSocket>());
            waiting.back()->connectToServer(good["socket"].toString());
            refused = !waiting.back()->waitForConnected(300);
        }
        qInfo() << "refused:" << refused << "after" << waiting.size();
        QJsonObject old = good;                 // as 0.8.3 and earlier wrote it
        old.remove("started");
#ifdef Q_OS_WIN
        const QList<QJsonObject> records{good};
#else
        const QList<QJsonObject> records{good, old};
#endif
        for (const QJsonObject &o : records) {
            QVERIFY(write(o));
            Runner second(v.dir);
            QVERIFY(second.attach());
            QVERIFY(second.state() != Runner::Stopped);
            QVERIFY(!second.start({}, &e));
            QTest::qWait(300);
            QCOMPARE(read(), o);
        }
        waiting.clear();
        first.reset();                          // now there is room
        {
            Runner second(v.dir);
            QVERIFY(second.attach());
            QTRY_COMPARE_WITH_TIMEOUT(second.state(), Runner::Running, 5000);
            second.powerOff();
            QTRY_COMPARE_WITH_TIMEOUT(second.state(), Runner::Stopped, 5000);
        }
        QVERIFY(!QFile::exists(file));
        QJsonObject other = good;               // the number now belongs to another program
        other["pid"] = QCoreApplication::applicationPid();
        other["started"] = "1";                 // it can be the same second here
        QVERIFY(write(other));
        Runner r(v.dir);
        QVERIFY(!r.attach());
        QVERIFY(!QFile::exists(file));
    }
    // RW_TEST_VM: a VM folder to boot, with a picture after RW_TEST_SECONDS.
    void boot() {
        Vm v;
        if (!v.load(qEnvironmentVariable("RW_TEST_VM")))
            QSKIP("RW_TEST_VM is not set");
        const auto l = Lemu::probe(v.emulator.isEmpty() ? emus.find(v.arch, v.machine()) : v.emulator);
        QVERIFY(l);
        QVERIFY(v.missing(l->dataDirs).isEmpty());
        Runner r(v.dir);
        QSignalSpy failed(&r, &Runner::failed);
        QString e;
        QVERIFY2(start(r, v, l->binary, l->launchArgs, &e), qPrintable(e));
        QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Running, 8000);
        QTest::qWait(qEnvironmentVariableIntValue("RW_TEST_SECONDS") * 1000);
        bool done = false;
        r.command("screendump", {{"filename", v.path("screen.png")}, {"format", "png"}},
                  [&](const QJsonObject &o) { done = o.contains("return"); });
        QTRY_VERIFY(done);
        r.powerOff();
        QTRY_COMPARE(r.state(), Runner::Stopped);
        QCOMPARE(failed.count(), 0);
    }
    // Out with the emulator, in again, and it runs from there.
    void takesTheEmulatorAlong() {
        const QString lemu = emus.find("i386");
        if (lemu.isEmpty())
            QSKIP("no lemu for i386");
        QTemporaryDir tmp;
        Vm v;
        v.dir = tmp.path() + "/lib/pc";
        v.name = "PC";
        v.arch = "i386";
        v.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "none", true}, {"audio", "none", true}, {"display", "none", true},
                     {"drive", "file=top.qcow2,if=ide,format=qcow2", true}};
        QVERIFY(v.save());
        const QString img = emus.tool("qemu-img", lemu);
        QCOMPARE(createImage(img, v.path("base.qcow2"), "qcow2", 64 << 20), "");
        QCOMPARE(QProcess::execute(img, {"create", "-q", "-f", "qcow2", "-b", "base.qcow2", "-F", "qcow2", v.path("top.qcow2")}), 0);
        QVERIFY(needsOtherFiles(v.path("top.qcow2")) && !needsOtherFiles(v.path("base.qcow2")));
        QCOMPARE(diskCapacity(v.path("top.qcow2")), qint64(64 << 20));
        ExportPlan plan;
        QString e, folder;
        QVERIFY2(planExport(v, {true, false, true, true}, emus, &plan, &e), qPrintable(e));
        Progress p, q;
        const QString file = tmp.path() + "/pc.tar.zst";
        QVERIFY2(writeExport(plan, file, &p, &e), qPrintable(e));
        qInfo() << plan.emulator.size() << "emulator files," << plan.bytes << "->" << QFileInfo(file).size() << "bytes";
        if (const QString keep = qEnvironmentVariable("RW_TEST_KEEP"); !keep.isEmpty())
            QVERIFY(QFile::copy(file, keep + "/pc.tar.zst"));
        ImportPlan in;
        QVERIFY2(readExport(file, &in, &e), qPrintable(e));
        QVERIFY(in.canUseEmulator);
        in.useEmulator = true;
        QVERIFY2(importExport(in, tmp.path() + "/other place", &q, &folder, &e), qPrintable(e));
        Vm n;
        QVERIFY2(n.load(folder, &e), qPrintable(e));
        QVERIFY(!needsOtherFiles(n.path("top.qcow2")));
        const QString program = Engine::program(n, Emulators());
        QVERIFY2(program.startsWith(folder + "/emulator/"), qPrintable(program));
        const auto l = Lemu::probe(program, &e);
        QVERIFY2(l && l->machines.size() > 5, qPrintable(e));
        Runner r(n.dir);
        connect(&r, &Runner::failed, this, [&](const QString &text) { e = text; });
        QVERIFY2(start(r, n, program, l->launchArgs, &e), qPrintable(e));
        QTRY_VERIFY_WITH_TIMEOUT(r.state() == Runner::Running || !e.isEmpty(), 10000);
        QVERIFY2(e.isEmpty(), qPrintable(e));
        r.powerOff();
        QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Stopped, 5000);
    }
    // RW_TEST_IMPORT: exported files, perhaps from other machines. Those with an emulator
    // that can run here are started with it; on Linux, the libraries it uses are listed.
    void importsFiles() {
        const QStringList files = qEnvironmentVariable("RW_TEST_IMPORT").split(':', Qt::SkipEmptyParts);
        if (files.isEmpty())
            QSKIP("RW_TEST_IMPORT is not set");
        for (const QString &file : files) {
            QTemporaryDir tmp;
            ImportPlan in;
            Progress p;
            QString e, folder;
            QVERIFY2(readExport(file, &in, &e), qPrintable(e));
            in.useEmulator = in.canUseEmulator;
            QVERIFY2(importExport(in, tmp.path() + "/lib", &p, &folder, &e), qPrintable(e));
            Vm v;
            QVERIFY2(v.load(folder, &e), qPrintable(e));
            for (const FileRef &f : v.options.files(v.arch))
                QVERIFY2(QFileInfo::exists(v.path(f.path)), qPrintable(f.path));
            const QString program = Engine::program(v, emus);
            qInfo().noquote() << QFileInfo(file).fileName() << v.name << (in.canUseEmulator ? "runs " + program : "has no emulator for here");
            if (!in.canUseEmulator)
                continue;
            QVERIFY2(program.startsWith(folder + "/emulator/"), qPrintable(program));
            const auto l = Lemu::probe(program, &e);
            QVERIFY2(l, qPrintable(e));
            Runner r(v.dir);
            connect(&r, &Runner::failed, this, [&](const QString &text) { e = text; });
            QVERIFY2(start(r, v, program, l->launchArgs, &e), qPrintable(e));
            QTRY_VERIFY_WITH_TIMEOUT(r.state() == Runner::Running || !e.isEmpty(), 10000);
            QVERIFY2(e.isEmpty(), qPrintable(e));
#ifdef Q_OS_LINUX
            QProcess maps;
            maps.start("sh", {"-c", "for p in $(pgrep -f \"$0\"); do cat /proc/$p/maps; done 2>/dev/null | grep -o '/[^ ]*\\.so[^ ]*' | sort -u", program});
            maps.waitForFinished();
            qInfo().noquote() << maps.readAll();
#endif
            r.powerOff();
            QTRY_COMPARE_WITH_TIMEOUT(r.state(), Runner::Stopped, 5000);
        }
    }
    // RW_TEST_LIBRARY: a library, which is only read. RW_TEST_EXPORT: a VM in it to take
    // through a file and start; RW_TEST_KEEP: where to leave the copy.
    void exportsRealVms() {
        const QString lib = qEnvironmentVariable("RW_TEST_LIBRARY"), one = qEnvironmentVariable("RW_TEST_EXPORT");
        if (lib.isEmpty())
            QSKIP("RW_TEST_LIBRARY is not set");
        for (const Vm &v : loadLibrary(lib)) {
            ExportPlan plan;
            QString e;
            const bool ok = planExport(v, {true, true, true, true}, emus, &plan, &e);
            qInfo().noquote() << v.name << (ok ? QString::number(plan.bytes >> 20) + " MB" : e);
            QSet<QString> names;
            for (const ExchangeFile &f : plan.files) {
                qInfo().noquote() << "   " << roleName(f.role) << f.name << (f.included ? "" : "left out") << (f.flatten ? "flattened" : "");
                names << f.name;
            }
            for (const FileRef &f : plan.vm.options.files(v.arch))
                QVERIFY2(QDir::isRelativePath(f.path) && !f.path.contains(".."), qPrintable(v.name + ' ' + f.path));
            if (!ok || QFileInfo(v.dir).fileName() != one)
                continue;
            Progress p, q;
            QTemporaryDir tmp;
            const QString file = tmp.path() + "/vm.tar.zst", to = qEnvironmentVariable("RW_TEST_KEEP", tmp.path());
            QString folder;
            QVERIFY2(writeExport(plan, file, &p, &e), qPrintable(e));
            ImportPlan in;
            QVERIFY2(readExport(file, &in, &e), qPrintable(e));
            in.useEmulator = true;
            QVERIFY2(importExport(in, to, &q, &folder, &e), qPrintable(e));
            Vm n;
            QVERIFY2(n.load(folder, &e), qPrintable(e));
            qInfo().noquote() << "file:" << (QFileInfo(file).size() >> 20) << "MB, now in" << folder;
            QVERIFY(n.missing().isEmpty());
        }
    }
    // Where lemu puts each drive is where RetroWorkstation says it is, before
    // and after moving them.
    // Each card says rightly whether lemu's PC can start from it. The disk has
    // one sector that writes a letter to a debug port.
    void startsFromScsi() {
        const QString program = emus.find("i386");
        if (program.isEmpty())
            QSKIP("no lemu for i386");
        const auto l = Lemu::probe(program);
        QVERIFY(l);
        QTemporaryDir tmp;
        QByteArray sector = QByteArray::fromHex("b04be6e9f4ebfd").leftJustified(510, '\0') + QByteArray::fromHex("55aa");
        QFile f(tmp.path() + "/boot.raw");
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(sector) == 512 && f.resize(20 << 20));
        f.close();
        const QString rom = qEnvironmentVariable("RW_TEST_AHA_ROM");
        struct Try { QString name; bool starts; QProcess *p; };
        QList<Try> tries;
        for (const QString &machine : {QString("pc"), QString("q35"), QString("isapc")})
            for (const ScsiCard &c : ScsiCard::known()) {
                const auto has = std::find_if(l->devices.begin(), l->devices.end(), [&](const Device &d) { return d.name == c.type; });
                const bool aha = c.type == "aha154x";
                if (has == l->devices.end() || (aha ? rom.isEmpty() : machine != "pc"))
                    continue;
                OptionList o{{"M", machine, true}, {"m", "64", true}, {"snapshot", {}, false}};
                const QString bus = o.addScsiCard(c.type, aha ? rom : QString());
                QVERIFY(o.addDisk("boot.raw", "raw", "i386", bus) >= 0);
                const QString name = c.type + '-' + machine;
                auto *p = new QProcess(this);
                p->setProcessChannelMode(QProcess::MergedChannels);
                p->setWorkingDirectory(tmp.path());
                p->start(program, o.arguments() + l->launchArgs + QStringList{"-display", "none", "-serial", "none", "-audio", "none",
                         "-nic", "none", "-debugcon", "file:" + name, "-global", "isa-debugcon.iobase=0xe9"});
                tries << Try{name, aha || !c.about.contains("cannot start"), p};
            }
        const auto started = [&](const Try &t) {
            QFile out(tmp.path() + '/' + t.name);
            return out.open(QIODevice::ReadOnly) && out.readAll().contains('K');
        };
        QElapsedTimer time;
        time.start();
        const auto all = [&] {
            return std::all_of(tries.begin(), tries.end(), [&](const Try &t) { return !t.starts || started(t); });
        };
        while (time.elapsed() < 30000 && !all())
            QTest::qWait(300);
        QTest::qWait(2000);                     // those that should not
        QStringList wrong;
        for (const Try &t : tries) {
            if (started(t) != t.starts || t.p->state() != QProcess::Running)
                wrong << t.name + ' ' + QString::fromUtf8(t.p->readAll());
            t.p->kill();
            t.p->waitForFinished();
        }
        qInfo("%d cards", int(tries.size()));
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join('\n')));
    }
    void positions() {
        QTemporaryDir tmp;
        struct Case { QString arch; OptionList options; QString bios; };
        const QString d = "format=raw,file=" + tmp.path() + "/pos";
        for (int i = 0; i < 4; ++i) {
            QFile f(tmp.path() + "/pos" + QString::number(i));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.resize(1 << 20));
        }
        const auto disk = [&](int n, const QString &rest) { return Option{"drive", d + QString::number(n) + ",file.locking=off," + rest, true}; };
        const QList<Case> cases{
            {"i386", {{"M", "pc", true}, disk(0, "id=a"), {"drive", "media=cdrom,index=2,id=b", true}, disk(1, "id=c")}, {}},
            {"i386", {{"M", "isapc", true}, disk(0, "id=a,index=1"), {"drive", "media=cdrom,id=b", true}}, {}},
            {"i386", {{"M", "q35", true}, disk(0, "id=a,if=ide,index=0"), {"drive", "media=cdrom,index=2,id=b", true}}, {}},
            {"i386", {{"M", "pc", true}, {"device", "aha154x,id=s", true}, {"device", "virtio-scsi-pci,id=w", true},
                      disk(0, "if=none,id=a"), {"device", "scsi-hd,drive=a,bus=s.0,scsi-id=0", true},
                      disk(1, "if=none,id=b"), {"device", "scsi-hd,drive=b,bus=s.0", true},
                      {"drive", "if=none,id=c,media=cdrom", true}, {"device", "scsi-cd,drive=c,bus=w.0,scsi-id=0", true},
                      disk(2, "if=none,id=d"), {"device", "ide-hd,drive=d,bus=ide.1,unit=0", true}}, {}},
            {"hppa", {{"M", "715", true}, disk(0, "if=scsi,bus=0,index=6,id=a"), disk(1, "id=b"),
                      {"drive", "if=scsi,bus=0,index=2,media=cdrom,id=c", true}}, {}},
            {"m68k", {{"M", "next-station", true}, disk(0, "if=none,id=a"), {"device", "scsi-hd,scsi-id=0,drive=a", true},
                      {"drive", "if=none,id=b,media=cdrom", true}, {"device", "scsi-cd,scsi-id=6,drive=b", true}}, "/Rev_3.3_v74.bin"},
            {"sparc", {{"M", "SS-20", true}, disk(0, "if=scsi,bus=0,unit=3,id=a"), {"drive", "media=cdrom,id=b", true}}, "/sunroms/ss20.bin"},
            {"sparc64", {{"M", "ultra2", true}, disk(0, "if=none,id=a"), {"device", "scsi-hd,scsi-id=9,drive=a", true},
                         {"drive", "if=scsi,bus=0,unit=6,media=cdrom,id=b", true}}, {}},
            {"sparc64", {{"M", "sun4u", true}, disk(0, "id=a"), {"drive", "media=cdrom,index=2,id=b", true}}, {}}};
        const auto expected = [](const OptionList &o, const QString &arch) {
            QMap<QString, QString> l;
            for (const DriveInfo &x : o.drives(arch))
                l[x.id] = x.place;
            return l;
        };
        struct Try { QString name; QMap<QString, QString> want; QProcess *p; };
        QList<Try> tries;
        const auto check = [&] {                // a few at a time
            for (const Try &t : tries) {
                t.p->waitForFinished(20000);
                const QString out = t.p->readAll();
                QMap<QString, QString> got;
                QString bus, id;
                static const QRegularExpression re("bus: (\\S+)|drive = \"(\\w+)\"|(scsi-id|unit) = (\\d+)|dev: (\\S+)");
                QString dev, place;
                const auto done = [&] {
                    if (!id.isEmpty() && !place.isEmpty())
                        got[id] = place;
                    id.clear();
                    place.clear();
                };
                for (auto i = re.globalMatch(out); i.hasNext();) {
                    const auto m = i.next();
                    if (!m.captured(1).isEmpty()) {
                        done();
                        bus = m.captured(1);
                    } else if (!m.captured(5).isEmpty()) {
                        done();
                        dev = m.captured(5);
                    } else if (!m.captured(2).isEmpty())
                        id = m.captured(2);
                    else if (dev.startsWith("scsi-") && m.captured(3) == "scsi-id")
                        place = "SCSI " + m.captured(4);
                    else if (dev.startsWith("ide-") && m.captured(3) == "unit")
                        place = "IDE " + bus.section('.', -1) + ':' + m.captured(4);
                }
                done();
                for (auto i = t.want.begin(); i != t.want.end(); ++i)
                    if (got.value(i.key()) != i.value())
                        QFAIL(qPrintable(t.name + ": " + i.key() + " is at " + got.value(i.key()) + ", not " + i.value() + '\n' + out.left(1500)));
                delete t.p;
            }
            tries.clear();
        };
        int count = 0;
        for (const Case &c : cases) {
            const QString program = emus.find(c.arch);
            const QString rom = c.bios.isEmpty() ? QString() : QFileInfo(program).path() + c.bios;
            if (program.isEmpty() || (!rom.isEmpty() && !QFile::exists(rom)))
                continue;
            const auto l = Lemu::probe(program);
            QVERIFY(l);
            QList<OptionList> forms{c.options};
            const QList<DriveInfo> drives = c.options.drives(c.arch);
            for (const DriveInfo &x : drives)   // and each drive on every controller
                for (const ScsiCard &card : c.options.scsiCards())
                    for (const QString &on : {card.bus, OptionList::ide}) {
                        OptionList o = c.options;
                        QVERIFY(o.setController(x, on, c.arch) >= 0);
                        if (o != c.options && !forms.contains(o))
                            forms << o;
                    }
            for (const DriveInfo &x : drives)
                for (const Position &p : c.options.positions(x, c.arch)) {
                    // every swap, and the first and last of the free ones
                    const QList<Position> l = c.options.positions(x, c.arch);
                    if (p.current || (p.taken < 0 && p.place != l.first().place && p.place != l.last().place))
                        continue;
                    forms << c.options;
                    forms.last().setPosition(x, p, c.arch);
                }
            for (const OptionList &o : forms) {
                QStringList args = o.arguments() + l->launchArgs;
                if (!rom.isEmpty())
                    args << "-bios" << rom;
                args << "-S" << "-display" << "none" << "-serial" << "none" << "-audio" << "none" << "-nic" << "none" << "-monitor" << "stdio";
                auto *p = new QProcess(this);
                p->setProcessChannelMode(QProcess::MergedChannels);
                p->setWorkingDirectory(tmp.path());
                p->start(program, args);
                p->write("info qtree\nquit\n");
                tries << Try{c.arch + ' ' + o.arguments().join(' '), expected(o, c.arch), p};
                ++count;
                if (tries.size() == 4)
                    check();
                if (QTest::currentTestFailed())
                    return;
            }
        }
        check();
        qInfo("%d starts", count);
        if (!count)
            QSKIP("no lemu");
    }
    void saysWhyItCannotStart() {
        const QString b = emus.find("hppa");
        if (b.isEmpty())
            QSKIP("no lemu for hppa");
        QTemporaryDir tmp;
        Vm v;
        v.dir = tmp.path();
        v.name = "bad";
        v.arch = "hppa";
        v.options = {{"M", "nosuchmachine", true}};
        Runner r(v.dir);
        QSignalSpy failed(&r, &Runner::failed);
        QString e;
        QVERIFY(start(r, v, b, {}, &e));
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 5000);
        QVERIFY2(failed[0][0].toString().contains("nosuchmachine"), qPrintable(failed[0][0].toString()));
        QCOMPARE(r.state(), Runner::Stopped);
    }
    // Does lemu take each template's options as they are? Eight at a time.
    void templatesStart() {
        struct Job { Template t; std::unique_ptr<QTemporaryDir> dir; std::unique_ptr<QProcess> p; QElapsedTimer since; QByteArray said; bool asked = false; };
        QList<Template> todo;
        for (const Template &t : loadTemplates())
            if (const auto l = Lemu::probe(emus.find(t.arch)); l && l->isLemu)
                todo << t;
        if (todo.isEmpty())
            QSKIP("no lemu here for any template");
        std::vector<Job> jobs;
        int ok = 0;
        qint64 slowest = 0;
        QStringList refused;
        while (!todo.isEmpty() || !jobs.empty()) {
            while (!todo.isEmpty() && jobs.size() < 8) {
                Job j{todo.takeFirst(), std::make_unique<QTemporaryDir>(), std::make_unique<QProcess>(), {}, {}};
                Vm v = j.t.instantiate();
                v.dir = j.dir->path();
                v.display = "none";
                // forwarded ports may be busy here, and are the same in related recipes
                static const QRegularExpression fwd(",hostfwd=[^,]*");
                for (Option &o : v.options)
                    o.value.remove(fwd);
                standIns(v, emus.tool("qemu-img", emus.find(v.arch)));
                j.p->setWorkingDirectory(v.dir);
                j.p->setProcessChannelMode(QProcess::MergedChannels);
                const QString bin = emus.find(v.arch, v.machine());
                j.p->start(bin, v.arguments() + Lemu::probe(bin)->launchArgs << "-S" << "-audio" << "none" << "-qmp" << "stdio");
                // it reads this once every device is up, and then ends with 0
                j.p->write("{\"execute\":\"qmp_capabilities\"}\n");
                j.since.start();
                jobs.push_back(std::move(j));
            }
            QTest::qWait(10);
            for (auto it = jobs.begin(); it != jobs.end();) {
                const bool over = it->p->state() == QProcess::NotRunning;
                it->said += it->p->readAll();
                if (!it->asked && it->said.contains("\"return\"")) {     // one at a time, for Windows
                    it->asked = true;
                    it->p->write("{\"execute\":\"quit\"}\n");
                }
                if (!over && it->since.elapsed() < 15000) {
                    ++it;
                    continue;
                }
                if (over && it->p->exitStatus() == QProcess::NormalExit && it->p->exitCode() == 0)
                    ++ok, slowest = qMax(slowest, it->since.elapsed());
                else {
                    it->p->kill();
                    it->p->waitForFinished();
                    refused << it->t.id + ": " + (over ? "" : "(hangs) ") +
                                   QString::fromUtf8(it->said + it->p->readAll()).trimmed().section('\n', -1).left(260);
                }
                it = jobs.erase(it);
            }
        }
        qInfo() << ok << "templates started," << refused.size() << "refused; slowest" << slowest << "ms";
        for (const QString &r : refused)
            qInfo().noquote() << "  " << r;
    }
};
QTEST_GUILESS_MAIN(TestLemu)
#include "test_lemu.moc"
