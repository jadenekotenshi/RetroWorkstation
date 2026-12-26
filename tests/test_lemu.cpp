// SPDX-License-Identifier: GPL-2.0-or-later
// Against real lemu binaries. RW_TEST_LEMU: folders, separated by ':'.
#include "lemu.h"
#include "runner.h"
#include <QDir>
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
        QVERIFY(!names.contains("dtb"));
        QCOMPARE(l->machine("715")->description, "HP 715/64 workstation");
        QVERIFY(!l->deviceProperties("scsi-hd").isEmpty());
    }
    // The whole life of a VM, with a second Runner standing in for a
    // RetroWorkstation that was quit and opened again.
    void run() {
        const QString b = emus.find("i386");    // its BIOS waits for a disk; HP's powers off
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
        QVERIFY(v.save());
        QString e;
        auto first = std::make_unique<Runner>(v.dir);
        QVERIFY2(start(*first, v, b, Lemu::probe(b)->launchArgs, &e), qPrintable(e));
        QVERIFY(!start(*first, v, b, Lemu::probe(b)->launchArgs, &e));
        QTRY_COMPARE_WITH_TIMEOUT(first->state(), Runner::Running, 8000);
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
        struct Job { Template t; std::unique_ptr<QTemporaryDir> dir; std::unique_ptr<QProcess> p; QElapsedTimer since; };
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
                Job j{todo.takeFirst(), std::make_unique<QTemporaryDir>(), std::make_unique<QProcess>(), {}};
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
                j.p->write("{\"execute\":\"qmp_capabilities\"}\n{\"execute\":\"quit\"}\n");
                j.since.start();
                jobs.push_back(std::move(j));
            }
            QTest::qWait(10);
            for (auto it = jobs.begin(); it != jobs.end();) {
                const bool over = it->p->state() == QProcess::NotRunning;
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
                                   QString::fromUtf8(it->p->readAll()).trimmed().section('\n', -1).left(260);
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
