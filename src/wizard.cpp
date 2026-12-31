// SPDX-License-Identifier: GPL-2.0-or-later
#include "wizard.h"
#include "controllers.h"
#include "engine.h"
#include "network.h"
#include "ui.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

static QString notHere(const QString &engine, const Vm &vm, const Emulators &emus)
{
    if (!(engine.isEmpty() ? emus.find(vm.arch) : Engine::find(engine, emus)).isEmpty())
        return engine.isEmpty() && !emus.has(vm.arch, vm.machine())
                   ? NewVmWizard::tr(" (none found here has the machine %1)").arg(vm.machine()) : QString();
    return NewVmWizard::tr(" (not found here)");
}

NewVmWizard::NewVmWizard(QWidget *parent) : QWizard(parent), emus(Settings::emulators())
{
    setWindowTitle(tr("New virtual machine"));
    setWizardStyle(ModernStyle);
    setOption(NoBackButtonOnStartPage);
    setOption(NoCancelButton, false);           // off by default on a Mac
    addPage(new GuestPage(this));
    addPage(new BasicsPage(this));
    addPage(new NetworkPage(this));             // before the files, which remember their options by number
    addPage(new FilesPage(this));
    resize(860, 640);
}

// ---- which system

GuestPage::GuestPage(NewVmWizard *w) : QWizardPage(w), w(w)
{
    setTitle(tr("What do you want to run?"));
    setSubTitle(tr("Most entries have the hardware settings lemu's own recipe uses for that system."));
    m_all = loadTemplates();
    m_search = new QLineEdit;
    m_search->setPlaceholderText(tr("Search: solaris, next, alpha, 715..."));
    m_search->setClearButtonEnabled(true);
    m_tree = new QTreeWidget;
    m_tree->setHeaderHidden(true);
    m_tree->setIconSize({20, 20});
    m_about = new QLabel;
    m_about->setWordWrap(true);
    m_about->setTextFormat(Qt::RichText);
    m_about->setAlignment(Qt::AlignTop);
    m_about->setOpenExternalLinks(true);
    m_about->setMargin(10);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(m_about);
    auto *split = new QSplitter;
    split->addWidget(m_tree);
    split->addWidget(scroll);
    split->setSizes({430, 400});
    auto *v = new QVBoxLayout(this);
    v->addWidget(m_search);
    v->addWidget(split, 1);

    const QStringList have = w->emus.arches();
    QHash<QString, QString> engines;
    for (const char *id : {"iris", "es40", "previous"})
        engines[QLatin1StringView(id)] = Engine::find(QLatin1StringView(id), w->emus);
    QHash<QString, QTreeWidgetItem *> groups;
    for (int i = 0; i < m_all.size(); ++i) {
        const Template &t = m_all[i];
        const QString key = t.vendor + '/' + t.family;
        if (!groups.contains(t.vendor))
            groups[t.vendor] = new QTreeWidgetItem(m_tree, {t.vendor});
        if (!groups.contains(key))
            groups[key] = new QTreeWidgetItem(groups[t.vendor], {t.family});
        auto *it = new QTreeWidgetItem(groups[key], {t.name});
        it->setData(0, Qt::UserRole, t.id);
        it->setData(0, Qt::UserRole + 1, i);
        it->setIcon(0, archIcon(t.arch));
        const auto here = [&](const QString &engine) {
            if (!engine.isEmpty())
                return !engines.value(engine).isEmpty();
            // Few lemus have the Ultra 2 yet. Asking for every machine would take long.
            return have.contains(t.arch) && (!t.id.startsWith("ultra2/") || w->emus.has(t.arch, "ultra2"));
        };
        const QStringList can = Engine::choices(t.instantiate());
        if (std::none_of(can.begin(), can.end(), here))
            it->setForeground(0, palette().placeholderText());
    }
    auto *blank = new QTreeWidgetItem(m_tree, {tr("Empty machine")});
    for (const QString &a : have) {
        auto *it = new QTreeWidgetItem(blank, {archLabel(a)});
        it->setData(0, Qt::UserRole, "empty/" + a);
        it->setData(0, Qt::UserRole + 1, -1);
        it->setIcon(0, archIcon(a));
    }
    connect(m_search, &QLineEdit::textChanged, this, &GuestPage::filter);
    connect(m_tree, &QTreeWidget::currentItemChanged, this, [this] {
        showCurrent();
        emit completeChanged();
    });
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) {
        if (i->data(0, Qt::UserRole).isValid())
            wizard()->next();
    });
    showCurrent();
}

