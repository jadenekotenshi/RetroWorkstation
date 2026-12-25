// SPDX-License-Identifier: GPL-2.0-or-later
#include "vm.h"
#include <QDir>
#include <QRegularExpression>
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
            QVERIFY2(!t.arch.isEmpty() && t.options.find("M") >= 0, qPrintable(t.id));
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
    void roles() {
        QHash<QString, FileRef> f;
        const OptionList o = of("sun4m/sol21");
        for (const FileRef &r : o.files("sparc"))
            f[r.path] = r;
        QCOMPARE(f["nvram.bin"].role, FileRef::Nvram);
        QCOMPARE(f["nvram.bin"].blankSize, 8192);
        QCOMPARE(f["sol21.qcow2"].role, FileRef::Disk);
        QCOMPARE(f["ss20-obp-2.25.bin"].role, FileRef::Firmware);
        QVERIFY(!of("jensen/osf32c").files("alpha").first().path.isEmpty());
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
};
QTEST_GUILESS_MAIN(TestCore)
#include "test_core.moc"
