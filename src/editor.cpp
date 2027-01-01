// SPDX-License-Identifier: GPL-2.0-or-later
#include "editor.h"
#include "controllers.h"
#include "engine.h"
#include <QFileInfo>
#include <QStandardItemModel>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTreeWidget>

Editor::Editor(const Vm &v, QWidget *parent, Mode mode)
    : QDialog(parent), vm(v), m_viewOnly(mode == View), m_emus(Settings::emulators())
{
    setWindowTitle((m_viewOnly ? tr("Settings of %1 (view only)") : tr("Edit %1")).arg(v.name));
    resize(900, 620);
    m_list = new QListWidget;
    m_list->setFixedWidth(150);
    m_pages = new QStackedWidget;
    const auto page = [&](const QString &title, QWidget *w) {
        m_list->addItem(title);
        m_pages->addWidget(w);
    };
    page(tr("General"), generalPage());
    page(tr("Emulator"), enginePage());
    page(tr("Machine options"), machinePage());
    page(tr("Storage"), storagePage());
    page(tr("Network"), m_network = new NetworkBox(&vm.options));
    page(tr("Devices"), devicePage());
    page(tr("All options"), optionsPage());
    page(tr("Notes"), notesPage());
    if (m_viewOnly)
        lock();                                 // before the button box, whose button stays
    auto *b = new QDialogButtonBox(m_viewOnly ? QDialogButtonBox::Close : QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    connect(b, &QDialogButtonBox::accepted, this, &Editor::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto *h = new QHBoxLayout;
    h->addWidget(m_list);
    h->addWidget(m_pages, 1);
    auto *top = new QVBoxLayout(this);
    if (m_viewOnly)
        top->addWidget(new QLabel(tr("These settings are view-only while the VM runs. Turn it off to change them.")));
    top->addLayout(h, 1);
    top->addWidget(b);
    findLemu();
    fillEngine();
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int n) {
        m_pages->setCurrentIndex(n);
        refresh();
    });
    m_list->setCurrentRow(0);
}

void Editor::showPage(int n) { m_list->setCurrentRow(n); }

// Lists and tables stay usable, and texts can still be selected and copied.
void Editor::lock()
{
    for (int i = 0; i < m_pages->count(); ++i) {
        QWidget *page = m_pages->widget(i);
        for (QPushButton *b : page->findChildren<QPushButton *>())
            b->hide();
        for (QWidget *w : page->findChildren<QWidget *>("edits"))   // only of use when editing
            w->hide();
        for (QLineEdit *e : page->findChildren<QLineEdit *>())
            e->setReadOnly(true);
    }
    for (PropertyTable *t : {m_machineProps, m_engineProps, m_deviceProps})
        t->setReadOnly();
    for (QTableWidget *t : {m_network->forwards, m_options})
        t->setEditTriggers(QTableWidget::NoEditTriggers);
    for (QComboBox *c : {m_machine, m_cpu, m_direct, m_vga, m_display, m_place, m_engine, m_network->backend, m_network->model}) {
        QPalette p = c->palette();              // there to be read, so not faint
        for (QPalette::ColorRole r : {QPalette::Text, QPalette::ButtonText, QPalette::WindowText})
            p.setColor(QPalette::Disabled, r, p.color(QPalette::Active, r));
        c->setPalette(p);
        c->setEnabled(false);
    }
    for (QSpinBox *s : {m_smp, m_sockets, m_cores, m_threads}) {
        s->setReadOnly(true);
        s->setButtonSymbols(QSpinBox::NoButtons);
    }
    m_notes->setReadOnly(true);
}

void Editor::showCommand(const QString &command)
{
    m_command = command;
    preview();
}

void Editor::showDiscs(const QString &text)
{
    m_discs->setText(text);
    m_discs->setVisible(!text.isEmpty());
}

void Editor::findLemu()
{
    Vm plain = vm;
    plain.engine.clear();
    plain.emulator.clear();
    const QString own = vm.emulator, found = Engine::program(plain, m_emus);
    QString error;
    m_lemu = Lemu::probe(own.isEmpty() ? found : vm.path(own), &error);
    m_emulator->setPlaceholderText(found.isEmpty() ? tr("none found for %1").arg(archLabel(vm.arch)) : found);
    m_lemuNote->setText(!m_lemu ? tr("Without lemu for this architecture its choices cannot be listed. %1").arg(error)
                        : m_lemu->isLemu ? tr("lemu %1").arg(m_lemu->version)
                                         : tr("This is ordinary QEMU %1, not lemu.").arg(m_lemu->version));
}