void GuestPage::filter(const QString &text)
{
    const QStringList words = text.simplified().split(' ', Qt::SkipEmptyParts);
    std::function<bool(QTreeWidgetItem *, const QString &)> walk = [&](QTreeWidgetItem *i, const QString &above) {
        const QVariant n = i->data(0, Qt::UserRole + 1);
        QString all = above + ' ' + i->text(0);
        if (n.isValid() && n.toInt() >= 0) {
            const Template &t = m_all[n.toInt()];
            all += ' ' + t.id + ' ' + t.summary + ' ' + t.arch + ' ' + archLabel(t.arch) + ' ' + t.unixzoo;
        }
        bool show = false;
        for (int c = 0; c < i->childCount(); ++c)
            show |= walk(i->child(c), all);
        if (n.isValid())
            show = std::all_of(words.begin(), words.end(),
                               [&](const QString &w) { return all.contains(w, Qt::CaseInsensitive); });
        i->setHidden(!show);
        i->setExpanded(show && !words.isEmpty());
        return show;
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        walk(m_tree->topLevelItem(i), {});
}

static QString zooLink(const QString &card)
{
    if (card.isEmpty())
        return {};
    return QObject::tr("<p>UNIX ZOO: <a href=\"https://www.unixzoo.com/\">%1</a></p>").arg(card.toHtmlEscaped());
}

void GuestPage::showCurrent()
{
    auto *i = m_tree->currentItem();
    const QVariant n = i ? i->data(0, Qt::UserRole + 1) : QVariant();
    if (!n.isValid()) {
        m_about->setText(tr("<p>Pick a system on the left.</p><p>Grey entries need an emulator "
                            "that RetroWorkstation has not found on this computer.</p>"));
        return;
    }
    if (n.toInt() < 0) {
        m_about->setText(tr("<h3>%1</h3><p>Only a machine and memory. Add disks and cards yourself.</p>").arg(i->text(0)));
        return;
    }
    const Template &t = m_all[n.toInt()];
    QString html = "<h3>" + t.name.toHtmlEscaped() + "</h3><p>" + t.summary.toHtmlEscaped() + "</p>";
    Vm asVm = t.instantiate();
    asVm.engine = Engine::suggested(asVm, w->emus);
    QStringList runs;
    for (const QString &e : Engine::choices(asVm)) {
        runs << Engine::label(e) + notHere(e, asVm, w->emus);
    }
    html += tr("<p>Runs in: %1</p>").arg(runs.join(", "));
    QStringList need;
    for (const FileRef &f : t.options.files(t.arch))
        if (Engine::uses(asVm, f))
            need << "<li>" + roleName(f.role) + ": <tt>" + f.path.toHtmlEscaped() + "</tt></li>";
    if (!need.isEmpty())
        html += tr("<p>Files it uses:</p><ul>%1</ul>").arg(need.join(QString()));
    html += zooLink(t.unixzoo);
    if (!t.notes.isEmpty())
        html += tr("<p><b>From lemu's notes for its ready-made kit</b></p>") + "<p style=\"white-space:pre-wrap\">" +
                t.notes.toHtmlEscaped() + "</p>";
    m_about->setText(html);
}

bool GuestPage::isComplete() const
{
    auto *i = m_tree->currentItem();
    return i && i->data(0, Qt::UserRole).isValid();
}

bool GuestPage::choose(const QString &id)
{
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->data(0, Qt::UserRole).toString() == id) {
            m_tree->setCurrentItem(*it);
            return true;
        }
    return false;
}

