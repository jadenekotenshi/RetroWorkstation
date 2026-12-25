// SPDX-License-Identifier: GPL-2.0-or-later
// The windows, driven off screen. RW_TEST_SHOTS: a folder for pictures.
#include "engine.h"
#include "editor.h"
#include "importdialog.h"
#include "import.h"
#include "mainwindow.h"
#include "settingsdialog.h"
#include "ui.h"
#include "wizard.h"
#include <QTimer>
#include <QProcess>
#include <QMessageBox>
#include <QComboBox>
#include <QDir>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

class TestGui : public QObject {
    Q_OBJECT
    QTemporaryDir tmp;
    static void shot(QWidget *w, const QString &name) {
        const QString d = qEnvironmentVariable("RW_TEST_SHOTS");
        QTest::qWait(30);
        if (!d.isEmpty())
            QVERIFY(w->grab().save(d + '/' + name + ".png"));
    }
    template<class T> static T *with(QWidget *w, const QString &text) {
        for (T *b : w->findChildren<T *>())
            if (b->text() == text)
                return b;
        qFatal("no widget %s", qPrintable(text));
    }
    Vm make(const QString &id, const QString &name, const QString &folder = {}) {
        NewVmWizard w;
        w.show();
        auto *guests = qobject_cast<GuestPage *>(w.currentPage());
        if (!guests->choose(id))
            qFatal("no template %s", qPrintable(id));
        shot(&w, "wizard1-" + QString(id).replace('/', '-'));
        w.next();
        w.currentPage()->findChildren<QLineEdit *>().first()->setText(name);
        shot(&w, "wizard2-" + QString(id).replace('/', '-'));
        w.next();
        auto *files = qobject_cast<FilesPage *>(w.currentPage());
        if (!folder.isEmpty())
            files->lookIn(folder);
        shot(&w, "wizard3-" + QString(id).replace('/', '-'));
        w.accept();
        return w.vm;
    }
private slots:
    void initTestCase() {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp.path());
        QCoreApplication::setOrganizationName("test");
        QCoreApplication::setApplicationName("test");
        Settings::setLibrary(tmp.path() + "/library");
        Settings::setFolders(qEnvironmentVariable("RW_TEST_LEMU").split(':', Qt::SkipEmptyParts));
    }
    void emptyLibrary() {
        MainWindow m;
        m.show();
        shot(&m, "empty");
    }
    void wizardMakesVms() {
        if (Settings::emulators().tool("qemu-img").isEmpty())
            QSKIP("needs qemu-img");
        const QString kit = tmp.path() + "/kit";
        QDir().mkpath(kit);
        for (const char *n : {"Rev_3.3_v74.bin", "nvram.bin"}) {
            QFile f(kit + '/' + n);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write("kit") == 3);
        }
        const Vm next = make("next/ns33turbocolor", "NeXTSTEP on the desk", kit);
        QVERIFY(QFile::exists(next.dir + "/vm.json"));
        QVERIFY(QFile::exists(next.path("ns33.qcow2")));
        QCOMPARE(QFileInfo(next.path("Rev_3.3_v74.bin")).size(), 3);
        QVERIFY(next.missing().isEmpty());
        make("hppa/hpux1020", "HP-UX 10.20");
        make("sun4m/sol251", "Solaris 2.5.1");
        QCOMPARE(loadLibrary(Settings::library()).size(), 3);

        MainWindow m;
        m.show();
        m.select(next.dir);
        shot(&m, "main");
        SettingsDialog s;
        s.show();
        shot(&s, "settings");
    }
    // RW_TEST_SCRIPTS: a folder of run scripts to try.
    void engineChoice() {
        const QStringList folders = qEnvironmentVariable("RW_TEST_ENGINES").split(':', Qt::SkipEmptyParts);
        if (folders.isEmpty())
            QSKIP("RW_TEST_ENGINES is not set");
        const QStringList before = Settings::emulators().folders;
        Settings::setFolders(before + folders);
        const Emulators emus = Settings::emulators();
        if (Engine::find("iris", emus).isEmpty() || emus.tool("qemu-img").isEmpty())
            QSKIP("needs IRIS and qemu-img");
        Vm v = make("indy/irix65", "Indy", tmp.path());
        QCOMPARE(v.engine, "iris");
        QVERIFY(QFile::exists(v.path("irix65.raw")));
        const Vm octane = make("iris/octane-irix65", "Octane", tmp.path());
        QCOMPARE(octane.engine, "iris");
        {
            MainWindow m;
            m.show();
            shot(&m, "main-engines");
            SettingsDialog s;
            s.show();
            shot(&s, "settings-engines");
            Editor e(v);
            e.show();
            e.findChild<QListWidget *>()->setCurrentRow(1);
            shot(&e, "editor-iris");
        }
        // a qcow2 disk gets a raw copy, and stays
        QProcess p;
        p.start(emus.tool("qemu-img"), {"create", "-f", "qcow2", v.path("old.qcow2"), "8M"});
        QVERIFY(p.waitForFinished() && p.exitCode() == 0);
        for (const DriveInfo &d : v.options.drives())
            if (d.role == FileRef::Disk)
                v.options.setDriveFile(d, "old.qcow2", "qcow2");
        QCOMPARE(Engine::toConvert(v).size(), 1);
        QTimer answer;
        connect(&answer, &QTimer::timeout, [] {
            if (auto *b = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                b->button(QMessageBox::Yes)->click();
        });
        answer.start(50);
        QVERIFY(convertDisks(nullptr, v, emus));
        QVERIFY(Engine::toConvert(v).isEmpty());
        QCOMPARE(QFileInfo(v.path("old.raw")).size(), 8 << 20);
        QVERIFY(QFile::exists(v.path("old.qcow2")));
        Settings::setFolders(before);
    }
    void importWindow() {
        const QString from = qEnvironmentVariable("RW_TEST_SCRIPTS");
        if (from.isEmpty())
            QSKIP("RW_TEST_SCRIPTS is not set");
        Settings::setLibrary(tmp.path() + "/imported");
        ImportDialog d;
        d.show();
        d.add(findScripts(from));
        d.run();
        shot(&d, "import");
        for (const Vm &v : loadLibrary(Settings::library())) {
            qInfo().noquote() << v.name << '|' << v.arch << '|' << v.emulator << '|' << v.display;
            for (const Option &o : v.options)
                qInfo().noquote() << "   -" + o.name << o.value;
            for (const FileRef &f : v.missing())
                qInfo().noquote() << "   MISSING" << f.path;
        }
        Settings::setLibrary(tmp.path() + "/library");
    }
    void editorPages() {
        Vm v;
        for (const Template &t : loadTemplates())
            if (t.id == "hppa/hpux1020")
                v = t.instantiate();
        v.dir = tmp.path() + "/edited";
        const OptionList before = v.options;
        Editor e(v);
        e.show();
        for (int i = 0; i < 8; ++i) {
            e.showPage(i);
            shot(&e, QString("editor%1").arg(i));
        }
        QCOMPARE(e.vm.options, before);         // looking changes nothing

        e.showPage(3);
        with<QPushButton>(&e, "Add CD drive")->click();
        QCOMPARE(e.vm.options.drives().size(), 2);
        shot(&e, "editor2-cd");
    }
    void networkKeepsSettings() {
        Vm v;
        v.dir = tmp.path();
        v.name = "n";
        v.arch = "hppa";
        const QString nic = "user,model=tulip,net=192.168.1.0/24,hostfwd=tcp:127.0.0.1:10223-192.168.1.234:23,"
                            "hostfwd=udp::69-:69";
        v.options = {{"M", "B160L", true}, {"nic", nic, true}};
        Editor e(v);
        e.show();
        e.showPage(4);
        auto *box = e.findChildren<QComboBox *>().first();
        for (QComboBox *c : e.findChildren<QComboBox *>())
            if (c->findData("user") >= 0)
                box = c;
        const auto pick = [&](int n) { box->setCurrentIndex(n); emit box->activated(n); };
        pick(1);
        QVERIFY2(!e.vm.options[1].value.contains("hostfwd"), qPrintable(e.vm.options[1].value));
        QVERIFY(e.vm.options[1].value.contains("model=tulip"));
        pick(0);
        const Props p(e.vm.options[1].value);
        QCOMPARE(p.type(), "user");
        QCOMPARE(p.get("net"), "192.168.1.0/24");
        QCOMPARE(e.vm.options[1].value.count("hostfwd"), 2);
        with<QPushButton>(&e, "Add port")->click();
        QCOMPARE(e.vm.options[1].value.count("hostfwd"), 3);
        with<QPushButton>(&e, "Remove card")->click();
        QCOMPARE(e.vm.options[1], (Option{"nic", "none", true}));
    }
    void bootOrder() {
        Vm v;
        v.dir = tmp.path();
        v.name = "b";
        v.arch = "hppa";
        v.options = {{"M", "B160L", true}, {"boot", "c", true}, {"boot", "menu=off", true}};
        Editor e(v);
        e.show();
        QLineEdit *boot = nullptr;
        for (QLineEdit *l : e.findChildren<QLineEdit *>())
            if (l->placeholderText().contains("the CD on most"))
                boot = l;
        QVERIFY(boot);
        QCOMPARE(boot->text(), "c");
        boot->selectAll();
        QTest::keyClicks(boot, "d");
        QCOMPARE(e.vm.options[1].value, "order=d");
        QCOMPARE(e.vm.options[2].value, "menu=off");
    }
};
QTEST_MAIN(TestGui)
#include "test_gui.moc"