void Editor::refresh()
{
    m_loading = true;
    const auto fill = [](QComboBox *c, const QStringList &l, const QString &now) {
        c->clear();
        c->addItem(QString());
        c->addItems(l);
        c->setCurrentText(now);
    };
    switch (m_pages->currentIndex()) {
    case 0: {
        m_name->setText(vm.name);
        m_emulator->setText(vm.emulator);
        fillMachines(m_machine, m_lemu.data(), vm.machine());
        m_memory->setText(vm.options.value("m"));
        fillCpus();
        fill(m_cpu, m_lemu ? m_lemu->cpus : QStringList(), vm.options.value("cpu"));
        fillDirect();
        fill(m_vga, m_lemu ? m_lemu->vgas : QStringList(), vm.options.value("vga"));
        fill(m_display, m_lemu ? m_lemu->displays : QStringList(), vm.display);
        m_screen->setText(vm.options.value("g"));
        m_clock->setText(vm.options.value("rtc"));
        QString order;
        for (const Option &o : vm.options)
            if (o.name == "boot") {
                const Props p(o.value);
                order = p.has("order") ? p.get("order") : p.type().isEmpty() ? order : p.type();
            }
        m_boot->setText(order);
        break;
    }
    case 1: fillEngine(); break;
    case 2: {
        const QList<Property> p = m_lemu ? m_lemu->machineProperties(vm.machine()) : QList<Property>();
        m_machineNote->setText(p.isEmpty() ? tr("lemu reports no options of its own for %1.").arg(vm.machine())
                                           : tr("Options of <b>%1</b>. Bold ones are set in this VM.").arg(vm.machine()));
        Props now(vm.options.value("M"));
        m_machineProps->show(p, now);
        break;
    }
    case 3:
        m_controllers->setVm(m_lemu, vm.arch, vm.engine.isEmpty() && !m_viewOnly);
        m_controllers->fill();
        fillStorage();
        break;
    case 4: m_network->setLemu(m_lemu, vm.engine.isEmpty()); m_network->fill(); break;
    case 5: fillDevices(); break;
    case 6: fillOptions(); break;
    case 7: m_notes->setPlainText(vm.notes); break;
    }
    m_loading = false;
}

void Editor::fillDirect()
{
    if (vm.arch != "i386" && vm.arch != "x86_64")
        return;
    const QString now = vm.options.direct();
    const auto name = [](const QString &a) { return a == "hvf" ? QString("Hypervisor.framework") : a.toUpper(); };
    QStringList can = directAccels(vm.emulator.isEmpty() ? m_emus.findDirect(vm.arch, vm.machine()) : vm.path(vm.emulator));
    m_direct->clear();
    m_direct->addItem(tr("Emulated"), "");
    for (const QString &a : can)
        m_direct->addItem(tr("On this computer's CPU (%1)").arg(name(a)), a);
    const auto grey = [this](const QString &text, const QString &a) {
        m_direct->addItem(text, a);
        qobject_cast<QStandardItemModel *>(m_direct->model())->item(m_direct->count() - 1)->setEnabled(false);
    };
    if (!now.isEmpty() && !can.contains(now))
        grey(tr("On the computer's CPU (%1; not possible here, so emulated)").arg(name(now)), now);
    else if (can.isEmpty())
        grey(QSysInfo::currentCpuArchitecture() != "x86_64" ? tr("On this computer's CPU (needs an Intel or AMD computer)")
#ifdef Q_OS_LINUX
             : !QFileInfo("/dev/kvm").isWritable() ? tr("On this computer's CPU (needs access to /dev/kvm)")
#endif
             : tr("On this computer's CPU (this lemu cannot)"), "-");
    m_direct->setCurrentIndex(qMax(0, m_direct->findData(now)));
}

// ---- general