bool GuestPage::validatePage()
{
    const auto *i = m_tree->currentItem();
    const int n = i->data(0, Qt::UserRole + 1).toInt();
    if (n >= 0) {
        w->vm = m_all[n].instantiate();
        w->vm.engine = Engine::suggested(w->vm, w->emus);
        return true;
    }
    w->vm = {};
    w->vm.arch = i->data(0, Qt::UserRole).toString().section('/', 1);
    w->vm.name = tr("New %1 machine").arg(archLabel(w->vm.arch));
    QString error;
    const auto l = Lemu::probe(w->emus.find(w->vm.arch), &error);
    if (!l) {
        QMessageBox::warning(this, tr("RetroWorkstation"), error);
        return false;
    }
    QString m = l->machines.first().name;
    for (const Machine &x : l->machines)
        if (x.isDefault)
            m = x.name;
    w->vm.options.setValue("M", m);
    return true;
}

// ---- name, machine, memory

BasicsPage::BasicsPage(NewVmWizard *w) : QWizardPage(w), w(w)
{
    setTitle(tr("Name and machine"));
    m_name = new QLineEdit;
    m_memory = new QLineEdit;
    m_memory->setPlaceholderText(tr("the machine's default"));
    m_machine = new QComboBox;
    m_machine->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_machine->setMinimumContentsLength(40);
    m_cd = new QLineEdit;
    m_cd->setPlaceholderText(tr("none"));
    m_engine = new QComboBox;
    m_where = new QLabel;
    m_where->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_warning = new QLabel;
    m_warning->setWordWrap(true);
    auto *pick = new QPushButton(tr("Choose..."));
    auto *cd = new QHBoxLayout;
    cd->addWidget(m_cd);
    cd->addWidget(pick);
    auto *f = new QFormLayout(this);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    f->addRow(tr("Name:"), m_name);
    f->addRow(tr("Folder:"), m_where);
    f->addRow(tr("Emulator:"), m_engine);
    f->addRow(tr("Machine:"), m_machine);
    f->addRow(tr("Memory in MB:"), m_memory);
    f->addRow(tr("CD to insert:"), cd);
    f->addRow(m_warning);
    connect(m_name, &QLineEdit::textChanged, this, [this](const QString &t) {
        m_where->setText(QDir::toNativeSeparators(freeFolder(Settings::library(), t)));
        emit completeChanged();
    });
    connect(m_machine, &QComboBox::currentIndexChanged, this, [this] {
        const QString was = Props(this->w->vm.options.value("M")).type();
        if (!this->w->vm.engine.isEmpty())
            return;
        m_warning->setText(this->w->vm.templateId.isEmpty() || machineIn(m_machine) == was
                               ? QString()
                               : tr("The recipe was made for %1. Its other settings may not fit another machine.").arg(was));
    });
    connect(m_engine, &QComboBox::currentIndexChanged, this, &BasicsPage::fillMachine);
    connect(m_machine, &QComboBox::activated, this, &BasicsPage::changeMachine);
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString p = pickFile(this, FileRef::Cdrom);
        if (!p.isEmpty())
            m_cd->setText(p);
    });
}

void BasicsPage::initializePage()
{
    m_name->setText(w->vm.name);
    m_memory->setText(w->vm.options.value("m"));
    m_cd->clear();
    m_warning->clear();
    {
        const QSignalBlocker b(m_engine);
        m_engine->clear();
        for (const QString &e : Engine::choices(w->vm)) {
            m_engine->addItem(Engine::label(e) + notHere(e, w->vm, w->emus), e);
        }
        m_engine->setCurrentIndex(qMax(0, m_engine->findData(w->vm.engine)));
        m_engine->setEnabled(m_engine->count() > 1);
    }
    fillMachine();
}

