// SPDX-License-Identifier: GPL-2.0-or-later
#include "exchangedialog.h"
#include "engine.h"
#include "ui.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFormLayout>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QStorageInfo>
#include <QVBoxLayout>

static QString amount(qint64 bytes) { return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat); }

static QString platformName(const QString &p)
{
    const QString os = p.section('-', 0, 0), cpu = p.section('-', 1);
    return (os == "macos" ? "macOS" : os == "linux" ? "Linux" : os == "windows" ? "Windows" : os)
         + (cpu == "arm64" || cpu == "aarch64" ? QObject::tr(" on ARM") : cpu.isEmpty() ? QString() : QObject::tr(" on %1").arg(cpu));
}

static QLabel *wrapped(const QString &text)
{
    auto *l = new QLabel(text);
    l->setWordWrap(true);
    return l;
}

// ---- export

ExportDialog::ExportDialog(const Vm &vm, QWidget *parent) : QDialog(parent), m_vm(vm)
{
    setWindowTitle(tr("Export %1").arg(vm.name));
    auto *v = new QVBoxLayout(this);
    v->addWidget(wrapped(tr("Makes one file with this VM's settings and NVRAM, to keep or to import on another computer. "
                            "Also put in it:")));
    ExportPlan plan;
    QString error;
    qint64 size[3] = {0, 0, 0};
    int count[3] = {0, 0, 0};
    if (planExport(vm, {}, Settings::emulators(), &plan, &error))
        for (const ExchangeFile &f : plan.files) {
            const int kind = f.role == FileRef::Disk ? 0 : f.role == FileRef::Cdrom || f.role == FileRef::Floppy ? 1
                           : f.role == FileRef::Firmware || f.role == FileRef::Kernel ? 2 : -1;
            if (kind >= 0 && !f.source.isEmpty()) {
                size[kind] += f.size;
                ++count[kind];
            }
        }
    const auto box = [&](const QString &text, int kind, bool on, const QString &tip) {
        auto *b = new QCheckBox(kind < 0 ? text : count[kind] ? text + " (" + amount(size[kind]) + ')' : text + ' ' + tr("(none)"));
        b->setEnabled(kind < 0 || count[kind]);
        b->setChecked(on && b->isEnabled());
        b->setToolTip(tip);
        v->addWidget(b);
        return b;
    };
    disks = box(tr("Hard disks"), 0, true, tr("Without them, importing can make blank ones of the same size."));
    media = box(tr("CDs and floppies in its drives"), 1, false, {});
    roms = box(tr("ROMs"), 2, true, tr("Those this VM names. Many are copyrighted: leave them out of a file you share."));
    emulator = box(tr("The emulator, for %1 only").arg(platformName(thisPlatform())), -1, false,
                   tr("%1 with the libraries and firmware it needs, so the VM keeps running in this very version.").arg(plan.label));
    v->addWidget(wrapped(tr("ROMs, disks and discs can be copyrighted. Mind that when you share the file.")));
    if (!error.isEmpty())
        v->addWidget(wrapped("<b>" + error.toHtmlEscaped() + "</b>"));
    v->addStretch();
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *go = b->addButton(tr("Export..."), QDialogButtonBox::AcceptRole);
    go->setEnabled(error.isEmpty());
    connect(b, &QDialogButtonBox::accepted, this, &ExportDialog::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(b);
    go->setDefault(true);
    go->setFocus();
    resize(460, sizeHint().height());
}

void ExportDialog::accept()
{
    QSettings s;
    QString name = m_vm.name;
    name.replace(QRegularExpression("[/\\\\:]"), "-");
    const QString path = QFileDialog::getSaveFileName(this, windowTitle(), s.value("exportFolder", QDir::homePath()).toString() + '/' + name + ".rwvm.tar.zst",
                                                      tr("RetroWorkstation VMs (*.tar.zst)"));
    if (path.isEmpty())
        return;
    s.setValue("exportFolder", QFileInfo(path).absolutePath());
    if (exportTo(path))
        QDialog::accept();
}

bool ExportDialog::exportTo(const QString &path)
{
    ExportPlan plan;
    QString error;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = planExport(m_vm, {disks->isChecked(), media->isChecked(), roms->isChecked(), emulator->isChecked()},
                               Settings::emulators(), &plan, &error);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(this, m_vm.name, error);
        return false;
    }
    if (!runLong(this, tr("Exporting %1...").arg(m_vm.name), [&](Progress *p, QString *e) { return writeExport(plan, path, p, e); }))
        return false;
    written = path;
    return true;
}

// ---- import