QWidget *Editor::generalPage()
{
    auto *w = new QWidget;
    auto *f = new QFormLayout(w);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_name = new QLineEdit;
    m_emulator = new QLineEdit;
    auto *pick = new QPushButton(tr("Choose..."));
    auto *eh = new QHBoxLayout;
    eh->addWidget(m_emulator);
    eh->addWidget(pick);
    m_lemuNote = new QLabel;
    m_lemuNote->setWordWrap(true);
    m_machine = new QComboBox;
    m_machine->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_machine->setMinimumContentsLength(40);
    m_memory = new QLineEdit;
    m_smp = new QSpinBox;
    m_smp->setSpecialValueText(tr("default"));
    m_cpu = new QComboBox;
    m_vga = new QComboBox;
    m_display = new QComboBox;
    for (QComboBox *c : {m_cpu, m_vga, m_display}) {
        c->setEditable(true);
        c->setInsertPolicy(QComboBox::NoInsert);
        c->lineEdit()->setPlaceholderText(tr("default"));
    }
    m_screen = new QLineEdit;
    m_screen->setPlaceholderText(tr("default, or eg 1280x1024x8"));
    m_memory->setPlaceholderText(tr("default"));
    m_boot = new QLineEdit;
    m_boot->setPlaceholderText(tr("default; c is the disk and d the CD on most machines"));
    m_clock = new QLineEdit;
    m_clock->setPlaceholderText(tr("default, or eg base=localtime"));
    m_clock->setToolTip(tr("base={now-28y} sets the clock 28 years back at each start, for systems that fail after 1999."));
    f->addRow(tr("Name:"), m_name);
    f->addRow(tr("lemu program:"), eh);
    f->addRow(QString(), m_lemuNote);
    f->addRow(tr("Machine:"), m_machine);
    f->addRow(tr("Memory in MB:"), m_memory);
    m_layout = new QCheckBox(tr("Choose sockets, cores and threads"));
    m_layout->setObjectName("layout");
    auto *ch = new QHBoxLayout;
    ch->addWidget(m_smp);
    ch->addWidget(m_layout);
    ch->addStretch();
    f->addRow(tr("CPUs:"), ch);
    m_layoutBox = new QWidget;
    auto *lh = new QHBoxLayout(m_layoutBox);
    lh->setContentsMargins(0, 0, 0, 0);
    const auto part = [&](const char *name, const QString &label) {
        auto *s = new QSpinBox;
        s->setObjectName(name);
        s->setRange(1, 255);
        auto *l = new QLabel(label);
        l->setBuddy(s);
        lh->addWidget(l);
        lh->addWidget(s);
        lh->addSpacing(10);
        connect(s, &QSpinBox::valueChanged, this, [this] {
            if (m_loading)
                return;
            vm.options.setValue("smp", CpuLayout::with(vm.options.value("smp"), m_sockets->value(), m_cores->value(), m_threads->value()));
            fillCpus();
        });
        return s;
    };
    m_sockets = part("sockets", tr("Sockets:"));
    m_cores = part("cores", tr("Cores in each:"));
    m_threads = part("threads", tr("Threads per core:"));
    lh->addStretch();
    f->addRow(QString(), m_layoutBox);
    m_layoutNote = new QLabel;
    m_layoutNote->setObjectName("layoutNote");
    m_layoutNote->setWordWrap(true);
    f->addRow(QString(), m_layoutNote);
    f->addRow(tr("CPU model:"), m_cpu);
    m_direct = new QComboBox;
    m_direct->setObjectName("direct");
    m_directNote = new QLabel(tr("This computer's CPU calculates several times faster than an emulated one. But each use of a disk, "
                                 "graphics or other device can take much longer, so a system may start more slowly. Try both."));
    m_directNote->setWordWrap(true);
    f->addRow(tr("Run the CPU:"), m_direct);
    f->addRow(QString(), m_directNote);
    if (vm.arch != "i386" && vm.arch != "x86_64") {     // needs a guest with this computer's kind of CPU
        f->setRowVisible(m_direct, false);
        f->setRowVisible(m_directNote, false);
    }
    f->addRow(tr("Graphics card:"), m_vga);
    f->addRow(tr("Screen size:"), m_screen);
    f->addRow(tr("Boot order:"), m_boot);
    f->addRow(tr("Clock:"), m_clock);
    m_place = new QComboBox;
    m_place->addItem(tr("As in Settings"), "");
    m_place->addItem(tr("Inside the main window"), "app");
    m_place->addItem(tr("In a separate RetroWorkstation window"), "own");
    m_place->addItem(tr("In lemu's own window"), "window");
    m_place->setCurrentIndex(qMax(0, m_place->findData(vm.screen)));
    m_place->setToolTip(tr("PC graphics cards such as Radeon, Quadro and VMware use lemu's window unless you choose otherwise: "
                           "RetroWorkstation cannot show their pointer."));
    f->addRow(tr("Show the screen:"), m_place);
    f->addRow(tr("lemu's window:"), m_display);
    connect(m_place, &QComboBox::activated, this, [this] { vm.screen = m_place->currentData().toString(); });

    const auto option = [this](QLineEdit *e, const char *name) {
        connect(e, &QLineEdit::textEdited, this, [this, name](const QString &t) { vm.options.setValue(name, t.trimmed()); });
    };
    option(m_memory, "m");
    option(m_screen, "g");
    option(m_clock, "rtc");
    const auto choice = [this](QComboBox *c, const char *name) {
        connect(c, &QComboBox::currentTextChanged, this, [this, name](const QString &t) {
            if (!m_loading)
                vm.options.setValue(name, t.trimmed());
        });
    };
    choice(m_cpu, "cpu");
    choice(m_vga, "vga");
    connect(m_direct, &QComboBox::activated, this, [this] {
        const QString accel = m_direct->currentData().toString();
        if (accel == vm.options.direct())
            return;
        vm.options.setDirect(accel);
        if (!accel.isEmpty() && vm.arch == "i386" && vm.options.value("cpu").isEmpty())
            vm.options.setValue("cpu", "qemu32");       // qemu-system-x86_64 would make it a 64-bit one
        findLemu();
        refresh();
    });
    connect(m_display, &QComboBox::currentTextChanged, this, [this](const QString &t) {
        if (!m_loading)
            vm.display = t.trimmed();
    });
    connect(m_name, &QLineEdit::textEdited, this, [this](const QString &t) { vm.name = t.trimmed(); });
    connect(m_boot, &QLineEdit::textEdited, this, [this](const QString &text) {
        const QString t = text.trimmed();
        int any = -1;
        for (int i = 0; i < vm.options.size(); ++i) {
            Option &o = vm.options[i];
            if (o.name != "boot")
                continue;
            any = i;
            Props p(o.value);
            if (!p.has("order") && p.type().isEmpty())
                continue;
            p.remove("order");
            p.items.removeIf([](const Props::Item &x) { return x.bare; });
            if (!t.isEmpty())
                p.items.prepend({"order", t, false});
            if (p.items.isEmpty())
                vm.options.removeAt(i);
            else
                o.value = p.toString();
            return;
        }
        if (t.isEmpty())
            return;
        if (any >= 0) {
            Props p(vm.options[any].value);
            p.items.prepend({"order", t, false});
            vm.options[any].value = p.toString();
        } else
            vm.options.setValue("boot", "order=" + t);
    });
    connect(m_smp, &QSpinBox::valueChanged, this, [this](int n) {
        if (m_loading)
            return;
        vm.options.setValue("smp", CpuLayout::withCount(vm.options.value("smp"), n));
        fillCpus();
    });
    connect(m_layout, &QCheckBox::toggled, this, [this](bool on) {
        if (m_loading)
            return;
        const QString smp = vm.options.value("smp");
        // one CPU in each socket: what systems of that time look for
        const CpuLayout now(smp);
        vm.options.setValue("smp", on ? CpuLayout::with(smp, qMax(1, now.count / now.others), 1, 1) : CpuLayout::without(smp));
        fillCpus();
    });
    connect(m_machine, &QComboBox::currentIndexChanged, this, [this] {
        if (!m_loading)
            changeMachine();
    });
    connect(m_emulator, &QLineEdit::editingFinished, this, [this] {
        if (vm.emulator == m_emulator->text().trimmed())
            return;
        vm.emulator = m_emulator->text().trimmed();
        findLemu();
        refresh();
    });
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, tr("lemu program for this VM"),
                                                       QFileInfo(vm.emulator.isEmpty() ? m_emus.find(vm.arch) : vm.path(vm.emulator)).path());
        if (p.isEmpty())
            return;
        vm.emulator = p;
        findLemu();
        refresh();
    });
    return w;
}