void BasicsPage::fillMachine()
{
    w->vm.engine = m_engine->currentData().toString();
    const bool lemu = w->vm.engine.isEmpty();
    if (lemu)
        fillMachines(m_machine, w->lemu().data(), w->vm.machine());
    else {
        m_machine->clear();
        m_machine->addItem(Engine::machineName(w->vm));
    }
    m_machine->setEnabled(lemu);
    m_warning->setText(lemu ? QString() : tr("Choose another machine or processor later with Edit, under Emulator."));
}

// The Ultra 5 has IDE disks and the Ultra 2 SCSI, so a system goes from one to
// the other with that machine's settings.
void BasicsPage::changeMachine()
{
    const QString to = machineIn(m_machine), had = w->vm.templateId;
    if (!w->vm.engine.isEmpty() || to == w->vm.machine() || (to != "sun4u" && to != "ultra2"))
        return;
    const QString id = to + '/' + had.section('/', 1);
    const QList<Template> all = loadTemplates();
    const auto from = std::find_if(all.begin(), all.end(), [&](const Template &t) { return t.id == had; });
    const auto other = std::find_if(all.begin(), all.end(), [&](const Template &t) { return t.id == id; });
    if (from == all.end())                      // an empty machine: any will do
        return;
    if (other == all.end()) {
        m_warning->setText(tr("There are no settings for this system on that machine. Its disks may not fit there."));
        return;
    }
    const QString name = m_name->text(), memory = m_memory->text();
    w->vm = other->instantiate();
    m_name->setText(name == from->name ? other->name : name);
    m_memory->setText(memory);
    m_warning->setText(tr("Disks and cards now fit this machine. A disk with a system installed on the other one does not start here."));
}

bool BasicsPage::isComplete() const { return !m_name->text().trimmed().isEmpty(); }
QString BasicsPage::installCd() const { return m_cd->text().trimmed(); }

bool BasicsPage::validatePage()
{
    if (!installCd().isEmpty() && !QFileInfo::exists(installCd())) {
        QMessageBox::warning(this, tr("RetroWorkstation"), tr("There is no file %1.").arg(installCd()));
        return false;
    }
    w->vm.name = m_name->text().trimmed();
    w->vm.options.setValue("m", m_memory->text().trimmed());
    if (w->vm.engine.isEmpty()) {
        Props m(w->vm.options.value("M"));
        m.setType(machineIn(m_machine));
        w->vm.options.setValue("M", m.toString());
    }
    return true;
}

// ---- network

NetworkPage::NetworkPage(NewVmWizard *w) : QWizardPage(w), w(w)
{
    setTitle(tr("Network"));
    setSubTitle(tr("The guest's network cards, and what each is connected to. Edit changes them later."));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->addWidget(box = new NetworkBox(&w->vm.options));
}

void NetworkPage::initializePage()
{
    box->setLemu(w->lemu(), w->vm.engine.isEmpty());
    box->fill();
}

// ---- disks, ROMs and the rest

