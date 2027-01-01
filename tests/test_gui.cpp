// SPDX-License-Identifier: GPL-2.0-or-later
// The windows, driven off screen. RW_TEST_SHOTS: a folder for pictures.
#include "engine.h"
#include "keymap.h"
#include "guestbar.h"
#include "screen.h"
#include "controllers.h"
#include "editor.h"
#include "importdialog.h"
#include "import.h"
#include "exchangedialog.h"
#include "guestwindow.h"
#include "mainwindow.h"
#include "settingsdialog.h"
#include "ui.h"
#include "wizard.h"
#include <QStandardItemModel>
#include <QAction>
#include <QElapsedTimer>
#include <QClipboard>
#include <QHeaderView>
#include <QLocalSocket>
#include <QLocalServer>
#include <QTimer>
#include <QProcess>
#include <QMessageBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>
#include <QTreeWidget>
#include <QMenu>
#include <QSignalSpy>
#include <QTabWidget>
#include <QToolButton>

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
    // Goes through every page of a view-only editor and tries to change things.
    static void changesNothing(Editor &e) {
        const QJsonArray before = e.vm.options.toJson();
        const Vm was = e.vm;
        auto *list = e.findChild<QListWidget *>();
        for (int i = 0; i < list->count(); ++i) {
            if (!(list->item(i)->flags() & Qt::ItemIsEnabled))
                continue;
            e.showPage(i);
            for (QPushButton *b : e.findChildren<QPushButton *>())
                QVERIFY2(!b->isVisible() || !b->isEnabled() || b->text().contains("Close"), qPrintable(b->text()));
            for (QComboBox *c : e.findChildren<QComboBox *>())
                QVERIFY2(!c->isVisible() || !c->isEnabled(), qPrintable(c->currentText()));
            for (QSpinBox *s : e.findChildren<QSpinBox *>()) {
                QVERIFY(s->isReadOnly());
                QTest::keyClick(s, Qt::Key_Up);
            }
            for (QLineEdit *l : e.findChildren<QLineEdit *>())
                if (l->isVisible())
                    QTest::keyClicks(l, "9");
            for (QPlainTextEdit *t : e.findChildren<QPlainTextEdit *>())
                QTest::keyClicks(t, "9");
            for (QTableWidget *t : e.findChildren<QTableWidget *>()) {
                QCOMPARE(t->editTriggers(), QTableWidget::NoEditTriggers);
                if (t->isVisible())
                    for (int r = 0; r < t->rowCount(); ++r)
                        QVERIFY(!t->cellWidget(r, 1));
            }
        }
        QCOMPARE(e.vm.options.toJson(), before);
        QCOMPARE(e.vm.name, was.name);
        QCOMPARE(e.vm.notes, was.notes);
        QCOMPARE(e.vm.settings.toString(), was.settings.toString());
        QCOMPARE(e.vm.emulator, was.emulator);
        QCOMPARE(e.vm.engineProgram, was.engineProgram);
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
        shot(&w, "wizard-net-" + QString(id).replace('/', '-'));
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
    // VMs are dragged into another order, which stays; new ones go to the end.
    void dragOrder() {
        const QString before = Settings::library(), root = tmp.path() + "/order";
        Settings::setLibrary(root);
        const auto add = [&](const QString &n) {
            Vm v;
            v.dir = root + '/' + n;
            v.name = n;
            v.arch = "hppa";
            QVERIFY(QDir().mkpath(v.dir) && v.save());
        };
        const auto names = [&] {
            QStringList l;
            for (const Vm &v : loadLibrary(root))
                l << v.name;
            return l.join(' ');
        };
        for (const char *n : {"a", "b", "c", "d"})
            add(n);
        QCOMPARE(names(), "a b c d");
        {
            MainWindow m;
            m.show();
            auto *list = m.findChild<QListWidget *>();
            // What a drop does; off screen Qt cannot drag.
            QCOMPARE(list->dragDropMode(), QAbstractItemView::InternalMove);
            QVERIFY(!(list->item(0)->flags() & Qt::ItemIsDropEnabled));
            QVERIFY(list->model()->moveRows({}, 0, 1, {}, 3));
            QCOMPARE(names(), "b c a d");
            QCOMPARE(list->currentItem()->text().section('\n', 0, 0), "a");
            QVERIFY(list->model()->moveRows({}, 3, 1, {}, 0));
            QCOMPARE(names(), "d b c a");
            m.reload();
            QCOMPARE(list->count(), 4);
            QCOMPARE(list->item(0)->text().section('\n', 0, 0), "d");
        }
        QVERIFY(saveOrder(root, {"d", "gone", "b"}));
        add("0");
        QCOMPARE(names(), "d b 0 a c");
        Settings::setLibrary(before);
    }
    // A VM of another emulator that is there and has all it needs: no lemu to ask.
    void otherEngine() {
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/other");
        QFile program(tmp.path() + "/es40");
        QVERIFY(program.open(QIODevice::WriteOnly) && program.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        Vm v;
        v.dir = tmp.path() + "/other/es40";
        v.name = "Alpha";
        v.arch = "alpha";
        v.engine = "es40";
        v.engineProgram = program.fileName();
        QVERIFY(QDir().mkpath(v.dir));
        QVERIFY(v.save());
        {
            MainWindow m;                       // the first VM is shown at once
            m.show();
            shot(&m, "main-es40");
        }
        Settings::setLibrary(before);
    }
    // RW_TEST_LIBRARY: a library whose VMs are all looked at, and not changed.
    void everyVm() {
        const QString real = qEnvironmentVariable("RW_TEST_LIBRARY"), before = Settings::library();
        if (real.isEmpty())
            QSKIP("RW_TEST_LIBRARY is not set");
        // Copies of the settings: a second look at a running VM would take its record away.
        const QString library = tmp.path() + "/every";
        for (const QString &d : QDir(real).entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (QFile::exists(real + '/' + d + "/vm.json")) {
                QVERIFY(QDir().mkpath(library + '/' + d));
                QVERIFY(QFile::copy(real + '/' + d + "/vm.json", library + '/' + d + "/vm.json"));
            }
        Settings::setLibrary(library);
        {
            MainWindow m;
            m.show();
            for (const Vm &v : loadLibrary(library)) {
                qInfo("%s", qPrintable(v.name));
                m.select(v.dir);
                auto *tabs = m.findChild<QTabWidget *>();
                for (int i = 0; i < tabs->count(); ++i) {
                    tabs->setCurrentIndex(i);
                    QTest::qWait(20);
                }
                tabs->setCurrentIndex(0);
                Editor e(v);
                e.show();
                for (int i = 0; i < e.findChild<QListWidget *>()->count(); ++i) {
                    e.showPage(i);
                    QTest::qWait(20);
                }
                QCOMPARE(e.vm.options, v.options);
                Editor look(v, nullptr, Editor::View);
                look.show();
                changesNothing(look);
            }
        }
        Settings::setLibrary(before);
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
        const Vm sun = make("sun4m/sol251", "Solaris 2.5.1");
        QFile nv(sun.path("nvram.bin"));
        QVERIFY(nv.open(QIODevice::ReadOnly));
        QCOMPARE(nv.readAll(), sun.options.newNvram(8192));
        QVERIFY(sun.options.newNvram(8192).contains("disk net"));
        // qcow2 has the disk's size at byte 24, big endian
        const auto gb = [](const QString &file) {
            QFile f(file);
            return f.open(QIODevice::ReadOnly) && f.seek(24) ? f.read(8).toHex().toULongLong(nullptr, 16) >> 30 : 0;
        };
        QCOMPARE(gb(next.path("ns33.qcow2")), 2);
        QCOMPARE(gb(make("nextstep/ns33scsi", "NeXTSTEP on SCSI").path("ns33scsi.qcow2")), 1);
        QCOMPARE(loadLibrary(Settings::library()).size(), 4);

        MainWindow m;
        m.show();
        m.select(next.dir);
        shot(&m, "main");
        SettingsDialog s;
        s.show();
        shot(&s, "settings");
    }
    // More disks and network cards than the system's settings have, before the VM is made.
    void wizardExtras() {
        const QString lemu = Settings::emulators().find("i386");
        if (lemu.isEmpty() || Settings::emulators().tool("qemu-img").isEmpty())
            QSKIP("needs lemu for i386 and qemu-img");
        const QString before = Settings::library();
        const auto back = qScopeGuard([&] { Settings::setLibrary(before); });
        Settings::setLibrary(tmp.path() + "/extras");
        const QString old = tmp.path() + "/old.img", cd = tmp.path() + "/cd.iso";
        for (const QString &n : {old, cd}) {
            QFile f(n);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.resize(1 << 20));
        }
        const auto button = [](QWidget *w, const QString &text) {
            for (auto *b : w->findChildren<QPushButton *>())
                if (b->text() == text)
                    return b;
            return static_cast<QPushButton *>(nullptr);
        };
        for (const char *id : {"empty/i386", "nextstep/ns33pc"}) {
            NewVmWizard w;
            w.show();
            QVERIFY(qobject_cast<GuestPage *>(w.currentPage())->choose(id));
            w.next();
            const auto edits = w.currentPage()->findChildren<QLineEdit *>();
            edits[0]->setText("Extras " + QString(id).section('/', 1));
            edits.last()->setText(cd);
            w.next();
            auto *net = qobject_cast<NetworkPage *>(w.currentPage());
            QVERIFY(net);
            const auto cards = w.vm.options.nics().size();
            button(net, "Add card")->click();
            QCOMPARE(w.vm.options.nics().size(), cards + 1);
            net->box->model->setCurrentText("pcnet");
            QCOMPARE(w.vm.options.nics().last().model, "pcnet");
            QCOMPARE(w.vm.options.nics().last().type, "user");
            shot(&w, "extras-net");
            w.next();
            auto *files = qobject_cast<FilesPage *>(w.currentPage());
            QVERIFY(files);
            const auto own = std::count_if(files->rows.begin(), files->rows.end(),
                                           [](const auto &r) { return r.ref.role == FileRef::Disk; });
            QTimer::singleShot(0, [&] {         // the button's own dialog
                auto *d = qobject_cast<NewDiskDialog *>(QApplication::activeModalWidget());
                if (d)
                    d->accept();
            });
            button(files, "Add new disk...")->click();
            QCOMPARE(files->extras.size(), 1);
            QCOMPARE(files->extras[0].file, "disk1.qcow2");
            QVERIFY(!files->add({"DISK1.qcow2", "qcow2", 1}).isEmpty());        // the name is in use
            QCOMPARE(files->add({old, "raw"}), QString());
            const bool full = !files->add({"more.qcow2", "qcow2", 1}).isEmpty();
            QCOMPARE(full, own + 3 > 3);        // two IDE channels, one place has the CD drive
            QCOMPARE(files->extras.size(), full ? 2 : 3);
            files->copyDisks->setChecked(true);
            shot(&w, "extras-files");
            w.accept();
            QCOMPARE(w.result(), int(QDialog::Accepted));
            QVERIFY(QFile::exists(w.vm.path("disk1.qcow2")));
            QCOMPARE(QFileInfo(w.vm.path("old.img")).size(), 1 << 20);
            QVERIFY(QFile::exists(old));
            QStringList places;
            int disks = 0;
            for (const DriveInfo &d : w.vm.options.drives(w.vm.arch)) {
                disks += d.role == FileRef::Disk;
                places << d.place;
            }
            QCOMPARE(disks, own + files->extras.size());
            QCOMPARE(places.removeDuplicates(), 0);
            QVERIFY(w.vm.missing().isEmpty());

            Vm v = w.vm;                        // lemu takes it all
            v.display = "none";
            QVERIFY(v.save());
            Runner run(v.dir);
            Launch launch;
            QString e;
            QVERIFY2(Engine::prepare(v, lemu, &launch, &e), qPrintable(e));
            launch.args << Lemu::probe(lemu)->launchArgs;
            QVERIFY(launch.qmpSocket && launch.args.join(' ').contains("disk1.qcow2"));
            QVERIFY2(run.start(launch, &e), qPrintable(e));
            QTest::qWait(1000);                 // it would end at once over a wrong option
            QFile log(run.logFile());
            const QByteArray said = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
            QVERIFY2(run.state() != Runner::Stopped, qPrintable(said + launch.args.join(' ')));
            QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Running, 10000);
            run.powerOff();
            QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Stopped, 5000);
        }
    }
    // Clicks "Add SCSI controller..." and takes this card in its dialog.
    void addCard(ControllerBox *box, const QString &type, const QString &rom = {}, const QString &picture = {}) {
        QTimer::singleShot(0, [=] {
            auto *d = qobject_cast<AddControllerDialog *>(QApplication::activeModalWidget());
            if (!d)
                return;
            d->card->setCurrentIndex(d->card->findData(type));
            d->romFile->setText(rom);
            if (!picture.isEmpty())
                shot(d, picture);
            d->accept();
        });
        with<QPushButton>(box, "Add SCSI controller...")->click();
    }
    void scsiController() {
        const QString lemu = Settings::emulators().find("i386");
        if (lemu.isEmpty() || Settings::emulators().tool("qemu-img").isEmpty())
            QSKIP("needs lemu for i386 and qemu-img");
        const QString before = Settings::library();
        const auto back = qScopeGuard([&] { Settings::setLibrary(before); });
        Settings::setLibrary(tmp.path() + "/scsi");
        const QString rom = tmp.path() + "/card.bin", old = tmp.path() + "/old2.img";
        for (const QString &n : {rom, old}) {
            QFile f(n);
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(QByteArray(16384, '\0')) == 16384);
        }
        NewVmWizard w;
        w.show();
        QVERIFY(qobject_cast<GuestPage *>(w.currentPage())->choose("empty/i386"));
        w.next();
        w.currentPage()->findChildren<QLineEdit *>().first()->setText("Scsi");
        w.next();
        w.next();
        auto *files = qobject_cast<FilesPage *>(w.currentPage());
        QVERIFY(files);
        auto *box = files->controllers;
        QVERIFY(box->isVisible());
        QCOMPARE(box->current(), OptionList::ide);
        const auto size = w.vm.options.size();
        addCard(box, "aha154x", rom, "scsi-card");
        QCOMPARE(w.vm.options.size(), size + 1);
        QCOMPARE(box->current(), "scsi0.0");
        w.back();                               // and it is gone again
        QCOMPARE(w.vm.options.size(), size);
        w.next();
        QCOMPARE(box->current(), OptionList::ide);
        addCard(box, "aha154x", rom);
        QVERIFY(AddControllerDialog::choices(*Lemu::probe(lemu), w.vm.options).first().type != "aha154x");
        QTimer::singleShot(0, [] {
            if (auto *d = qobject_cast<NewDiskDialog *>(QApplication::activeModalWidget()); d && d->findChild<ScsiSize *>())
                d->accept();
        });
        with<QPushButton>(files, "Add new disk...")->click();
        QCOMPARE(files->extras.size(), 1);
        QCOMPARE(files->extras[0].on, "scsi0.0");
        QCOMPARE(files->add({old, "raw", 0, OptionList::ide}), QString());
        shot(&w, "scsi-wizard");
        QTimer::singleShot(0, [] {              // a disk still needs it
            if (auto *m = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                m->accept();
        });
        with<QPushButton>(box, "Remove controller")->click();
        QCOMPARE(w.vm.options.size(), size + 1);
        w.accept();
        QCOMPARE(w.result(), int(QDialog::Accepted));
        QVERIFY(QFile::exists(w.vm.path("card.bin")));
        QCOMPARE(w.vm.options[size].value, "aha154x,id=scsi0,irq=9,romfile=card.bin");
        QVERIFY(w.vm.missing().isEmpty());

        Editor e(w.vm);
        e.show();
        e.showPage(3);
        box = e.findChild<ControllerBox *>();
        QVERIFY(box->isVisible());
        QCOMPARE(box->current(), OptionList::ide);          // where the last disk is
        addCard(box, "lsi53c895a");
        QCOMPARE(box->current(), "scsi1.0");
        with<QPushButton>(&e, "Add CD drive")->click();
        QCOMPARE(e.vm.options.last().value, "scsi-cd,bus=scsi1.0,drive=cd0,scsi-id=6");
        auto *on = e.findChild<QComboBox *>("on");
        QVERIFY(on->isVisible() && on->isEnabled());
        QCOMPARE(on->currentData().toString(), "scsi1.0");
        QCOMPARE(on->count(), 3);
        shot(&e, "scsi-editor");
        for (const QString &to : {QString("scsi0.0"), OptionList::ide, QString("scsi1.0")}) {
            const int row = on->findData(to);
            on->setCurrentIndex(row);
            emit on->activated(row);
            QCOMPARE(on->currentData().toString(), to);     // the same drive is still selected
            const auto drives = e.vm.options.drives("i386");
            const auto cd = std::find_if(drives.begin(), drives.end(), [](const DriveInfo &d) { return d.role == FileRef::Cdrom; });
            QCOMPARE(cd->bus == DriveInfo::Ide ? OptionList::ide : cd->group, to);
        }
        addCard(box, "megasas");
        const auto n = e.vm.options.size();
        with<QPushButton>(box, "Remove controller")->click();
        QCOMPARE(e.vm.options.size(), n - 1);
        QCOMPARE(e.vm.options.scsiCards().size(), 2);
        Editor look(e.vm, nullptr, Editor::View);
        look.show();
        look.showPage(3);
        QVERIFY(!look.findChild<ControllerBox *>()->isVisible());
        QVERIFY(look.findChild<QComboBox *>("on")->isVisible() && !look.findChild<QComboBox *>("on")->isEnabled());

        Vm v = e.vm;                            // lemu takes it all
        v.display = "none";
        QVERIFY(v.save());
        Runner run(v.dir);
        Launch launch;
        QString error;
        QVERIFY2(Engine::prepare(v, lemu, &launch, &error), qPrintable(error));
        launch.args << Lemu::probe(lemu)->launchArgs;
        QVERIFY2(run.start(launch, &error), qPrintable(error));
        QTest::qWait(1000);
        QFile log(run.logFile());
        const QByteArray said = log.open(QIODevice::ReadOnly) ? log.readAll() : QByteArray();
        QVERIFY2(run.state() != Runner::Stopped, qPrintable(said + launch.args.join(' ')));
        QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Running, 10000);
        run.powerOff();
        QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Stopped, 5000);

        // only what the machine has slots for, and not where there is no IDE
        OptionList isa{{"M", "isapc", true}};
        const auto cards = AddControllerDialog::choices(*Lemu::probe(lemu), isa);
        QCOMPARE(cards.size(), 1);
        ControllerBox sun(&isa);
        sun.setVm({}, "sparc", true);
        QVERIFY(sun.isHidden() && sun.current().isEmpty());
    }
    // A lemu can lack some connections, as the one for Windows has no bridge.
    void networkChoices() {
        const auto can = [](const NetworkBox &b, const QString &type) {
            const int n = b.backend->findData(type);
            return n >= 0 && b.backend->model()->flags(b.backend->model()->index(n, 0)).testFlag(Qt::ItemIsEnabled);
        };
#ifdef Q_OS_MACOS
        const QString bridge = "vmnet-bridged";
#else
        const QString bridge = "bridge";
#endif
        OptionList o{{"nic", "user", true}};
        auto l = QSharedPointer<Lemu>::create();
        l->netdevs = {"socket", "tap", "user"};
        NetworkBox b(&o);
        b.setLemu(l, true);
        b.fill();
        QVERIFY(can(b, "user") && !can(b, bridge));
        QVERIFY(b.backend->itemText(b.backend->findData(bridge)).endsWith("(not in this lemu)"));
        b.show();
        b.backend->setFocus();
        QTest::keyClick(b.backend, Qt::Key_Down);           // the keyboard cannot get there either
        QVERIFY(b.backend->currentData() != bridge);
        shot(&b, "network-grey");
        o = {{"nic", bridge, true}};            // a VM that came from elsewhere shows what is wrong
        b.fill();
        QCOMPARE(b.backend->currentData().toString(), bridge);
        QVERIFY(!can(b, bridge));
        b.setLemu(l, false);                    // another emulator runs it
        b.fill();
        QVERIFY(can(b, bridge));
        const auto real = Lemu::probe(Settings::emulators().find("i386"));
        if (!real)
            QSKIP("no lemu for i386");
        qInfo() << real->netdevs;
        QVERIFY(real->netdevs.contains("user"));
        b.setLemu(real, true);
        b.fill();
        QCOMPARE(can(b, bridge), real->netdevs.contains(bridge));
#ifdef Q_OS_WIN
        QVERIFY(!can(b, "bridge"));
#endif
    }
    void directCpu() {
        const Emulators emus = Settings::emulators();
        const QString plain = emus.find("i386", "pc");
        if (plain.isEmpty())
            QSKIP("no lemu for i386");
        Vm v;
        v.arch = "i386";
        v.options = OptionList{{"M", "pc,usb=off"}, {"m", "64"}};
        const bool can = !emus.findDirect("i386", "pc").isEmpty();
        {
            Editor e(v);
            e.show();
            auto *c = e.findChild<QComboBox *>("direct");
            QVERIFY(c && c->isVisible());
            QCOMPARE(c->currentText(), "Emulated");
            QCOMPARE(c->count(), 2);
            QCOMPARE(qobject_cast<QStandardItemModel *>(c->model())->item(1)->isEnabled(), can);
            qInfo() << c->itemText(1) << emus.findDirect("i386", "pc");
            if (can) {
                c->setCurrentIndex(1);
                emit c->activated(1);
                QVERIFY(!e.vm.options.direct().isEmpty());
                QCOMPARE(e.vm.options.value("cpu"), "qemu32");
                QCOMPARE(Engine::program(e.vm, emus), emus.findDirect("i386", "pc", e.vm.options.direct()));
                QCOMPARE(c->currentIndex(), 1);
            }
            shot(&e, "direct-cpu");
        }
        // set on another computer: said to be impossible here, and kept
        v.options.setDirect("nvmm");
        QCOMPARE(Engine::program(v, emus), plain);
        Editor e(v);
        e.show();
        auto *c = e.findChild<QComboBox *>("direct");
        QCOMPARE(c->currentData().toString(), "nvmm");
        QVERIFY(c->currentText().contains("not possible here"));
        c->setCurrentIndex(0);
        emit c->activated(0);
        QVERIFY(e.vm.options.direct().isEmpty());
        Vm sun;
        sun.arch = "sparc";
        Editor s(sun);
        s.show();
        QVERIFY(!s.findChild<QComboBox *>("direct")->isVisible());
#ifndef Q_OS_WIN
        // only qemu-system-x86_64 has one, as in lemu for Windows
        QTemporaryDir d;
        const QString fake = d.filePath("qemu-system-x86_64");
        QFile f(fake);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("#!/bin/sh\n[ \"$*\" = '-accel help' ] && printf 'Accelerators:\\ntcg\\nwhpx\\n' && exit\nexec " + shellQuote(plain).toUtf8() + " \"$@\"\n");
        f.close();
        f.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const Emulators more(QStringList{d.path()} + emus.folders);
        QCOMPARE(directAccels(fake), QStringList{"whpx"});
        QCOMPARE(more.findDirect("i386", "pc"), fake);
        QCOMPARE(more.findDirect("i386", "pc", "kvm"), QString());
        QCOMPARE(more.findDirect("sparc", "SS-20"), QString());
        v.options.setDirect("whpx");
        QCOMPARE(Engine::program(v, more), fake);
        v.options.setDirect("");
        QCOMPARE(Engine::program(v, more), plain);
#endif
    }
    // Two sun4u machines: a system goes from one to the other with its settings.
    void ultraChoice() {
        const Emulators emus = Settings::emulators();
        if (!emus.has("sparc64", "ultra2"))
            QSKIP("no lemu with the Ultra 2");
        NewVmWizard w;
        w.show();
        QVERIFY(qobject_cast<GuestPage *>(w.currentPage())->choose("sun4u/sol8"));
        shot(&w, "ultra-guest");
        w.next();
        QComboBox *box = nullptr;
        for (QComboBox *c : w.currentPage()->findChildren<QComboBox *>())
            if (c->findData("ultra2") >= 0)
                box = c;
        QVERIFY(box);
        QCOMPARE(box->currentText(), "sun4u - Sun Ultra 5 (sun4u, PCI)");
        const auto pick = [&](const char *m) {
            box->setCurrentIndex(box->findData(QLatin1StringView(m)));
            emit box->activated(box->currentIndex());
        };
        pick("ultra2");
        shot(&w, "ultra-basics");
        QCOMPARE(w.vm.templateId, "ultra2/sol8");
        QCOMPARE(w.vm.name, "Solaris 8 SPARC ULTRA2");
        pick("sun4u");
        QCOMPARE(w.vm.templateId, "sun4u/sol8");
        pick("ultra2");
        w.next();
        w.next();
        shot(&w, "ultra-files");
        QCOMPARE(w.vm.machine(), "ultra2");
        QCOMPARE(w.vm.options.drives().size(), 2);
        QVERIFY(Lemu::probe(Engine::program(w.vm, emus))->machine("ultra2"));
    }
    // RW_TEST_SCRIPTS: a folder of run scripts to try.
    // A pretend server that sends its data in awkward pieces.
    // A guest that starts in text mode and then switches to its graphics driver.
    void fitWindow() {
#ifdef Q_OS_WIN
        QSKIP("a QLocalServer is something else here");
#endif
        const auto hex = [](const char *h) { return QByteArray::fromHex(h); };
        const QString name = QDir::tempPath() + "/rws-fit-" + QString::number(QCoreApplication::applicationPid());
        QLocalServer server;
        QVERIFY(server.listen(name));
        ScreenPanel p("Separate window");
        p.resize(500, 400);
        p.show();
        QVERIFY(!p.fit->isEnabled());
        p.view->open(name);
        QTRY_VERIFY(server.hasPendingConnections());
        QLocalSocket *c = server.nextPendingConnection();
        const auto mode = [&](const char *size) {
            c->write(hex("00000001" "00000000") + hex(size) + hex("ffffff21"));
            c->flush();
        };
        c->write("RFB 003.008\n" + hex("0101" "00000000" "028001e0") + QByteArray(16, 0) + hex("00000002") + "hi");
        QTRY_COMPARE(p.fit->text(), "Fit to 640 x 480");
        QVERIFY(p.fit->isEnabled());
        p.fit->click();
        QCOMPARE(p.view->size(), QSize(640, 480));
        QVERIFY(!p.fit->isEnabled());           // nothing left to do
        mode("02bc01f4");
        QTRY_COMPARE(p.fit->text(), "Fit to 700 x 500");
        QCOMPARE(p.view->size(), QSize(640, 480));      // only when asked
        p.fit->click();
        QCOMPARE(p.view->size(), QSize(700, 500));
        mode("028001e0");                       // smaller again
        QTRY_VERIFY(p.fit->isEnabled());
        p.fit->click();
        QCOMPARE(p.view->size(), QSize(640, 480));
        shot(&p, "fit");
        const QRect room = p.screen()->availableGeometry();
        if (room.width() < 1920) {              // more than the desktop has
            mode("078004b0");
            QTRY_COMPARE(p.fit->text(), "Fit to 1920 x 1200");
            p.fit->click();
            QVERIFY(room.contains(p.frameGeometry()));
            QVERIFY(p.view->width() > 640);
            QVERIFY(qAbs(p.view->width() * 1200 - p.view->height() * 1920) < 2 * 1920);
            shot(&p, "fit-large");
            mode("028001e0");
            QTRY_COMPARE(p.fit->text(), "Fit to 640 x 480");
        }
        p.showMaximized();
        QTRY_VERIFY(p.view->width() != 640);
        p.fit->click();
        QTRY_COMPARE(p.view->size(), QSize(640, 480));
        QVERIFY(!p.isMaximized());
    }
    void screenProtocol() {
#ifdef Q_OS_WIN
        QSKIP("a QLocalServer is something else here");
#endif
        const auto hex = [](const char *h) { return QByteArray::fromHex(h); };
        const QString name = QDir::tempPath() + "/rws-test-" + QString::number(QCoreApplication::applicationPid());
        QLocalServer server;
        QVERIFY(server.listen(name));
        ScreenView v;
        v.resize(400, 300);
        v.show();
        v.open(name);
        QTRY_VERIFY(server.hasPendingConnections());
        QLocalSocket *c = server.nextPendingConnection();
        const auto say = [&](const QByteArray &b) {
            for (int at = 0, n = 1; at < b.size(); at += n, n = n % 7 + 1) {
                c->write(b.mid(at, n));
                c->flush();
                QCoreApplication::processEvents();
            }
        };
        QByteArray got;
        const QByteArray awake = hex("ff000000" "0000ff13" "00000000");
        const auto hear = [&](int n) {
            QElapsedTimer t;
            t.start();
            while (got.size() < n && t.elapsed() < 3000) {
                QTest::qWait(1);
                got += c->readAll();
                got.replace(awake, QByteArray());
            }
            const QByteArray b = got.left(n);
            got.remove(0, n);
            return b;
        };
        say("RFB 003.008\n");
        QCOMPARE(hear(12), QByteArray("RFB 003.008\n"));
        say(hex("0101"));
        QCOMPARE(hear(1), hex("01"));
        say(hex("00000000"));
        QCOMPARE(hear(1), hex("01"));
        say(hex("00040003") + QByteArray(16, 0) + hex("00000002") + "hi");
        QCOMPARE(hear(20).left(8), hex("0000000020180001"));
        QCOMPARE(hear(4 + 6 * 4).left(4), hex("02000006"));
        QCOMPARE(hear(10), hex("03000000000000040003"));
        QCOMPARE(v.image().size(), QSize(4, 3));
        // two pixels, then a copy of them, extended keys and a hardware cursor
        say(hex("00000004" "0001000000020001" "00000000" "0000ff00" "00ff0000"
                "0002000200020001" "00000001" "00010000"
                "0000000000000000" "fffffefe"
                "0001000000020001" "ffffff11" "ffffff00" "00000000" "80"));
        QCOMPARE(hear(10), hex("03010000000000040003"));
        QCOMPARE(v.image().pixel(1, 0), 0xffff0000);
        QCOMPARE(v.image().pixel(2, 0), 0xff00ff00);
        QCOMPARE(v.image().pixel(2, 2), 0xffff0000);
        QCOMPARE(v.image().pixel(3, 2), 0xff00ff00);
        QVERIFY(v.pointerHidden());
        // clipboard text and a bell in between, then another size
        say(hex("03000000" "00000003") + "abc" + hex("02") + hex("00000001" "0000000000080006" "ffffff21"));
        QCOMPARE(hear(10), hex("03000000000000080006"));
        QCOMPARE(v.image().size(), QSize(8, 6));

        QTest::mouseClick(&v, Qt::LeftButton);  // takes the mouse only
        QVERIFY(v.captured());
        v.moveBy(-3, 5);
        QCOMPARE(hear(6), hex("05007ffc8004"));
        QTest::mouseClick(&v, Qt::RightButton);
        QCOMPARE(hear(12), hex("05047fff7fff" "05007fff7fff"));
        v.key(0x1e, 'a', true);
        QCOMPARE(hear(12), hex("ff000001" "00000061" "0000001e"));
        v.key(0x1d, 0, true);
        v.key(0x38, 0, true);
        QVERIFY(v.captured());
        v.key(0x38, 0, false);                  // control and alt: let go
        QVERIFY(!v.captured());
        const QByteArray up = hear(5 * 12);     // nothing may stay held
        for (const char *k : {"0000001e", "0000001d", "00000038"})
            QVERIFY2(up.contains(hex(k)), k);
        QCOMPARE(up.count(hex("ff000000")), 3);

        say(hex("00000001" "0001000000080006" "fffffeff"));
        hear(10);
        QVERIFY(v.absolute());
        QTest::mouseMove(&v, QPoint(200, 150));
        QCOMPARE(hear(6), hex("050000040003"));
        c->disconnectFromServer();              // it tries again
        QTRY_VERIFY(server.hasPendingConnections());
        v.open({});
        QVERIFY(v.image().isNull());
    }
    void screenKeys() {
        // key positions of this platform, eg A and Return
        ScreenView v;
        v.resize(100, 100);
#ifdef Q_OS_MACOS
        QCOMPARE(int(macKeys[0]), 0x1e);
        QCOMPARE(int(macKeys[36]), 0x1c);
        QCOMPARE(int(macKeys[55]), 0xdb);
        QCOMPARE(int(macKeys[126]), 0xc8);
#endif
        QCOMPARE(int(linuxKeys[30]), 0x1e);
        QCOMPARE(int(linuxKeys[28]), 0x1c);
        QCOMPARE(int(linuxKeys[125]), 0xdb);
        QCOMPARE(int(linuxKeys[103]), 0xc8);
    }
    void screenPlace() {
        QCOMPARE(windowsKey(0x1e), 0x1e);       // A
        QCOMPARE(windowsKey(0x11d), 0x9d);      // right Control
        QCOMPARE(windowsKey(0x148), 0xc8);      // up
        QCOMPARE(windowsKey(0x145), 0x45);
        Vm v;
        v.arch = "sparc";
        v.options = {{"M", "SS-20", true}, {"vga", "cg14", true}};
        QVERIFY(v.place("app") == "app" && v.place("own") == "own" && v.place("window") == "window");
        v.display = "cocoa,show-cursor=off";
        QVERIFY(v.place("app") == "app");
        v.display = "none";
        QVERIFY(v.place("app") == "window");
        v.screen = "app";
        QVERIFY(v.place("window") == "app");
        v.display.clear();
        v.screen.clear();
        v.options[1].value = "radeon";
        QVERIFY(v.place("app") == "window");
        v.engine = "previous";
        v.screen = "app";
        QVERIFY(v.place("app") == "window");
    }
    // A real PC in lemu, from the window's Start to typing "quit" in its monitor.
    void screenOfRealVm() {
        if (Settings::emulators().find("i386").isEmpty())
            QSKIP("no lemu for i386");
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/screens");
        Vm pc;
        pc.dir = Settings::library() + "/pc";
        pc.name = "PC";
        pc.arch = "i386";
        pc.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "none", true}, {"audio", "none", true}, {"monitor", "vc", true}, {"serial", "none", true}};
        QVERIFY(pc.save());
        {
            MainWindow m;
            m.show();
            auto *view = m.findChild<ScreenView *>();
            const auto action = [&](const QString &text) {
                for (QAction *a : m.findChildren<QAction *>())
                    if (a->text() == text)
                        return a;
                return static_cast<QAction *>(nullptr);
            };
            QVERIFY(!view->isVisible());
            action("Start")->trigger();
            const auto lit = [&] {
                const QImage i = view->image().scaled(64, 48);
                for (int y = 0; y < i.height(); ++y)
                    for (int x = 0; x < i.width(); ++x)
                        if (i.pixel(x, y) & 0xffffff)
                            return true;
                return false;
            };
            QTRY_VERIFY_WITH_TIMEOUT(view->isVisible() && lit(), 10000);
            QTRY_VERIFY(action("Pause")->isEnabled());
            shot(&m, "screen-pc");
            // closing asks, as it would be left without a window
            QTimer::singleShot(200, [] {
                if (auto *b = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                    b->button(QMessageBox::Cancel)->click();
            });
            QVERIFY(!m.close());
            QVERIFY(m.isVisible());
            const QString socket = view->socketName();
            QVERIFY(QFile::exists(socket));
            view->showConsole(2);
            QTRY_VERIFY_WITH_TIMEOUT(view->image().size() == QSize(640, 384) && lit(), 1500);
            shot(&m, "screen-monitor");
            const QList<std::pair<int, char>> keys{{0x10, 'q'}, {0x16, 'u'}, {0x17, 'i'}, {0x14, 't'}, {0x1c, 0}};
            for (const auto &[k, c] : keys) {
                view->key(k, quint32(c), true);
                view->key(k, 0, false);
            }
            QTRY_VERIFY_WITH_TIMEOUT(action("Start")->isEnabled(), 5000);
            QVERIFY(!view->isVisible());
            QVERIFY(!QFile::exists(socket));
            QVERIFY(!QApplication::activeModalWidget());
        }
        Settings::setLibrary(before);
    }
    // Drives, screenshot, keys and network of a real PC that starts from the network.
    void separateWindow() {
        if (Settings::emulators().find("i386").isEmpty())
            QSKIP("no lemu for i386");
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/windows");
        for (const char *name : {"One", "Two"}) {
            Vm pc;
            pc.dir = Settings::library() + '/' + name;
            pc.name = name;
            pc.arch = "i386";
            pc.screen = pc.name == "One" ? "own" : "app";
            pc.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "user", true}, {"audio", "none", true}, {"serial", "none", true}};
            QVERIFY(pc.save());
        }
        {
            MainWindow m;
            m.show();
            auto *list = m.findChild<QListWidget *>();
            auto *tab = m.findChild<ScreenView *>();
            const auto action = [&](const QString &text) {
                for (QAction *a : m.findChildren<QAction *>())
                    if (a->text() == text)
                        return a;
                return static_cast<QAction *>(nullptr);
            };
            const auto window = [&]() -> GuestWindow * {
                for (QWidget *w : QApplication::topLevelWidgets())
                    if (auto *g = qobject_cast<GuestWindow *>(w); g && g->isVisible())
                        return g;
                return nullptr;
            };
            const auto press = [](QWidget *w, const QString &text) {
                for (QPushButton *b : w->findChildren<QPushButton *>())
                    if (b->text() == text && b->isEnabled()) {
                        b->click();
                        return true;
                    }
                return false;
            };
            const auto lit = [](const ScreenView *v) {      // the BIOS has written something
                const QImage i = v->image().scaled(64, 48);
                for (int y = 0; y < i.height(); ++y)
                    for (int x = 0; x < i.width(); ++x)
                        if (i.pixel(x, y) & 0xffffff)
                            return true;
                return false;
            };
            const auto answer = [](const QString &button) {
                QTimer::singleShot(200, [button] {
                    if (auto *b = qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))
                        for (QAbstractButton *x : b->buttons())
                            if (x->text().remove('&') == button)
                                return x->click();
                });
            };
            list->setCurrentRow(0);
            action("Start")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(window() && lit(window()->panel->view), 10000);
            QPointer<GuestWindow> one = window();
            QCOMPARE(one->windowTitle(), "One");
            QVERIFY(!tab->isVisible());
            list->setCurrentRow(1);             // both at once, each in its place
            action("Start")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(tab->isVisible() && lit(tab), 10000);
            QVERIFY(one && one->isVisible());
            shot(one, "window-own");
            one->resize(one->size() - QSize(150, 60));
            QTRY_VERIFY(one->panel->fit->isEnabled());
            QVERIFY(one->panel->fit->text().contains(QString::number(one->panel->view->image().width())));
            one->panel->fit->click();
            QCOMPARE(one->panel->view->height(), one->panel->view->image().height());
            QVERIFY(one->panel->view->width() >= one->panel->view->image().width());
            QVERIFY(!one->panel->fit->isEnabled());
            QTRY_VERIFY(press(one, "Pause"));
            QTRY_VERIFY(press(one, "Resume"));
            QVERIFY(action("Pause"));           // the other one was not touched
            // docked by the button, out again, docked by closing
            QVERIFY(press(one, "Back to main window"));
            QTRY_VERIFY(!one);
            QCOMPARE(list->currentRow(), 0);
            QTRY_VERIFY_WITH_TIMEOUT(tab->isVisible() && lit(tab), 5000);
            shot(&m, "window-docked");
            m.resize(m.size() + QSize(0, 60));  // the Screen tab has the button too
            QTRY_VERIFY(m.findChild<ScreenPanel *>()->fit->isEnabled());
            m.findChild<ScreenPanel *>()->fit->click();
            QVERIFY(tab->height() < tab->image().height() + 60);
            // its own buttons, in the row above the tabs
            auto *row = m.findChild<GuestBar *>();
            const auto runs = [&] { return list->currentItem()->text().section('\n', 1); };
            QVERIFY(press(row, "Pause"));
            QTRY_COMPARE(runs(), "Paused");
            QVERIFY(press(row, "Resume"));
            QTRY_COMPARE(runs(), "Running");
            answer("Yes");
            QVERIFY(press(row, "Reset..."));
            m.findChild<ScreenPanel *>()->full->setChecked(true);
            for (QPushButton *b : row->findChildren<QPushButton *>())
                QVERIFY(!b->isVisible() || b->text() != "Pause");
            m.findChild<ScreenPanel *>()->full->setChecked(false);
            shot(&m, "main-power");
            QVERIFY(row->minimumSizeHint().width() < 680);      // so that the window need not grow
            QVERIFY(press(&m, "Separate window"));
            QTRY_VERIFY(window() && !tab->isVisible());
            one = window();
            QTRY_VERIFY_WITH_TIMEOUT(lit(one->panel->view), 5000);
            one->panel->full->setChecked(true);
            QVERIFY(one->isFullScreen() && !one->panel->fit->isVisible());
            QTRY_VERIFY(lit(one->panel->view));
            QTest::qWait(200);
            shot(one, "window-full");
            one->panel->full->setChecked(false);
            one->close();
            QTRY_VERIFY(!one && tab->isVisible());
            action("Show in a separate window")->trigger();
            one = window();
            QVERIFY(one);
            answer("Turn off");
            QVERIFY(press(one, "Turn off..."));
            QTRY_VERIFY_WITH_TIMEOUT(!one && action("Start")->isEnabled(), 8000);
            list->setCurrentRow(1);
            answer("Turn off");
            QVERIFY(press(m.findChild<GuestBar *>(), "Turn off..."));
            QTRY_VERIFY_WITH_TIMEOUT(action("Start")->isEnabled(), 8000);
        }
        Settings::setLibrary(before);
    }
    void exportAndImport() {
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/exchange");
        Vm v;
        v.dir = Settings::library() + "/sun";
        v.name = "Sun";
        v.arch = "sparc";
        v.options = {{"M", "SS-5", true}, {"drive", "file=sun.raw,if=scsi,format=raw", true}, {"drive", "file=/none/cd.iso,if=scsi,media=cdrom,format=raw", true}};
        QVERIFY(v.save());
        QFile disk(v.path("sun.raw"));
        QVERIFY(disk.open(QIODevice::WriteOnly) && disk.write("x") && disk.resize(5000 * 512));
        disk.close();
        const QString file = tmp.path() + "/sun.tar.zst";
        {
            ExportDialog d(v);
            d.show();
            shot(&d, "export");
            QVERIFY(d.disks->isChecked() && !d.media->isEnabled() && !d.emulator->isChecked());
            d.disks->setChecked(false);
            QVERIFY(d.exportTo(file));
        }
        ImportPlan plan;
        QString e;
        QVERIFY2(readExport(file, &plan, &e), qPrintable(e));
        ImportVmDialog d(plan);
        d.show();
        QCOMPARE(d.rows.size(), 2);
        QCOMPARE(d.rows[0].action->currentText(), "New blank disk, size in GB:");      // offered first
        QCOMPARE(d.rows[1].action->currentText(), "Leave the drive empty");
        QVERIFY(!d.emulator->isVisible());
        shot(&d, "import-vm");
        d.name->setText("Sun again");
        d.accept();
        QCOMPARE(d.result(), int(QDialog::Accepted));
        Vm n;
        QVERIFY(n.load(d.made));
        QCOMPARE(n.name, "Sun again");
        QCOMPARE(QFileInfo(n.path("sun.raw")).size(), 5000 * 512);
        QVERIFY(n.missing().isEmpty());
        Settings::setLibrary(before);
    }
    void mediaNames() {
        const auto names = [](const QStringList &labels) {
            QList<Medium> l;
            for (const QString &s : labels)
                l << Medium{.device = s, .label = s, .file = {}, .name = {}, .position = {}};
            nameMedia(&l);
            QStringList out;
            for (const Medium &m : l)
                out << m.name;
            return out;
        };
        QCOMPARE(names({"floppy0", "scsi0-cd5"}), QStringList({"CD", "Floppy"}));
        QCOMPARE(names({"scsi0-cd5", "scsi0-cd2", "ide1-cd0"}), QStringList({"CD (SCSI 2)", "CD (SCSI 5)", "CD (IDE 1:0)"}));
        QCOMPARE(names({"scsi0-cd5", "scsi1-cd5", "scsi1-cd6"}), QStringList({"CD 1 (SCSI 5)", "CD 2 (SCSI 5)", "CD (SCSI 6)"}));
        QCOMPARE(names({"one", "two", "fd0", "fd1"}), QStringList({"CD 1", "CD 2", "Floppy 1", "Floppy 2"}));
    }
    // Each drive has its own button, with where it is in the machine.
    void severalCds() {
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/several");
        QFile iso(tmp.path() + "/disc two.iso");
        QVERIFY(iso.open(QIODevice::WriteOnly) && iso.resize(4 << 20));
        iso.close();
        struct Case { QString arch; OptionList options; QStringList drives; };
        QList<Case> cases{
            {"i386", {{"M", "pc", true}, {"device", "lsi53c895a,id=s", true}, {"drive", "if=ide,index=3,media=cdrom", true},
                      {"drive", "if=none,id=x,media=cdrom", true}, {"device", "scsi-cd,bus=s.0,scsi-id=4,drive=x", true},
                      {"device", "ide-cd,id=mine,bus=ide.0,unit=1", true}},
             {"CD (IDE 0:1)", "CD (SCSI 4)", "CD (IDE 1:1)", "Floppy"}},
            {"hppa", {{"M", "B160L", true}, {"no-shutdown", "", false},    // its firmware turns it off with nothing to boot
                      {"drive", "if=scsi,bus=0,unit=5,media=cdrom", true}, {"drive", "if=scsi,bus=0,unit=3,media=cdrom", true}},
             {"CD (SCSI 2)", "CD (SCSI 3)", "CD (SCSI 5)", "Floppy"}}};
        if (const QString rom = QFileInfo(Settings::emulators().find("sparc")).path() + "/sunroms/ss20.bin"; QFile::exists(rom))
            cases << Case{"sparc", {{"M", "SS-20", true}, {"bios", rom, true}, {"drive", "if=scsi,bus=0,unit=5,media=cdrom", true},
                                    {"drive", "if=scsi,bus=0,unit=4,media=cdrom", true}},
                          {"CD (SCSI 2)", "CD (SCSI 4)", "CD (SCSI 5)", "Floppy"}};
        int tried = 0;
        for (const Case &c : cases) {
            if (Settings::emulators().find(c.arch).isEmpty())
                continue;
            ++tried;
            Vm v;
            v.dir = Settings::library() + '/' + c.arch;
            v.name = v.arch = c.arch;
            v.options = c.options;
            v.options << Option{"m", "64", true} << Option{"nic", "none", true} << Option{"audio", "none", true} << Option{"serial", "none", true};
            QVERIFY(v.save());
            {
                MainWindow m;
                m.show();
                auto *list = m.findChild<QListWidget *>();
                for (int i = 0; i < list->count(); ++i)
                    if (list->item(i)->text().startsWith(c.arch))
                        list->setCurrentRow(i);
                with<QAction>(&m, "Start")->trigger();
                auto *bar = m.findChild<GuestBar *>();
                const auto texts = [&] {
                    QMap<int, QString> l;
                    for (auto *b : bar->findChildren<QPushButton *>())
                        if (b->isVisible() && b->text().contains(": "))
                            l[b->x()] = b->text();
                    return QStringList(l.values());
                };
                const auto with2 = [&](int at) {
                    QStringList l;
                    for (int i = 0; i < c.drives.size(); ++i)
                        l << c.drives[i] + ": " + (i == at ? "disc two.iso" : "empty");
                    return l;
                };
                QStringList bad;
                for (Runner *x : m.findChildren<Runner *>())
                    connect(x, &Runner::failed, &m, [&](const QString &t) { bad << t; });
                QTRY_VERIFY2_WITH_TIMEOUT(texts() == with2(-1) || !bad.isEmpty(), qPrintable(c.arch + " has " + texts().join(", ")), 10000);
                QVERIFY2(bad.isEmpty(), qPrintable(bad.join('\n')));
                Runner *r = nullptr;
                for (Runner *x : m.findChildren<Runner *>())
                    if (x->state() != Runner::Stopped)
                        r = x;
                QVERIFY(r);
                r->media([&](const QList<Medium> &l) { r->insert(l[1], iso.fileName()); });
                QTRY_COMPARE(texts(), with2(1));
                shot(&m, "several-" + c.arch);
                with<QAction>(with<QPushButton>(&m, c.drives[1] + ": disc two.iso"), "Eject")->trigger();
                QTRY_COMPARE(texts(), with2(-1));
                r->powerOff();
                QTRY_COMPARE_WITH_TIMEOUT(r->state(), Runner::Stopped, 5000);
            }
        }
        Settings::setLibrary(before);
        if (!tried)
            QSKIP("no lemu for i386, hppa or sparc");
    }
    void guestControls() {
        if (Settings::emulators().find("i386").isEmpty())
            QSKIP("no lemu for i386");
        const QString before = Settings::library();
        Settings::setLibrary(tmp.path() + "/controls");
        QSettings().setValue("pictures", tmp.path() + "/pictures");
        QFile floppy(tmp.path() + "/boot disk.img");
        QVERIFY(floppy.open(QIODevice::WriteOnly) && floppy.resize(1474560));
        floppy.close();
        Vm pc;
        pc.dir = Settings::library() + "/pc";
        pc.name = "PC: a/b";
        pc.arch = "i386";
        pc.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "user,model=pcnet", true}, {"audio", "none", true},
                      {"boot", "n", true}, {"serial", "none", true}};
        QVERIFY(pc.save());
        {
            MainWindow m;
            m.show();
            auto *bar = m.findChild<GuestBar *>();
            auto *view = m.findChild<ScreenView *>();
            auto *light = m.findChild<TrafficLight *>();
            QVERIFY(!bar->isVisible());
            with<QAction>(&m, "Start")->trigger();
            const auto button = [&](const QString &start) -> QAbstractButton * {
                for (QAbstractButton *b : bar->findChildren<QAbstractButton *>())
                    if (b->isVisible() && b->text().startsWith(start))
                        return b;
                return nullptr;
            };
            QTRY_VERIFY_WITH_TIMEOUT(button("Floppy: empty") && button("CD: empty"), 10000);
#ifndef Q_OS_WIN                                 // lemu has no such pipes there
            QTRY_VERIFY_WITH_TIMEOUT(light->isVisible(), 3000);
            bool in = false, out = false;       // it asks for an address and gets one
            QTRY_VERIFY_WITH_TIMEOUT((in |= light->lit(false), out |= light->lit(true), in && out), 30000);
            QVERIFY(light->toolTip().contains("Received"));
            QVERIFY(QDir(QDir::tempPath()).entryList({QFileInfo(view->socketName()).completeBaseName() + ".in"}, QDir::System).isEmpty());
#else
            QVERIFY(!light->isVisible());
            QTRY_VERIFY(!view->image().isNull());
#endif

            auto *r = m.findChild<Runner *>();
            QAbstractButton *was = button("Floppy");
            r->media([&](const QList<Medium> &l) {
                for (const Medium &d : l)
                    if (isFloppy(d))
                        r->insert(d, floppy.fileName());
            });
            QTRY_VERIFY(button("Floppy: boot disk.img"));
            QCOMPARE(button("Floppy"), was);
            shot(&m, "controls");

            // The settings can be looked at meanwhile, beside the guest.
            QFile saved(pc.path("vm.json"));
            QVERIFY(saved.open(QIODevice::ReadOnly));
            const QByteArray json = saved.readAll();
            auto *edit = with<QAction>(&m, "View settings...");
            edit->trigger();
            edit->trigger();                    // again: the same window
            QCOMPARE(m.findChildren<Editor *>().size(), 1);
            QPointer<Editor> e = m.findChild<Editor *>();
            QVERIFY(e->viewOnly() && e->isVisible() && !QApplication::activeModalWidget());
            const auto shows = [&](const QString &text) {
                for (QLabel *l : e->findChildren<QLabel *>())
                    if (l->isVisible() && l->text().contains(text))
                        return true;
                return false;
            };
            e->showPage(3);
            QTRY_VERIFY(shows("boot disk.img"));
            for (int i = 0; i < 8; ++i) {
                e->showPage(i);
                shot(e, QString("view-%1").arg(i));
            }
            e->showPage(6);
            bool real = false;
            for (QPlainTextEdit *t : e->findChildren<QPlainTextEdit *>())
                real |= t->isVisible() && t->toPlainText().contains("-qmp");
            QVERIFY(real);
            changesNothing(*e);
            QCOMPARE(r->startedOptions(), pc.options);
            with<QAction>(was, "Eject")->trigger();
            QTRY_VERIFY(button("Floppy: empty"));
            e->showPage(3);
            QTRY_VERIFY(!shows("boot disk.img"));
            QTest::keyClick(e, Qt::Key_Escape);
            QTRY_VERIFY(!e);
            QVERIFY(saved.seek(0));
            QCOMPARE(saved.readAll(), json);

            const QDir pictures(tmp.path() + "/pictures");
            const auto shoot = [&](const char *how) {
                for (QAction *a : qobject_cast<QPushButton *>(button("Screenshot"))->menu()->actions())
                    if (a->text() == how)
                        return a->trigger();
                QFAIL("not in the menu");
            };
            shoot("Save to a file");            // from the Screen tab
            QTRY_COMPARE(pictures.entryList({"PC- a-b *.png"}).size(), 1);
            m.findChild<QTabWidget *>()->setCurrentIndex(1);
            shoot("Save to a file");            // from lemu
            QTRY_COMPARE(pictures.entryList({"PC- a-b *.png"}).size(), 2);
            for (const QString &f : pictures.entryList({"*.png"})) {
                const QImage i(pictures.filePath(f));
                QVERIFY(i.width() >= 640 && i.height() >= 350);
            }
            if (QGuiApplication::platformName() == "offscreen") {   // else it is the user's own clipboard
                auto *clip = QGuiApplication::clipboard();
                for (int tab : {0, 1}) {        // from lemu, then as shown
                    clip->clear();
                    m.findChild<QTabWidget *>()->setCurrentIndex(1 - tab);
                    shoot("Copy to the clipboard");
                    QTRY_VERIFY(clip->image().width() >= 640 && clip->image().height() >= 350);
                }
                QCOMPARE(pictures.entryList({"*.png"}).size(), 2);      // no file
                shot(&m, "copied");
                auto *menu = qobject_cast<QPushButton *>(button("Screenshot"))->menu();
                menu->popup(button("Screenshot")->mapToGlobal(QPoint(0, 30)));
                shot(menu, "shot-menu");
                menu->close();
            }
            m.findChild<QTabWidget *>()->setCurrentIndex(0);

            QMenu keys;
            bar->fillKeys(&keys);
            QSignalSpy bad(r, &Runner::failed);
            for (QAction *a : keys.actions())
                if (!a->menu() && !a->isSeparator() && a->text() != "Other keys...")
                    a->trigger();
            QTest::qWait(600);
            QCOMPARE(bad.size(), 0);
            if (!qEnvironmentVariableIsSet("RW_TEST_NO_FULL")) {     // it takes the whole display
                with<QPushButton>(&m, "Full screen")->click();
                QTRY_VERIFY(bar->isVisible() && button("Send keys"));
                shot(&m, "controls-full");
                with<QPushButton>(&m, "Leave full screen")->click();
                QTRY_VERIFY(bar->isVisible());
            }
            r->powerOff();
            QTRY_VERIFY_WITH_TIMEOUT(!bar->isVisible(), 5000);
            with<QAction>(&m, "Edit...");
        }
        Settings::setLibrary(before);
    }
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
    // Set under Machine options, and seen by lemu.
    void cpuLayout() {
        const QString lemu = Settings::emulators().find("i386");
        if (lemu.isEmpty())
            QSKIP("no lemu for i386");
        Vm v;
        v.dir = tmp.path() + "/cpus";
        v.name = "CPUs";
        v.arch = "i386";
        v.display = "none";
        v.options = {{"M", "pc", true}, {"m", "64", true}, {"nic", "none", true}};
        Editor e(v);
        e.show();
        auto *on = e.findChild<QCheckBox *>("layout");
        auto *sockets = e.findChild<QSpinBox *>("sockets"), *cores = e.findChild<QSpinBox *>("cores"), *threads = e.findChild<QSpinBox *>("threads");
        auto *note = e.findChild<QLabel *>("layoutNote");
        QSpinBox *count = nullptr;
        for (QSpinBox *s : e.findChildren<QSpinBox *>())
            if (s->isVisible() && s->specialValueText() == "default")
                count = s;
        QVERIFY(count && on->isVisible() && !on->isChecked() && !sockets->isVisible() && !note->isVisible());
        count->setValue(4);
        QCOMPARE(e.vm.options.value("smp"), "4");
        QVERIFY(note->isVisible());
        shot(&e, "cpus-plain");
        on->click();
        QCOMPARE(e.vm.options.value("smp"), "4,sockets=4,cores=1,threads=1");
        QVERIFY(sockets->isVisible() && !count->isEnabled() && !note->isVisible());
        sockets->setValue(2);
        QCOMPARE(count->value(), 2);
        cores->setValue(3);
        threads->setValue(2);
        QCOMPARE(e.vm.options.value("smp"), "12,sockets=2,cores=3,threads=2");
        QCOMPARE(count->value(), 12);
        shot(&e, "cpus-layout");
        sockets->setValue(200);
        QVERIFY(note->text().contains("at most 255 CPUs"));
        sockets->setValue(2);

        v = e.vm;
        QVERIFY(v.save());
        Launch launch;
        QString error;
        QVERIFY2(Engine::prepare(v, lemu, &launch, &error), qPrintable(error));
        launch.args << Lemu::probe(lemu)->launchArgs;
        Runner run(v.dir);
        QVERIFY2(run.start(launch, &error), qPrintable(error));
        QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Running, 10000);
        QJsonArray cpus;
        run.command("query-cpus-fast", {}, [&](const QJsonObject &o) { cpus = o["return"].toArray(); });
        QTRY_COMPARE(cpus.size(), 12);
        const QJsonObject last = cpus.last()["props"].toObject();
        QCOMPARE(last["socket-id"].toInt(), 1);
        QCOMPARE(last["core-id"].toInt(), 2);
        QCOMPARE(last["thread-id"].toInt(), 1);
        run.powerOff();
        QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Stopped, 5000);

        Editor look(v, nullptr, Editor::View);
        look.show();
        QVERIFY(look.findChild<QSpinBox *>("cores")->isVisible() && !look.findChild<QCheckBox *>("layout")->isEnabled());
        shot(&look, "cpus-view");
        changesNothing(look);
        on->click();
        QCOMPARE(e.vm.options.value("smp"), "12");
        QVERIFY(count->isEnabled() && !sockets->isVisible());
        v.options.setValue("M", "isapc");       // one CPU only
        v.options.setValue("smp", "");
        Editor one(v);
        one.show();
        QVERIFY(!one.findChild<QCheckBox *>("layout")->isVisible());
    }
    void usbOption() {
        const QString lemu = Settings::emulators().find("i386");
        if (lemu.isEmpty())
            QSKIP("no lemu for i386");
        for (const QString &want : {QString("on"), QString("off"), QString()}) {
            Vm v;
            v.dir = tmp.path() + "/usb" + want;
            v.name = "USB";
            v.arch = "i386";
            v.display = "none";
            v.options = {{"M", want.isEmpty() ? "pc,usb=on" : "pc", true}, {"m", "64", true}, {"nic", "none", true}};
            Editor e(v);
            e.show();
            e.showPage(2);
            QComboBox *c = nullptr;
            for (QTableWidget *t : e.findChildren<QTableWidget *>())
                for (int r = 0; t->isVisible() && r < t->rowCount(); ++r)
                    if (t->item(r, 0)->text() == "usb") {
                        c = qobject_cast<QComboBox *>(t->cellWidget(r, 1));
                        t->scrollToItem(t->item(r, 0), QAbstractItemView::PositionAtCenter);
                    }
            QVERIFY(c);
            QCOMPARE(c->itemText(0), "default: off");
            c->setCurrentIndex(qMax(0, c->findData(want)));
            QCOMPARE(e.vm.options.value("M"), want.isEmpty() ? QString("pc") : "pc,usb=" + want);
            shot(&e, "usb" + want);
            v = e.vm;
            QVERIFY(v.save());
            Launch launch;
            QString error;
            QVERIFY2(Engine::prepare(v, lemu, &launch, &error), qPrintable(error));
            launch.args << Lemu::probe(lemu)->launchArgs;
            Runner run(v.dir);
            QVERIFY2(run.start(launch, &error), qPrintable(error));
            QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Running, 10000);
            QString pci;
            run.command("human-monitor-command", {{"command-line", "info pci"}}, [&](const QJsonObject &o) { pci = o["return"].toString(); });
            QTRY_VERIFY(!pci.isEmpty());
            QCOMPARE(pci.contains("USB controller"), want == "on");
            run.powerOff();
            QTRY_COMPARE_WITH_TIMEOUT(run.state(), Runner::Stopped, 5000);
        }
    }
    void optionColumns() {
        PropertyTable t;
        t.resize(700, 300);
        t.show({{"short", "str", "A thing", {}}, {"a-much-longer-name", "bool", "Another", "on"}}, Props());
        t.QWidget::show();
        auto *h = t.horizontalHeader();
        const int fits = h->sectionSize(0);
        QVERIFY(fits >= t.fontMetrics().horizontalAdvance("a-much-longer-name"));
        const auto drag = [h](int column, int by) {     // the line at its right
            const QPoint at(h->sectionViewportPosition(column) + h->sectionSize(column) - 1, h->height() / 2);
            QTest::mousePress(h->viewport(), Qt::LeftButton, {}, at);
            QTest::mouseMove(h->viewport(), at + QPoint(by / 2, 0));
            QTest::mouseMove(h->viewport(), at + QPoint(by, 0));
            QTest::mouseRelease(h->viewport(), Qt::LeftButton, {}, at + QPoint(by, 0));
        };
        t.show({{"x", "str", "A thing", {}}}, Props());
        QVERIFY(h->sectionSize(0) < fits);      // fits each list until it is moved
        const int was = h->sectionSize(0), value = h->sectionSize(1);
        drag(0, 60);
        QCOMPARE(h->sectionSize(0), was + 60);
        QCOMPARE(h->sectionSize(1), value);
        drag(1, 40);
        QCOMPARE(h->sectionSize(1), value + 40);
        drag(0, -30);
        QCOMPARE(h->sectionSize(0), was + 30);
        t.show({{"a-much-longer-name", "bool", "Another", "on"}}, Props());
        QCOMPARE(h->sectionSize(0), was + 30);  // and stays there
        QCOMPARE(h->sectionSize(1), value + 40);
        shot(&t, "option-columns");
    }
    void drivePosition() {
        Vm v;
        for (const Template &t : loadTemplates())
            if (t.id == "hppa/hpux1020")
                v = t.instantiate();
        v.dir = tmp.path() + "/positions";
        Editor e(v);
        e.show();
        e.showPage(3);
        auto *list = e.findChild<QComboBox *>("position");
        auto *drives = e.findChildren<QTreeWidget *>().first();
        for (auto *t : e.findChildren<QTreeWidget *>())
            if (t->isVisible() && t->columnCount() == 4)
                drives = t;
        with<QPushButton>(&e, "Add CD drive")->click();
        QCOMPARE(drives->currentItem()->text(0), "SCSI 5");  // the new one is selected
        QCOMPARE(list->currentText(), "SCSI 5");
        QCOMPARE(list->count(), 7);
        shot(&e, "position-cd");
        list->showPopup();
        shot(list->view()->window(), "position-list");
        list->hidePopup();
        const auto choose = [&](const QString &start) {
            const int n = list->findText(start, Qt::MatchStartsWith);
            list->setCurrentIndex(n);
            emit list->activated(n);
        };
        choose("SCSI 2");
        QCOMPARE(drives->currentItem()->text(0), "SCSI 2");
        QCOMPARE(e.vm.options.drives(v.arch).last().unit, 2);
        QVERIFY(list->itemText(6).startsWith("SCSI 6 - swap with "));
        choose("SCSI 6");
        QCOMPARE(e.vm.options.drives(v.arch).last().unit, 6);
        QCOMPARE(e.vm.options.drives(v.arch).first().unit, 2);

        Vm pc;
        pc.arch = "i386";
        pc.dir = tmp.path() + "/positions-pc";
        pc.options = {{"M", "pc", true}, {"drive", "file=a.img", true}, {"cdrom", "", true}, {"drive", "if=floppy", true}};
        Editor p(pc);
        p.show();
        p.showPage(3);
        list = p.findChild<QComboBox *>("position");
        QCOMPARE(list->currentText(), "IDE 0:0 (channel 0, master)");
        QCOMPARE(p.vm.options, pc.options);
        shot(&p, "position-pc");
        Editor view(pc, nullptr, Editor::View);
        view.show();
        view.showPage(3);
        QVERIFY(!view.findChild<QComboBox *>("position")->isEnabled());
        shot(&view, "position-view");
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
    // SCSI disks come in usual sizes or a typed one; IDE disks only the latter.
    void scsiSizes() {
        for (const bool scsi : {true, false}) {
            NewDiskDialog d("disk1.qcow2", scsi, nullptr);
            d.show();
            shot(&d, scsi ? "newdisk-scsi" : "newdisk-ide");
            QCOMPARE(d.gigabytes(), 2.0);
            auto *s = d.findChild<ScsiSize *>();
            QCOMPARE(s != nullptr, scsi);
            if (!s)
                continue;
            QStringList names;
            for (int i = 0; i < s->count(); ++i) {
                names << s->itemText(i);
                s->setCurrentIndex(i);
                QCOMPARE(d.gigabytes(), QList<double>({1, 2, 4.3, 9.1, 18, 36, 73, 146, 300, 2})[i]);
            }
            QCOMPARE(names, QStringList({"1 GB", "2 GB", "4.3 GB", "9.1 GB", "18 GB", "36 GB", "73 GB", "146 GB",
                                         "300 GB", "Custom, in GB:"}));
        }
        const auto page = [](NewVmWizard &w, const char *id) {
            w.show();
            if (!qobject_cast<GuestPage *>(w.currentPage())->choose(id))
                qFatal("no template %s", id);
            w.next();
            w.currentPage()->findChildren<QLineEdit *>().first()->setText("Sizes");
            w.next();
            w.next();
            return qobject_cast<FilesPage *>(w.currentPage());
        };
        NewVmWizard ide;
        for (const auto &r : page(ide, "nextstep/ns33pc")->rows)
            QVERIFY(!r.size);
        QCOMPARE(ScsiSize(9).gigabytes({}), 9.1);           // what SPARC64 suggests
        ScsiSize list(2);
        list.show();
        list.showPopup();
        shot(list.view()->window(), "scsi-list");
        list.hidePopup();
        NewVmWizard w;
        const FilesPage::Row *disk = nullptr;
        auto *files = page(w, "iris/indigo2-irix65");
        for (const auto &r : files->rows)
            if (r.size)
                disk = &r;
            else if (const int later = r.action->findData(FilesPage::Later); later >= 0)
                r.action->setCurrentIndex(later);
        QVERIFY(disk);
        QCOMPARE(disk->gigabytes(), 2.0);
        QVERIFY(!disk->path->isVisible());
        shot(&w, "scsi-2");
        disk->size->setCurrentIndex(disk->size->count() - 1);
        QVERIFY(disk->path->isVisible());
        QCOMPARE(disk->gigabytes(), 2.0);
        shot(&w, "scsi-custom");
        disk->path->setText("4,5");
        QCOMPARE(disk->gigabytes(), 4.5);
        disk->size->setCurrentIndex(disk->size->findText("73 GB"));
        QVERIFY(!disk->path->isVisible());
        QCOMPARE(disk->gigabytes(), 73.0);
        shot(&w, "scsi-73");
        w.accept();
        QCOMPARE(w.result(), int(QDialog::Accepted));
        QCOMPARE(QFileInfo(w.vm.path("irix65.raw")).size(), qint64(73) << 30);
        QVERIFY(QFile::remove(w.vm.path("irix65.raw")));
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