void Editor::fillCpus()
{
    const bool was = m_loading;
    m_loading = true;
    const CpuLayout c(vm.options.value("smp"));
    const Machine *m = m_lemu ? m_lemu->machine(vm.machine()) : nullptr;
    const int most = m ? m->maxCpus : 255;
    const bool lemus = vm.engine.isEmpty(), pc = vm.arch == "i386" || vm.arch == "x86_64";
    m_smp->setMaximum(qMax(most, c.count));
    m_smp->setValue(c.count);
    m_smp->setEnabled(m_viewOnly || !c.given || !lemus);        // otherwise the three below decide
    m_sockets->setValue(c.sockets);
    m_cores->setValue(c.cores);
    m_threads->setValue(c.threads);
    m_layout->setChecked(c.given);
    m_layout->setVisible(lemus && (c.given || (most > 1 && !m_viewOnly)));
    m_layout->setEnabled(!m_viewOnly);
    m_layoutBox->setVisible(lemus && c.given);
    QString note;
    if (c.count > most)
        note = tr("<b>This machine takes at most %n CPU(s), so lemu will not start.</b>", nullptr, most)
                   .replace("CPU(s)", most == 1 ? "CPU" : "CPUs");
    else if (pc && c.count > 1 && !c.given)
        note = tr("lemu puts these in one socket, as cores. Systems from before multi-core CPUs may then find only one: "
                  "choose %1 sockets for them.").arg(c.count);
    else if (pc && c.given && c.cores * c.threads > 1)
        note = tr("Systems from before multi-core CPUs may find only one CPU in each socket.");
    m_layoutNote->setText(note);
    m_layoutNote->setVisible(lemus && !note.isEmpty());
    m_loading = was;
}

void Editor::changeMachine()
{
    Props p(vm.options.value("M"));
    const QString to = machineIn(m_machine);
    if (m_lemu) {                               // options the new machine would refuse
        QSet<QString> keep;
        for (const Property &x : m_lemu->machineProperties(to))
            keep << x.name;
        for (const Property &x : m_lemu->machineProperties(p.type()))
            if (!keep.contains(x.name))
                p.remove(x.name);
    }
    p.setType(to);
    vm.options.setValue("M", p.toString());
    refresh();
}

// ---- machine options

QWidget *Editor::machinePage()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    m_machineNote = new QLabel;
    m_machineNote->setWordWrap(true);
    m_machineProps = new PropertyTable;
    v->addWidget(m_machineNote);
    v->addWidget(m_machineProps);
    connect(m_machineProps, &PropertyTable::edited, this, [this](const QString &k, const QString &val) {
        Props p(vm.options.value("M"));
        if (val.isEmpty())
            p.remove(k);
        else
            p.set(k, val);
        vm.options.setValue("M", p.toString());
    });
    return w;
}

// ---- storage