FilesPage::FilesPage(NewVmWizard *w) : QWizardPage(w), w(w)
{
    setTitle(tr("Disks and files"));
    setSubTitle(tr("Start with new disks, or point to files you already have, such as an unpacked lemu kit."));
    auto *v = new QVBoxLayout(this);
    auto *h = new QHBoxLayout;
    auto *look = new QPushButton(tr("Find them in a folder..."));
    m_found = new QLabel;
    h->addWidget(look);
    h->addWidget(m_found, 1);
    v->addLayout(h);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    m_box = new QWidget;
    scroll->setWidget(m_box);
    v->addWidget(scroll, 1);
    m_extras = new QListWidget;
    m_extras->setMaximumHeight(90);
    v->addWidget(m_extras);
    controllers = new ControllerBox(&w->vm.options);
    controllers->alsoUsed = [this](const QString &bus) {
        return std::any_of(extras.begin(), extras.end(), [&](const Extra &x) { return x.on == bus; });
    };
    v->addWidget(controllers);
    auto *fresh = new QPushButton(tr("Add new disk..."));
    auto *old = new QPushButton(tr("Add existing disk..."));
    auto *del = new QPushButton(tr("Remove added disk"));
    v->addLayout(buttons({fresh, old, del}));
    const auto tell = [this](const QString &error) {
        if (!error.isEmpty())
            QMessageBox::information(this, tr("RetroWorkstation"), error);
    };
    connect(fresh, &QPushButton::clicked, this, [this, tell] {
        const QString kind = Engine::readsQcow2(this->w->vm.engine) ? "disk%1.qcow2" : "disk%1.raw";
        int n = 1;
        while (taken(kind.arg(n)))
            ++n;
        NewDiskDialog d(kind.arg(n), withExtras().nextDiskIsScsi(this->w->vm.arch, controllers->current()), this);
        if (d.exec() == QDialog::Accepted)
            tell(add({d.fileName(), d.format(), d.gigabytes(), controllers->current()}));
    });
    connect(old, &QPushButton::clicked, this, [this, tell] {
        const QString p = pickFile(this, FileRef::Disk);
        if (!p.isEmpty())
            tell(add({QFileInfo(p).absoluteFilePath(), detectFormat(p), 0, controllers->current()}));
    });
    connect(del, &QPushButton::clicked, this, [this] {
        if (const int n = m_extras->currentRow(); n >= 0)
            extras.removeAt(n);
        showExtras();
    });
    connect(m_extras, &QListWidget::currentRowChanged, del, [del](int n) { del->setEnabled(n >= 0); });
    connect(this, &QWizardPage::completeChanged, del, [this, del] {
        m_extras->setVisible(!extras.isEmpty());
        del->setVisible(!extras.isEmpty());
    });
    copyDisks = new QCheckBox(tr("Copy existing disks into the VM's folder, and leave the originals as they are"));
    v->addWidget(copyDisks);
    connect(look, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder with the files"));
        if (!d.isEmpty())
            lookIn(d);
    });
}

bool FilesPage::taken(const QString &name) const
{
    const auto same = [&](const QString &other) { return !name.compare(other, Qt::CaseInsensitive); };
    return std::any_of(rows.begin(), rows.end(), [&](const Row &r) { return same(r.ref.path); }) ||
           std::any_of(extras.begin(), extras.end(), [&](const Extra &x) { return same(x.file); });
}

bool FilesPage::attach(OptionList *o, const QList<Extra> &disks) const
{
    for (const Extra &x : disks)
        if (o->addDisk(x.file, x.format, w->vm.arch, x.on) < 0)
            return false;
    return true;
}

// As accept() will have them: the CD drive comes first.
OptionList FilesPage::withExtras() const
{
    OptionList o = w->vm.options;
    const QList<DriveInfo> all = o.drives(w->vm.arch);
    if (!qobject_cast<BasicsPage *>(w->page(w->pageIds().at(1)))->installCd().isEmpty() &&
        std::none_of(all.begin(), all.end(), [](const DriveInfo &d) { return d.role == FileRef::Cdrom; }))
        o.addCdrom("cd", w->vm.cd, w->vm.arch);
    attach(&o, extras);
    return o;
}

QString FilesPage::add(const Extra &d)
{
    if (taken(d.file))
        return tr("There is already a disk %1.").arg(d.file);
    OptionList o = withExtras();
    if (!attach(&o, {d}))
        return tr("There is no free place left on this controller.");
    extras << d;
    showExtras();
    return {};
}

void FilesPage::showExtras()
{
    m_extras->clear();
    const QList<ScsiCard> cards = w->vm.options.scsiCards();
    for (const Extra &x : std::as_const(extras)) {
        QString text = x.gb > 0 ? tr("New: %1, %2 GB, %3").arg(x.file).arg(x.gb).arg(x.format)
                                : tr("Existing: %1").arg(QDir::toNativeSeparators(x.file));
        for (const ScsiCard &c : cards)
            if (c.bus == x.on)
                text += tr(", on %1").arg(ControllerBox::label(c, cards));
        m_extras->addItem(text);
    }
    m_extras->setCurrentRow(m_extras->count() - 1);
    emit completeChanged();
}