ImportVmDialog::ImportVmDialog(const ImportPlan &plan, QWidget *parent) : QDialog(parent), m_plan(plan)
{
    setWindowTitle(tr("Import a VM"));
    resize(760, 460);
    auto *v = new QVBoxLayout(this);
    auto *f = new QFormLayout;
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    name = new QLineEdit(plan.vm.name);
    f->addRow(tr("Name:"), name);
    f->addRow(tr("Machine:"), new QLabel(archLabel(plan.vm.arch) + ", " + Engine::machineName(plan.vm)));
    if (!plan.label.isEmpty())
        f->addRow(tr("It ran in:"), new QLabel(plan.label));
    v->addLayout(f);
    auto *box = new QWidget;
    auto *g = new QGridLayout(box);
    QHash<QString, int> blanks;                 // NVRAM that may start out empty
    for (const FileRef &r : plan.vm.options.files(plan.vm.arch))
        if (r.blankSize)
            blanks[r.path] = r.blankSize;
    int n = 0;
    for (const ImportPlan::File &x : plan.files) {
        const bool disk = x.role == FileRef::Disk, drive = x.role == FileRef::Cdrom || x.role == FileRef::Floppy;
        const double gb = double(x.capacity) / (1 << 30);
        const QString size = x.capacity ? QString::number(gb, 'g', 4) : "2";
        Row r{new QComboBox, new QLineEdit, new QPushButton(tr("Choose..."))};
        if (x.included)
            r.action->addItem(tr("The one in the file (%1)").arg(amount(x.size)), ImportPlan::Keep);
        if (disk && x.format != "aaruformat")
            r.action->addItem(tr("New blank disk, size in GB:"), ImportPlan::Blank);
        else if (blanks.contains(x.name))
            r.action->addItem(tr("Blank: the machine's own defaults"), ImportPlan::Blank);
        if (drive)
            r.action->addItem(tr("Leave the drive empty"), ImportPlan::Leave);
        r.action->addItem(tr("Use this file:"), ImportPlan::Use);
        if (!drive)
            r.action->addItem(tr("Decide later"), ImportPlan::Leave);
        const auto update = [r, disk, size] {
            const int a = r.action->currentData().toInt();
            r.text->setVisible(a == ImportPlan::Use || (disk && a == ImportPlan::Blank));
            r.pick->setVisible(a == ImportPlan::Use);
            r.text->setText(disk && a == ImportPlan::Blank ? size : QString());
        };
        connect(r.action, &QComboBox::currentIndexChanged, this, update);
        connect(r.pick, &QPushButton::clicked, this, [this, r, role = x.role] {
            const QString s = pickFile(this, role);
            if (!s.isEmpty())
                r.text->setText(s);
        });
        update();
        g->addWidget(new QLabel("<b>" + roleName(x.role) + "</b><br>" + x.name.toHtmlEscaped()), n, 0);
        g->addWidget(r.action, n, 1);
        g->addWidget(r.text, n, 2);
        g->addWidget(r.pick, n++, 3);
        rows << r;
    }
    g->setColumnStretch(2, 1);
    g->setRowStretch(n, 1);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(box);
    v->addWidget(scroll, 1);
    emulator = new QCheckBox(plan.canUseEmulator ? tr("Use the emulator in the file. It is a program: only if you trust who made it")
                                                 : tr("The emulator in the file is for %1").arg(platformName(plan.platform)));
    emulator->setEnabled(plan.canUseEmulator);
    emulator->setVisible(!plan.platform.isEmpty());
    v->addWidget(emulator);
    v->addWidget(wrapped(tr("A VM's settings can give its guest access to files and the network of this computer. If it is not your own, "
                            "look at them with Edit before you start it.")));
    auto *b = new QDialogButtonBox(QDialogButtonBox::Cancel);
    b->addButton(tr("Import"), QDialogButtonBox::AcceptRole)->setDefault(true);
    connect(b, &QDialogButtonBox::accepted, this, &ImportVmDialog::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(b);
}

void ImportVmDialog::accept()
{
    ImportPlan plan = m_plan;
    plan.vm.name = name->text().trimmed();
    const auto stop = [this](const QString &text) { QMessageBox::warning(this, windowTitle(), text); };
    if (plan.vm.name.isEmpty())
        return stop(tr("The VM needs a name."));
    QHash<QString, int> blanks;
    for (const FileRef &r : plan.vm.options.files(plan.vm.arch))
        blanks[r.path] = r.blankSize;
    for (int i = 0; i < rows.size(); ++i) {
        ImportPlan::File &f = plan.files[i];
        f.action = ImportPlan::Action(rows[i].action->currentData().toInt());
        const QString text = rows[i].text->text().trimmed();
        if (f.action == ImportPlan::Use) {
            if (!QFileInfo(text).isFile())
                return stop(tr("Choose a file for %1.").arg(f.name));
            f.use = text;
        } else if (f.action == ImportPlan::Blank && f.role == FileRef::Disk) {
            // exactly as large as it was, unless another size was typed
            f.blank = f.capacity && !rows[i].text->isModified() ? f.capacity : diskBytes(gigabytesIn(text));
            if (f.blank <= 0)
                return stop(tr("Give a size in GB for %1.").arg(f.name));
        } else if (f.action == ImportPlan::Blank)
            f.blank = blanks.value(f.name);
    }
    plan.useEmulator = emulator->isChecked();
    const Emulators emus = Settings::emulators();
    plan.qemuImg = emus.tool("qemu-img", emus.find(plan.vm.arch));
    const QString library = Settings::library();
    QDir().mkpath(library);
    if (const qint64 room = QStorageInfo(library).bytesAvailable(); room >= 0 && plan.bytes() > room
        && QMessageBox::question(this, windowTitle(), tr("Its files can take up to %1, and only %2 is free. Import it anyway?")
                                                          .arg(amount(plan.bytes()), amount(room))) != QMessageBox::Yes)
        return;
    if (runLong(this, tr("Importing %1...").arg(plan.vm.name),
                [&](Progress *p, QString *e) { return importExport(plan, library, p, &made, e); }))
        QDialog::accept();
}