QWidget *Editor::storagePage()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    m_drives = new QTreeWidget;
    m_drives->setRootIsDecorated(false);
    m_drives->setHeaderLabels({tr("Place"), tr("Kind"), tr("File"), tr("Format")});
    m_drives->header()->setStretchLastSection(false);
    m_drives->header()->setSectionResizeMode(2, QHeaderView::Stretch);
    v->addWidget(m_drives);
    auto *newDisk = new QPushButton(tr("New disk..."));
    auto *oldDisk = new QPushButton(tr("Add existing disk..."));
    auto *cd = new QPushButton(tr("Add CD drive"));
    auto *fd = new QPushButton(tr("Add floppy drive"));
    auto *file = new QPushButton(tr("Choose file..."));
    auto *empty = new QPushButton(tr("Empty"));
    auto *del = new QPushButton(tr("Remove"));
    m_position = new QComboBox;
    m_position->setObjectName("position");
    m_position->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *where = new QHBoxLayout;
    m_on = new QComboBox;
    m_on->setObjectName("on");
    m_on->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_onLabel = new QLabel(tr("Selected drive is on:"));
    m_onLabel->setBuddy(m_on);
    where->addWidget(m_onLabel);
    where->addWidget(m_on);
    m_whereLabel = new QLabel;
    m_whereLabel->setBuddy(m_position);
    where->addWidget(m_whereLabel);
    where->addWidget(m_position);
    where->addStretch();
    v->addLayout(where);
    m_controllers = new ControllerBox(&vm.options);
    connect(m_controllers, &ControllerBox::changed, this, &Editor::fillStorage);
    m_controllers->nameRom = [this](const QString &p) {
        return QDir(vm.dir) == QFileInfo(p).dir() ? QFileInfo(p).fileName() : QFileInfo(p).absoluteFilePath();
    };
    v->addWidget(m_controllers);
    v->addLayout(buttons({newDisk, oldDisk, cd, fd}));
    v->addLayout(buttons({file, empty, del}));
    auto *hint = new QLabel(tr("A new disk is attached the same way as the last one on its controller. "
                               "Removing a drive here never deletes its file. Choosing a position that is in use swaps the two drives. "
                               "On another controller a drive keeps its SCSI ID if that is free there. "
                               "An installed system may only start with its disk at the position it was installed on."));
    hint->setWordWrap(true);
    hint->setObjectName("edits");
    v->addWidget(hint);
    m_discs = new QLabel;
    m_discs->setWordWrap(true);
    m_discs->setTextFormat(Qt::PlainText);
    m_discs->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_discs->hide();
    v->addWidget(m_discs);
    const auto added = [this](int n) {
        if (n < 0)
            QMessageBox::information(this, tr("RetroWorkstation"), tr("There is no free place left on this controller."));
        fillStorage();
        const QList<DriveInfo> l = vm.options.drives(vm.arch);
        for (int i = 0; i < l.size(); ++i)
            if (l[i].drive == n)
                m_drives->setCurrentItem(m_drives->topLevelItem(i));
    };
    connect(newDisk, &QPushButton::clicked, this, [=, this] {
        int n = 1;
        const QString kind = Engine::readsQcow2(vm.engine) ? "disk%1.qcow2" : "disk%1.raw";
        while (QFileInfo::exists(vm.path(kind.arg(n))))
            ++n;
        NewDiskDialog d(kind.arg(n), vm.options.nextDiskIsScsi(vm.arch, m_controllers->current()), this);
        if (d.exec() != QDialog::Accepted)
            return;
        const QString error = createImage(m_emus.tool("qemu-img", m_emus.find(vm.arch)), vm.path(d.fileName()),
                                          d.format(), diskBytes(d.gigabytes()));
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("RetroWorkstation"), error);
        else
            added(vm.options.addDisk(d.fileName(), d.format(), vm.arch, m_controllers->current()));
    });
    connect(oldDisk, &QPushButton::clicked, this, [=, this] {
        const QString p = pickFile(this, FileRef::Disk);
        if (!p.isEmpty())
            added(vm.options.addDisk(p, detectFormat(p), vm.arch, m_controllers->current()));
    });
    connect(cd, &QPushButton::clicked, this, [=, this] { added(vm.options.addCdrom({}, vm.cd, vm.arch, m_controllers->current())); });
    connect(fd, &QPushButton::clicked, this, [=, this] { added(vm.options.addFloppy({}, {})); });
    const auto choose = [this] {
        const DriveInfo d = currentDrive();
        if (d.drive < 0 || m_viewOnly)
            return;
        const QString p = pickFile(this, d.role);
        if (!p.isEmpty())
            vm.options.setDriveFile(d, QDir(vm.dir) == QFileInfo(p).dir() ? QFileInfo(p).fileName() : p, detectFormat(p));
        fillStorage();
    };
    connect(file, &QPushButton::clicked, this, choose);
    connect(m_drives, &QTreeWidget::itemDoubleClicked, this, choose);
    connect(empty, &QPushButton::clicked, this, [this] {
        const DriveInfo d = currentDrive();
        if (d.drive >= 0)
            vm.options.setDriveFile(d, {}, {});
        fillStorage();
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const DriveInfo d = currentDrive();
        if (d.drive >= 0)
            vm.options.removeDrive(d);
        fillStorage();
    });
    const auto update = [=, this] {
        const DriveInfo d = currentDrive();
        file->setEnabled(d.drive >= 0);
        del->setEnabled(d.drive >= 0);
        empty->setEnabled(d.drive >= 0 && !d.file.isEmpty() && (d.role == FileRef::Cdrom || d.role == FileRef::Floppy));
        fillPositions();
    };
    connect(m_drives, &QTreeWidget::currentItemChanged, this, update);
    connect(m_on, &QComboBox::activated, this, [this, added](int n) {
        const DriveInfo d = currentDrive();
        const QString on = m_on->itemData(n).toString();
        if (d.drive >= 0 && !on.isEmpty() && !m_viewOnly)
            added(vm.options.setController(d, on, vm.arch));
    });
    connect(m_position, &QComboBox::activated, this, [this](int n) {
        const DriveInfo d = currentDrive();
        const QList<Position> l = vm.options.positions(d, vm.arch, vm.engine);
        if (d.drive < 0 || n < 0 || n >= l.size() || m_viewOnly)
            return;
        if (!l[n].current)
            vm.options.setPosition(d, l[n], vm.arch);
        fillStorage();
    });
    update();
    return w;
}

DriveInfo Editor::currentDrive() const
{
    const int n = m_drives->indexOfTopLevelItem(m_drives->currentItem());
    const QList<DriveInfo> l = vm.options.drives(vm.arch);
    return n >= 0 && n < l.size() ? l[n] : DriveInfo{};
}