double FilesPage::Row::gigabytes() const
{
    return size ? size->gigabytes(path->text()) : gigabytesIn(path->text());
}

// Back: controllers added here go, as the disks do.
void FilesPage::cleanupPage()
{
    while (w->vm.options.size() > base)
        w->vm.options.removeLast();
    QWizardPage::cleanupPage();
}

void FilesPage::initializePage()
{
    base = controllers->keep = int(w->vm.options.size());
    qDeleteAll(m_box->findChildren<QWidget *>(Qt::FindDirectChildrenOnly));
    delete m_box->layout();
    rows.clear();
    extras.clear();
    showExtras();
    m_found->clear();
    auto *g = new QGridLayout(m_box);
    const auto l = w->vm.engine.isEmpty() ? w->lemu() : QSharedPointer<Lemu>();
    controllers->setVm(l, w->vm.arch, w->vm.engine.isEmpty());
    controllers->fill();
    QStringList seen;
    QSet<int> scsi;
    for (const DriveInfo &d : w->vm.options.drives(w->vm.arch))
        if (d.scsi)
            scsi << d.drive;
    int r = 0;
    for (const FileRef &f : w->vm.options.files(w->vm.arch)) {
        if (!Engine::uses(w->vm, f) || seen.contains(f.path))
            continue;
        seen << f.path;
        auto *what = new QLabel("<b>" + roleName(f.role) + "</b><br>" + f.path.toHtmlEscaped());
        auto *action = new QComboBox;
        auto *path = new QLineEdit;
        auto *pick = new QPushButton(tr("Choose..."));
        bool own = false;
        if (l && f.role == FileRef::Firmware)
            for (const QString &d : l->dataDirs)
                own |= QFileInfo::exists(QDir(d).filePath(f.path));
        const Props p(w->vm.options[f.option].value);
        // the BIOS of an AHA-1540B reaches 1 GB
        const bool small = std::any_of(w->vm.options.begin(), w->vm.options.end(),
                                       [](const Option &o) { return o.name == "device" && Props(o.value).type() == "aha154x"; });
        const QString gb = small ? "1" : w->vm.arch == "sparc64" ? "9" : "2";
        ScsiSize *size = nullptr;
        if (f.role == FileRef::Disk && p.get("format") != "aaruformat") {
            if (scsi.contains(f.option))
                size = new ScsiSize(gb.toDouble());
            action->addItem(size ? tr("New empty disk:") : tr("New empty disk, size in GB:"), Create);
        }
        if (own)
            action->addItem(tr("The one that comes with lemu"), Lemus);
        if (Engine::replaceable(w->vm, f))
            action->addItem(tr("None: use a plain VGA card"), Later);
        if (f.blankSize)
            action->addItem(tr("Blank: the machine's own defaults"), Blank);
        if (f.role == FileRef::Cdrom || f.role == FileRef::Floppy)
            action->addItem(tr("Leave the drive empty"), Empty);
        action->addItem(tr("Use this file:"), Use);
        if (!Engine::replaceable(w->vm, f))
            action->addItem(tr("Decide later"), Later);
        if (action->count() == 2 && !Engine::replaceable(w->vm, f))
            action->setCurrentIndex(1);
        const auto update = [action, path, pick, size, gb] {
            const int a = action->currentData().toInt();
            path->setVisible(a == Use || (a == Create && (!size || size->isCustom())));
            if (size)
                size->setVisible(a == Create);
            pick->setVisible(a == Use);
            if (a == Create && path->text().toDouble() <= 0)
                path->setText(gb);
            else if (a == Use && path->text() == gb)
                path->clear();
        };
        connect(action, &QComboBox::currentIndexChanged, this, update);
        if (size)
            connect(size, &QComboBox::currentIndexChanged, this, update);
        connect(pick, &QPushButton::clicked, this, [this, path, role = f.role] {
            const QString s = pickFile(this, role);
            if (!s.isEmpty())
                path->setText(s);
        });
        g->addWidget(what, r, 0);
        g->addWidget(action, r, 1);
        auto *where = new QHBoxLayout;
        if (size)
            where->addWidget(size);
        where->addWidget(path, 1);
        g->addLayout(where, r, 2);
        g->addWidget(pick, r, 3);
        rows << Row{f, action, path, size};
        update();
        ++r;
    }
    if (rows.isEmpty())
        g->addWidget(new QLabel(tr("This machine needs no files. Add the disks you want below.")), r++, 0);
    g->setColumnStretch(2, 1);
    g->setRowStretch(r, 1);
}