void Editor::fillPositions()
{
    m_position->clear();
    m_on->clear();
    const DriveInfo d = currentDrive();
    const QList<ScsiCard> cards = vm.options.scsiCards();
    const bool choice = !cards.isEmpty() && vm.engine.isEmpty() && vm.options.hasIde(vm.arch);
    m_on->setVisible(choice);
    m_onLabel->setVisible(choice);
    if (choice && d.bus != DriveInfo::Other) {
        m_on->addItem(tr("IDE"), OptionList::ide);
        for (const ScsiCard &c : cards)
            m_on->addItem(ControllerBox::label(c, cards), c.bus);
        int is = d.bus == DriveInfo::Ide && d.group.isEmpty() ? 0 : -1;
        for (int i = 0; i < cards.size(); ++i)
            if (d.scsi && d.group == cards[i].group())
                is = i + 1;
        m_on->setCurrentIndex(is);
    }
    m_whereLabel->setText(choice ? tr("&Position:") : tr("&Position of the selected drive:"));
    m_on->setEnabled(m_on->count() && !m_viewOnly);
    const QList<DriveInfo> all = vm.options.drives(vm.arch);
    int now = -1;
    const QList<Position> places = d.drive < 0 ? QList<Position>() : vm.options.positions(d, vm.arch, vm.engine);
    const bool pairs = std::any_of(places.begin(), places.end(), [](const Position &p) { return p.unit == 1; });   // not SATA
    for (const Position &p : places) {
        QString text = p.place;
        if (d.bus == DriveInfo::Ide && pairs)
            text += p.unit ? tr(" (channel %1, slave)").arg(p.channel) : tr(" (channel %1, master)").arg(p.channel);
        for (const DriveInfo &x : all)
            if (x.drive == p.taken)
                text += tr(" - swap with %1").arg(x.file.isEmpty() ? roleName(x.role) : QFileInfo(x.file).fileName());
        if (p.current)
            now = m_position->count();
        m_position->addItem(text);
    }
    m_position->setEnabled(m_position->count() > 1 && !m_viewOnly);
    if (!m_position->count() && d.drive >= 0)
        m_position->addItem(tr("Set by the machine"));
    m_position->setCurrentIndex(m_position->isEnabled() || now >= 0 ? now : 0);
}

void Editor::fillStorage()
{
    const int row = m_drives->indexOfTopLevelItem(m_drives->currentItem());
    m_drives->clear();
    const QList<ScsiCard> cards = vm.options.scsiCards();
    for (const DriveInfo &d : vm.options.drives(vm.arch)) {
        QString place = d.place;                // which SCSI 3?
        if (d.scsi && cards.size() > 1)
            place += tr(" on %1").arg(d.group.isEmpty() ? tr("the first card") : d.group.section('.', 0, 0));
        const bool gone = !d.file.isEmpty() && !QFileInfo::exists(vm.path(d.file)) && !d.file.contains(':');
        auto *i = new QTreeWidgetItem(m_drives, {place, roleName(d.role),
                                                 d.file.isEmpty() ? tr("(empty)") : gone ? tr("%1 (not there)").arg(d.file) : d.file,
                                                 d.format});
        i->setToolTip(2, d.file.isEmpty() ? QString() : vm.path(d.file));
        if (gone)
            i->setForeground(2, QColor(0xc0, 0x39, 0x2b));
    }
    for (int c : {0, 1, 3})
        m_drives->resizeColumnToContents(c);
    m_drives->setCurrentItem(m_drives->topLevelItem(qMax(0, qMin(row, m_drives->topLevelItemCount() - 1))));
    fillPositions();
}

// ---- which emulator

QWidget *Editor::enginePage()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    m_engine = new QComboBox;
    for (const QString &e : Engine::choices(vm))
        m_engine->addItem(Engine::label(e), e);
    m_engine->setCurrentIndex(qMax(0, m_engine->findData(vm.engine)));
    m_engine->setEnabled(m_engine->count() > 1);
    m_engineProgram = new QLineEdit(vm.engineProgram);
    auto *pick = new QPushButton(tr("Choose..."));
    auto *h = new QHBoxLayout;
    h->addWidget(m_engineProgram);
    h->addWidget(pick);
    auto *f = new QFormLayout;
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    f->addRow(tr("Run this VM in:"), m_engine);
    v->addLayout(f);
    m_engineNote = new QLabel;
    m_engineNote->setWordWrap(true);
    m_engineNote->setOpenExternalLinks(true);
    v->addWidget(m_engineNote);
    m_engineBox = new QWidget;
    auto *b = new QVBoxLayout(m_engineBox);
    b->setContentsMargins(0, 0, 0, 0);
    auto *pf = new QFormLayout;
    pf->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    pf->addRow(tr("Program:"), h);
    b->addLayout(pf);
    m_engineProps = new PropertyTable;
    b->addWidget(m_engineProps, 1);
    auto *more = new QLineEdit;
    more->setObjectName("edits");
    auto *add = new QPushButton(tr("Add"));
    more->setPlaceholderText(tr("Any other setting from its config file, eg: section.name = value"));
    auto *mh = new QHBoxLayout;
    mh->addWidget(more);
    mh->addWidget(add);
    b->addLayout(mh);
    v->addWidget(m_engineBox, 1);
    v->addStretch();
    connect(m_engine, &QComboBox::currentIndexChanged, this, [this] {
        vm.engine = m_engine->currentData().toString();
        vm.settings = {};                       // these mean nothing to another one
        vm.engineProgram.clear();
        m_engineProgram->clear();
        fillEngine();
    });
    connect(m_engineProgram, &QLineEdit::textEdited, this, [this](const QString &t) { vm.engineProgram = t.trimmed(); });
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, tr("Program"));
        if (!p.isEmpty())
            m_engineProgram->setText(vm.engineProgram = p);
    });
    connect(m_engineProps, &PropertyTable::edited, this, [this](const QString &k, const QString &val) {
        val.isEmpty() ? vm.settings.remove(k) : vm.settings.set(k, val);
    });
    const auto addSetting = [this, more] {
        const QString k = more->text().section('=', 0, 0).trimmed(), val = more->text().section('=', 1).trimmed();
        if (k.isEmpty() || val.isEmpty())
            return;
        vm.settings.set(k, val);
        more->clear();
        m_engineProps->show(Engine::settings(vm), vm.settings);
    };
    connect(add, &QPushButton::clicked, this, addSetting);
    connect(more, &QLineEdit::returnPressed, this, addSetting);
    return w;
}

void Editor::fillEngine()
{
    const bool other = !vm.engine.isEmpty();
    m_engineBox->setVisible(other);
    const QString found = other ? Engine::find(vm.engine, m_emus) : QString();
    m_engineProgram->setPlaceholderText(found.isEmpty() ? tr("not found: add its folder in Settings") : found);
    m_engineNote->setText(other ? Engine::about(vm) + QString(" <a href=\"%1\">%1</a>").arg(Engine::home(vm.engine))
                                : m_engine->count() > 1 ? tr("lemu's settings are on the other pages.")
                                                        : tr("Only lemu emulates this machine; its settings are on the other pages."));
    if (other)
        m_engineProps->show(Engine::settings(vm), vm.settings);
    // pages that only lemu reads
    for (int i = 0; i < m_list->count(); ++i) {
        const QString t = m_list->item(i)->text();
        const bool lemus = t == tr("Machine options") || t == tr("Devices") || t == tr("All options");
        m_list->item(i)->setFlags(other && lemus ? Qt::NoItemFlags : Qt::ItemIsSelectable | Qt::ItemIsEnabled);
    }
    for (QWidget *x : std::initializer_list<QWidget *>{m_machine, m_cpu, m_vga, m_display, m_place, m_screen, m_boot, m_clock, m_emulator})
        x->setEnabled((!other || (x == m_machine && vm.engine == "previous")) && !(m_viewOnly && qobject_cast<QComboBox *>(x)));
}

// ---- devices

QWidget *Editor::devicePage()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->addWidget(new QLabel(tr("Cards and other devices, apart from drives and network cards:")));
    m_devices = new QListWidget;
    m_devices->setMaximumHeight(130);
    v->addWidget(m_devices);
    auto *add = new QPushButton(tr("Add device..."));
    auto *del = new QPushButton(tr("Remove"));
    v->addLayout(buttons({add, del}));
    m_deviceProps = new PropertyTable;
    v->addWidget(m_deviceProps, 1);
    connect(m_devices, &QListWidget::currentRowChanged, this, &Editor::showDevice);
    connect(add, &QPushButton::clicked, this, &Editor::addDevice);
    connect(del, &QPushButton::clicked, this, [this] {
        if (auto *i = m_devices->currentItem()) {
            vm.options.removeAt(i->data(Qt::UserRole).toInt());
            fillDevices();
        }
    });
    connect(m_deviceProps, &PropertyTable::edited, this, [this](const QString &k, const QString &val) {
        auto *i = m_devices->currentItem();
        if (!i)
            return;
        Option &o = vm.options[i->data(Qt::UserRole).toInt()];
        Props p(o.value);
        if (val.isEmpty())
            p.remove(k);
        else
            p.set(k, val);
        o.value = p.toString();
        i->setText(o.value);
    });
    return w;
}

void Editor::fillDevices(int select)
{
    QSet<int> elsewhere;
    for (const DriveInfo &d : vm.options.drives(vm.arch))
        elsewhere << d.device;
    for (const NetInfo &n : vm.options.nics())
        elsewhere << n.device;
    {
        const QSignalBlocker b(m_devices);
        m_devices->clear();
        for (int i = 0; i < vm.options.size(); ++i)
            if (vm.options[i].name == "device" && !elsewhere.contains(i)) {
                auto *it = new QListWidgetItem(vm.options[i].value, m_devices);
                it->setData(Qt::UserRole, i);
                if (i == select)
                    m_devices->setCurrentItem(it);
            }
        if (!m_devices->currentItem())
            m_devices->setCurrentRow(0);
    }
    showDevice();
}

void Editor::showDevice()
{
    auto *i = m_devices->currentItem();
    if (!i) {
        m_deviceProps->setRowCount(0);
        return;
    }
    const Props p(vm.options[i->data(Qt::UserRole).toInt()].value);
    m_deviceProps->show(m_lemu ? m_lemu->deviceProperties(p.type()) : QList<Property>(), p);
}