void FilesPage::lookIn(const QString &folder)
{
    int n = 0;
    for (const Row &r : rows) {
        for (const QString &p : {folder + '/' + r.ref.path, folder + '/' + QFileInfo(r.ref.path).fileName()})
            if (QFileInfo::exists(p)) {
                r.action->setCurrentIndex(r.action->findData(Use));
                r.path->setText(QDir::cleanPath(p));
                ++n;
                break;
            }
    }
    m_found->setText(tr("%1 of %2 found there").arg(n).arg(rows.size()));
}

void NewVmWizard::accept()
{
    auto *files = qobject_cast<FilesPage *>(currentPage());
    const auto *basics = qobject_cast<BasicsPage *>(page(pageIds().at(1)));
    for (const auto &r : files->rows)
        if (r.action->currentData() == FilesPage::Use) {
            if (!QFileInfo::exists(r.path->text())) {
                QMessageBox::warning(this, tr("RetroWorkstation"),
                                     tr("Choose a file for %1, or \"Decide later\".").arg(r.ref.path));
                return;
            }
        } else if (r.action->currentData() == FilesPage::Create && r.gigabytes() <= 0) {
            QMessageBox::warning(this, tr("RetroWorkstation"), tr("Give a size in GB for %1.").arg(r.ref.path));
            return;
        }

    Vm v = vm;
    v.dir = freeFolder(Settings::library(), v.name);
    if (!QDir().mkpath(v.dir)) {
        QMessageBox::warning(this, tr("RetroWorkstation"), tr("Cannot make the folder %1.").arg(v.dir));
        return;
    }
    struct Copy { QString from, to; };
    QList<Copy> copies;
    struct NewDisk { QString path, format; double gb; };
    QList<NewDisk> disks;
    struct Zeroed { QString path; QByteArray content; };
    QList<Zeroed> blanks;
    // Options are changed in place, never added or removed, so refs stay right.
    const auto driveAt = [&](int option) {
        for (const DriveInfo &d : v.options.drives())
            if (d.drive == option)
                return d;
        return DriveInfo{};
    };
    for (const auto &r : files->rows) {
        const int a = r.action->currentData().toInt();
        const QString given = r.path->text();
        const FileRef::Role role = r.ref.role;
        const bool media = role == FileRef::Disk || role == FileRef::Cdrom || role == FileRef::Floppy;
        if (a == FilesPage::Create) {
            const DriveInfo d = driveAt(r.ref.option);
            QString fmt = d.format == "raw" ? "raw" : "qcow2", name = r.ref.path;
            if (fmt == "qcow2" && !Engine::readsQcow2(v.engine)) {
                fmt = "raw";
                name = QFileInfo(name).completeBaseName() + ".raw";
                v.options.setDriveFile(d, name, fmt);
            }
            disks << NewDisk{v.path(name), fmt, r.gigabytes()};
        } else if (a == FilesPage::Blank)
            blanks << Zeroed{v.path(r.ref.path), v.options.newNvram(r.ref.blankSize)};
        else if (a == FilesPage::Empty)
            v.options.setDriveFile(driveAt(r.ref.option), {}, {});
        else if (a == FilesPage::Use && media) {
            const QString abs = QFileInfo(given).absoluteFilePath();
            QString name = abs;
            if (role == FileRef::Disk && files->copyDisks->isChecked()) {
                name = QFileInfo(given).fileName();
                copies << Copy{abs, v.path(name)};
            }
            v.options.setDriveFile(driveAt(r.ref.option), name, detectFormat(abs));
        } else if (a == FilesPage::Use && role == FileRef::Folder)
            v.options.setFile(r.ref, QFileInfo(given).absoluteFilePath());
        else if (a == FilesPage::Use)           // ROMs and NVRAM: small, and each VM writes its own
            copies << Copy{QFileInfo(given).absoluteFilePath(), v.path(r.ref.path)};
    }
    for (int i = files->base; i < v.options.size(); ++i) {      // the BIOS of an added controller
        Props p(v.options[i].value);
        const QFileInfo rom(p.get("romfile"));
        if (!p.has("romfile") || !rom.isAbsolute())
            continue;
        if (std::none_of(copies.begin(), copies.end(), [&](const Copy &c) { return c.to == v.path(rom.fileName()); }))
            copies << Copy{rom.filePath(), v.path(rom.fileName())};
        p.set("romfile", rom.fileName());
        v.options[i].value = p.toString();
    }
    if (const QString cd = basics->installCd(); !cd.isEmpty()) {
        const DriveInfo *drive = nullptr;
        const QList<DriveInfo> all = v.options.drives();
        for (const DriveInfo &d : all)
            if (d.role == FileRef::Cdrom && !drive)
                drive = &d;
        const QString abs = QFileInfo(cd).absoluteFilePath();
        if (drive)
            v.options.setDriveFile(*drive, abs, detectFormat(abs));
        else if (v.options.addCdrom(abs, v.cd, v.arch) < 0)
            QMessageBox::information(this, tr("RetroWorkstation"), tr("There is no free place for a CD drive."));
    }
    QList<FilesPage::Extra> extras = files->extras;
    for (auto &x : extras) {
        if (x.gb > 0) {
            disks << NewDisk{v.path(x.file), x.format, x.gb};
            continue;
        }
        if (!files->copyDisks->isChecked())
            continue;
        const QFileInfo from(x.file);
        const auto used = [&](const QString &name) {
            const QString to = v.path(name);
            return files->taken(name) || std::any_of(copies.begin(), copies.end(), [&](const Copy &c) { return c.to == to; });
        };
        QString name = from.fileName();
        for (int n = 2; used(name); ++n)
            name = QString("%1-%2.%3").arg(from.completeBaseName()).arg(n).arg(from.suffix());
        copies << Copy{x.file, v.path(name)};
        x.file = name;
    }
    if (!files->attach(&v.options, extras))
        QMessageBox::information(this, tr("RetroWorkstation"), tr("There is no free place left on this controller."));
    const QString img = emus.tool("qemu-img", emus.find(v.arch));
    const bool ok = runBusy(this, tr("Preparing the files..."), [&]() -> QString {
        for (const Copy &c : copies) {
            QDir().mkpath(QFileInfo(c.to).path());
            QFile f(c.from);
            if (!f.copy(c.to))
                return tr("Cannot copy %1: %2").arg(c.from, f.errorString());
            QFile::setPermissions(c.to, QFile::permissions(c.to) | QFile::WriteUser);
        }
        for (const Zeroed &b : blanks) {
            QDir().mkpath(QFileInfo(b.path).path());
            QFile f(b.path);
            if (!f.open(QIODevice::WriteOnly) || f.write(b.content) != b.content.size())
                return tr("Cannot write %1: %2").arg(b.path, f.errorString());
        }
        for (const NewDisk &d : disks)
            if (const QString e = createImage(img, d.path, d.format, diskBytes(d.gb)); !e.isEmpty())
                return e;
        return {};
    });
    QString error;
    if (!ok || !v.save(&error)) {
        if (!error.isEmpty())
            QMessageBox::warning(this, tr("RetroWorkstation"), error);
        QDir(v.dir).removeRecursively();        // made above, holds only our copies
        return;
    }
    vm = v;
    QWizard::accept();
}