void Editor::addDevice()
{
    if (!m_lemu) {
        QMessageBox::information(this, tr("RetroWorkstation"), tr("lemu for this architecture is needed to list its devices."));
        return;
    }
    QDialog d(this);
    d.setWindowTitle(tr("Add device"));
    d.resize(620, 520);
    auto *v = new QVBoxLayout(&d);
    auto *search = new QLineEdit;
    search->setPlaceholderText(tr("Search"));
    auto *tree = new QTreeWidget;
    tree->setHeaderLabels({tr("Device"), tr("Bus"), tr("Description")});
    QHash<QString, QTreeWidgetItem *> groups;
    for (const Device &x : m_lemu->devices) {
        if (x.category == "Network" || x.category == "CPU")
            continue;                           // they have their own pages
        if (!groups.contains(x.category))
            groups[x.category] = new QTreeWidgetItem(tree, {x.category});
        new QTreeWidgetItem(groups[x.category], {x.name, x.bus, x.description});
    }
    tree->setColumnWidth(0, 240);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(search);
    v->addWidget(tree);
    v->addWidget(new QLabel(tr("Whether a card works depends on the machine and on the guest having a driver.")));
    v->addWidget(b);
    connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(tree, &QTreeWidget::itemDoubleClicked, &d, [&](QTreeWidgetItem *i) {
        if (i->parent())
            d.accept();
    });
    connect(search, &QLineEdit::textChanged, &d, [tree](const QString &t) {
        for (int g = 0; g < tree->topLevelItemCount(); ++g) {
            auto *group = tree->topLevelItem(g);
            bool any = false;
            for (int c = 0; c < group->childCount(); ++c) {
                auto *i = group->child(c);
                const bool hit = (i->text(0) + ' ' + i->text(2)).contains(t, Qt::CaseInsensitive);
                i->setHidden(!hit);
                any |= hit;
            }
            group->setHidden(!any);
            group->setExpanded(any && !t.isEmpty());
        }
    });
    if (d.exec() == QDialog::Accepted && tree->currentItem() && tree->currentItem()->parent()) {
        vm.options.append({"device", tree->currentItem()->text(0), true});
        fillDevices(int(vm.options.size()) - 1);
    }
}

// ---- all options

QWidget *Editor::optionsPage()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->addWidget(new QLabel(m_viewOnly ? tr("Everything lemu is given:")
                                       : tr("Everything lemu is given. Anything it understands can go here.")));
    m_options = new QTableWidget(0, 2);
    m_options->setHorizontalHeaderLabels({tr("Option"), tr("Value")});
    m_options->horizontalHeader()->setStretchLastSection(true);
    m_options->verticalHeader()->hide();
    m_options->setSelectionBehavior(QTableWidget::SelectRows);
    v->addWidget(m_options, 3);
    auto *add = new QPushButton(tr("Add"));
    auto *del = new QPushButton(tr("Remove"));
    auto *up = new QPushButton(tr("Move up"));
    auto *down = new QPushButton(tr("Move down"));
    v->addLayout(buttons({add, del, up, down}));
    v->addWidget(new QLabel(tr("Command:")));
    m_preview = new QPlainTextEdit;
    m_preview->setReadOnly(true);
    v->addWidget(m_preview, 2);
    connect(m_options, &QTableWidget::cellChanged, this, [this](int r, int c) {
        if (m_loading || r >= vm.options.size())
            return;
        const QString t = m_options->item(r, c)->text().trimmed();
        if (c == 0) {
            vm.options[r].name = QString(t).remove(QRegularExpression("^-+"));
        } else {
            vm.options[r].value = t;
            vm.options[r].hasValue = !t.isEmpty();
        }
        preview();
    });
    connect(add, &QPushButton::clicked, this, [this] {
        vm.options.append({"option", {}, false});
        fillOptions(int(vm.options.size()) - 1);
        m_options->editItem(m_options->item(m_options->rowCount() - 1, 0));
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const int r = m_options->currentRow();
        if (r >= 0)
            vm.options.removeAt(r);
        fillOptions(r);
    });
    const auto move = [this](int by) {
        const int r = m_options->currentRow();
        if (r < 0 || r + by < 0 || r + by >= vm.options.size())
            return;
        vm.options.swapItemsAt(r, r + by);
        fillOptions(r + by);
    };
    connect(up, &QPushButton::clicked, this, [move] { move(-1); });
    connect(down, &QPushButton::clicked, this, [move] { move(1); });
    return w;
}

void Editor::fillOptions(int select)
{
    const bool was = m_loading;
    m_loading = true;
    m_options->setRowCount(0);
    for (const Option &o : vm.options) {
        const int r = m_options->rowCount();
        m_options->insertRow(r);
        m_options->setItem(r, 0, new QTableWidgetItem('-' + o.name));
        m_options->setItem(r, 1, new QTableWidgetItem(o.value));
        m_options->item(r, 1)->setToolTip(o.value);
    }
    if (select >= 0)
        m_options->setCurrentCell(qMin(select, m_options->rowCount() - 1), 0);
    m_loading = was;
    preview();
}

void Editor::preview()
{
    if (!m_command.isEmpty()) {
        m_preview->setPlainText(m_command);
        return;
    }
    QStringList l;
    for (const QString &a : vm.arguments() + (m_lemu ? m_lemu->launchArgs : QStringList()))
        l << shellQuote(a);
    m_preview->setPlainText((m_lemu ? shellQuote(m_lemu->binary) : "qemu-system-" + vm.arch) + ' ' + l.join(' '));
}

QWidget *Editor::notesPage()
{
    m_notes = new QPlainTextEdit;
    connect(m_notes, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_loading)
            vm.notes = m_notes->toPlainText();
    });
    return m_notes;
}

void Editor::accept()
{
    if (m_viewOnly) {
        reject();
        return;
    }
    if (vm.name.isEmpty()) {
        QMessageBox::information(this, tr("RetroWorkstation"), tr("The VM needs a name."));
        return;
    }
    vm.options.removeIf([](const Option &o) { return o.name.isEmpty(); });
    QString e;
    if (!vm.save(&e)) {
        QMessageBox::warning(this, tr("RetroWorkstation"), e);
        return;
    }
    QDialog::accept();
}
