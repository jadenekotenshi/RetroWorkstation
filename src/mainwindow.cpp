// SPDX-License-Identifier: GPL-2.0-or-later
#include "mainwindow.h"
#include "editor.h"
#include "settingsdialog.h"
#include "ui.h"
#include "wizard.h"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QFontDatabase>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTextBrowser>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

static QString stateText(Runner::State s)
{
    switch (s) {
    case Runner::Starting: return QObject::tr("Starting");
    case Runner::Running: return QObject::tr("Running");
    case Runner::Paused: return QObject::tr("Paused");
    default: return QObject::tr("Off");
    }
}

MainWindow::MainWindow()
{
    setWindowTitle("RetroWorkstation");
    resize(980, 640);
    m_list = new QListWidget;
    m_list->setIconSize({36, 36});
    m_list->setSpacing(2);
    m_list->setContextMenuPolicy(Qt::ActionsContextMenu);
    m_title = new QLabel;
    QFont big = font();
    big.setPointSizeF(big.pointSizeF() * 1.5);
    big.setBold(true);
    m_title->setFont(big);
    m_title->setWordWrap(true);
    m_overview = new QTextBrowser;
    m_overview->setOpenExternalLinks(true);
    m_overview->setFrameShape(QFrame::NoFrame);
    m_notes = new QPlainTextEdit;
    m_log = new QPlainTextEdit;
    for (QPlainTextEdit *t : {m_notes, m_log}) {
        t->setReadOnly(true);
        t->setFrameShape(QFrame::NoFrame);
    }
    m_log->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_tabs = new QTabWidget;
    m_tabs->addTab(m_overview, tr("Overview"));
    m_tabs->addTab(m_notes, tr("Notes"));
    m_tabs->addTab(m_log, tr("Log"));
    auto *detail = new QWidget;
    auto *dv = new QVBoxLayout(detail);
    dv->addWidget(m_title);
    dv->addWidget(m_tabs, 1);

    auto *welcome = new QWidget;
    auto *wv = new QVBoxLayout(welcome);
    wv->addStretch();
    auto *hello = new QLabel(tr("<h2>No virtual machines yet</h2><p>Pick a workstation and its system, "
                                "and RetroWorkstation sets up lemu for it.</p>"));
    hello->setAlignment(Qt::AlignCenter);
    auto *make = new QPushButton(tr("New virtual machine..."));
    make->setDefault(true);
    auto *where = new QPushButton(tr("Tell RetroWorkstation where lemu is..."));
    wv->addWidget(hello);
    wv->addWidget(make, 0, Qt::AlignCenter);
    wv->addWidget(where, 0, Qt::AlignCenter);
    wv->addStretch();
    m_stack = new QStackedWidget;
    m_stack->addWidget(welcome);
    m_stack->addWidget(detail);
    auto *split = new QSplitter;
    split->addWidget(m_list);
    split->addWidget(m_stack);
    split->setStretchFactor(1, 1);
    split->setSizes({290, 690});
    setCentralWidget(split);

    auto *bar = addToolBar(tr("Tools"));
    bar->setMovable(false);
    bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    const auto act = [this](const QString &text, auto slot, const QKeySequence &key = {}) {
        auto *a = new QAction(text, this);
        a->setShortcut(key);
        connect(a, &QAction::triggered, this, slot);
        return a;
    };
    auto *fresh = act(tr("New..."), &MainWindow::newVm, QKeySequence::New);
    m_start = act(tr("Start"), &MainWindow::startVm, QKeySequence("Ctrl+R"));
    m_pause = act(tr("Pause"), [this] {
        Runner *r = runner(current()->dir);
        r->state() == Runner::Paused ? r->resume() : r->pause();
    });
    m_button = act(tr("Press power button"), [this] {
        runner(current()->dir)->powerButton();
        statusBar()->showMessage(tr("Many old systems ignore the power button: shut them down from inside first."), 8000);
    });
    m_reset = act(tr("Reset..."), [this] {
        if (QMessageBox::question(this, tr("Reset"), tr("Restart %1 at once? The guest gets no chance to save its disks.")
                                  .arg(current()->name)) == QMessageBox::Yes)
            runner(current()->dir)->reset();
    });
    m_off = act(tr("Turn off..."), &MainWindow::powerOff);
    m_edit = act(tr("Edit..."), &MainWindow::editVm, QKeySequence("Ctrl+E"));
    m_open = act(tr("Open its folder"), [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(current()->dir)); });
    m_trash = act(tr("Move to trash..."), &MainWindow::trashVm);
    m_media = new QMenu(tr("Discs"), this);
    m_mediaAction = m_media->menuAction();
    connect(m_media, &QMenu::aboutToShow, this, &MainWindow::fillMedia);

    bar->addAction(fresh);
    bar->addSeparator();
    bar->addAction(m_start);
    bar->addAction(m_pause);
    bar->addAction(m_off);
    bar->addSeparator();
    bar->addAction(m_mediaAction);
    if (auto *b = qobject_cast<QToolButton *>(bar->widgetForAction(m_mediaAction)))
        b->setPopupMode(QToolButton::InstantPopup);
    bar->addAction(m_edit);

    auto *file = menuBar()->addMenu(tr("File"));
    file->addAction(fresh);
    file->addSeparator();
    auto *prefs = act(tr("Settings..."), &MainWindow::openSettings, QKeySequence::Preferences);
    prefs->setMenuRole(QAction::PreferencesRole);
    file->addAction(prefs);
    auto *quit = act(tr("Quit"), &QWidget::close, QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);
    file->addAction(quit);
    auto *machine = menuBar()->addMenu(tr("Machine"));
    machine->addActions({m_start, m_pause, m_button, m_reset, m_off});
    machine->addSeparator();
    machine->addAction(m_mediaAction);
    machine->addSeparator();
    machine->addActions({m_edit, m_open, m_trash});
    m_list->addActions({m_start, m_pause, m_off, m_edit, m_open, m_trash});

    connect(make, &QPushButton::clicked, this, &MainWindow::newVm);
    connect(where, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(m_list, &QListWidget::currentItemChanged, this, &MainWindow::showCurrent);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] {
        if (m_start->isEnabled())
            startVm();
    });
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::showCurrent);
    statusBar();
    reload();
}

Vm *MainWindow::current()
{
    const auto *i = m_list->currentItem();
    for (Vm &v : m_vms)
        if (i && v.dir == i->data(Qt::UserRole).toString())
            return &v;
    return nullptr;
}

Runner *MainWindow::runner(const QString &dir)
{
    if (m_runners.contains(dir))
        return m_runners[dir];
    auto *r = new Runner(dir, this);
    m_runners[dir] = r;
    connect(r, &Runner::changed, this, [this, dir] {
        updateItem(dir);
        if (current() && current()->dir == dir)
            showCurrent();
    });
    connect(r, &Runner::failed, this, [this, dir](const QString &text) {
        QString name = dir;
        for (const Vm &v : m_vms)
            if (v.dir == dir)
                name = v.name;
        auto *box = new QMessageBox(QMessageBox::Warning, name, text, QMessageBox::Ok, this);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->open();
    });
    connect(r, &Runner::mediaLocked, this, [this, r](const Medium &m, const QString &file) {
        if (QMessageBox::question(this, tr("Drive in use"),
                                  tr("The guest has locked %1. Unmount or eject it in the guest first if you can.\n\n"
                                     "Take the disc out anyway?").arg(m.label)) != QMessageBox::Yes)
            return;
        file.isEmpty() ? r->eject(m, true) : r->insert(m, file, true);
    });
    r->attach();
    return r;
}

void MainWindow::reload(const QString &select)
{
    const QString keep = !select.isEmpty() ? select : current() ? current()->dir : QString();
    QStringList errors;
    m_vms = loadLibrary(Settings::library(), &errors);
    {
        const QSignalBlocker b(m_list);
        m_list->clear();
        for (const Vm &v : m_vms) {
            auto *i = new QListWidgetItem(archIcon(v.arch), v.name, m_list);
            i->setData(Qt::UserRole, v.dir);
            runner(v.dir);
            updateItem(v.dir);
            if (v.dir == keep)
                m_list->setCurrentItem(i);
        }
        if (!m_list->currentItem() && m_list->count())
            m_list->setCurrentRow(0);
    }
    showCurrent();
    if (!errors.isEmpty())
        statusBar()->showMessage(tr("Skipped: %1").arg(errors.join("; ")));
}

void MainWindow::select(const QString &dir)
{
    for (int i = 0; i < m_list->count(); ++i)
        if (m_list->item(i)->data(Qt::UserRole).toString() == dir)
            m_list->setCurrentRow(i);
}

void MainWindow::updateItem(const QString &dir)
{
    for (int i = 0; i < m_list->count(); ++i)
        for (const Vm &v : m_vms)
            if (v.dir == dir && m_list->item(i)->data(Qt::UserRole).toString() == dir)
                m_list->item(i)->setText(v.name + '\n' + stateText(m_runners.value(dir)->state()));
}

QString MainWindow::overview(const Vm &v, Runner::State s) const
{
    const QString bin = v.emulator.isEmpty() ? Settings::emulators().find(v.arch) : v.emulator;
    const auto l = Lemu::probe(bin);
    const auto row = [](const QString &k, const QString &val) {
        return val.isEmpty() ? QString() : "<tr><td style=\"padding-right:14px\"><b>" + k + "</b></td><td>" + val + "</td></tr>";
    };
    QString h = "<p>" + v.summary.toHtmlEscaped() + "</p>";
    if (!l)
        h += tr("<p style=\"color:#c0392b\"><b>No lemu for %1.</b> Add its folder in Settings.</p>").arg(archLabel(v.arch));
    else if (!l->isLemu)
        h += tr("<p style=\"color:#b9770e\">This would use ordinary QEMU, which lacks many of lemu's machines.</p>");
    if (l && !l->machine(v.machine()))
        h += tr("<p style=\"color:#c0392b\"><b>%1 has no machine called %2.</b></p>").arg(bin.toHtmlEscaped(), v.machine().toHtmlEscaped());
    QStringList gone;
    for (const FileRef &f : v.missing(l ? l->dataDirs : QStringList()))
        gone << "<li>" + roleName(f.role) + ": " + f.path.toHtmlEscaped() + "</li>";
    if (!gone.isEmpty())
        h += tr("<p style=\"color:#c0392b\"><b>Files still missing:</b></p><ul>%1</ul>"
                "<p>Put them in the VM's folder under these names, or choose others with Edit.</p>").arg(gone.join(QString()));
    const Machine *m = l ? l->machine(v.machine()) : nullptr;
    h += "<table cellspacing=\"4\">";
    h += row(tr("State"), stateText(s));
    h += row(tr("Machine"), (m && !m->description.isEmpty() ? m->description + " (" + v.machine() + ")" : v.machine()).toHtmlEscaped());
    h += row(tr("Architecture"), archLabel(v.arch));
    const QString mem = v.options.value("m");
    h += row(tr("Memory"), mem.isEmpty() ? tr("machine default") : mem.toHtmlEscaped() + (mem.back().isDigit() ? " MB" : ""));
    h += row(tr("CPUs"), v.options.value("smp").toHtmlEscaped());
    for (const DriveInfo &d : v.options.drives())
        if (d.role == FileRef::Disk || d.role == FileRef::Cdrom || d.role == FileRef::Floppy)
            h += row(roleName(d.role), (d.place.isEmpty() ? QString() : d.place.toHtmlEscaped() + ": ") +
                                           (d.file.isEmpty() ? tr("empty") : QFileInfo(d.file).fileName().toHtmlEscaped()));
    for (const NetInfo &n : v.options.nics()) {
        QStringList ports;
        for (const Props::Item &i : Props(v.options[n.backend].value).items) {
            Forward f;
            if (i.key == "hostfwd" && parseForward(i.value, &f))
                ports << tr("port %1 here to %2 in the guest").arg(f.hostPort, f.guestPort);
        }
        h += row(tr("Network"), (n.type == "user" ? tr("Private (NAT)") : n.type.toHtmlEscaped()) +
                                    (n.model.isEmpty() ? QString() : ", " + n.model.toHtmlEscaped()) +
                                    (ports.isEmpty() ? QString() : "<br>" + ports.join("<br>")));
    }
    h += row(tr("lemu"), bin.toHtmlEscaped());
    h += row(tr("Folder"), v.dir.toHtmlEscaped());
    if (!v.unixzoo.isEmpty())
        h += row("UNIX ZOO", "<a href=\"https://www.unixzoo.com/\">" + v.unixzoo.toHtmlEscaped() + "</a>");
    return h + "</table>";
}

void MainWindow::showCurrent()
{
    const Vm *v = current();
    const Runner::State s = v ? runner(v->dir)->state() : Runner::Stopped;
    const bool on = v && s != Runner::Stopped, ready = on && s != Runner::Starting;
    m_stack->setCurrentIndex(v ? 1 : 0);
    m_start->setEnabled(v && !on);
    m_edit->setEnabled(v && !on);
    m_trash->setEnabled(v && !on);
    m_open->setEnabled(v);
    for (QAction *a : {m_pause, m_button, m_reset, m_off, m_mediaAction})
        a->setEnabled(ready);
    m_pause->setText(s == Runner::Paused ? tr("Resume") : tr("Pause"));
    if (!v)
        return;
    m_title->setText(v->name);
    if (m_tabs->currentWidget() == m_overview)
        m_overview->setHtml(overview(*v, s));
    else if (m_tabs->currentWidget() == m_notes)
        m_notes->setPlainText(v->notes);
    else {
        QFile f(runner(v->dir)->logFile());
        m_log->setPlainText(f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : tr("Nothing yet."));
    }
}

void MainWindow::newVm()
{
    NewVmWizard w(this);
    if (w.exec() == QDialog::Accepted)
        reload(w.vm.dir);
}

void MainWindow::editVm()
{
    if (!m_edit->isEnabled())
        return;
    Editor e(*current(), this);
    if (e.exec() == QDialog::Accepted)
        reload();
}

void MainWindow::startVm()
{
    const Vm v = *current();
    const QString bin = v.emulator.isEmpty() ? Settings::emulators().find(v.arch) : v.emulator;
    QString error;
    const auto l = Lemu::probe(bin, &error);
    if (!l) {
        QMessageBox::warning(this, v.name, bin.isEmpty() ? tr("There is no lemu for %1 yet. Add its folder in Settings.")
                                                               .arg(archLabel(v.arch)) : error);
        return;
    }
    QStringList gone;
    for (const FileRef &f : v.missing(l->dataDirs))
        gone << roleName(f.role) + ": " + v.path(f.path);
    if (!gone.isEmpty()) {
        QMessageBox::warning(this, v.name, tr("These files are missing:\n\n%1").arg(gone.join('\n')));
        return;
    }
    if (!runner(v.dir)->start(v, bin, l->launchArgs, &error))
        QMessageBox::warning(this, v.name, error);
}

void MainWindow::powerOff()
{
    const Vm v = *current();
    QMessageBox box(QMessageBox::Warning, v.name,
                    tr("Turn %1 off at once?").arg(v.name), QMessageBox::Cancel, this);
    box.setInformativeText(tr("This is like pulling the plug: an old Unix that is still running may damage its disk. "
                              "Shut the guest down from inside first."));
    auto *yes = box.addButton(tr("Turn off"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == yes)
        runner(v.dir)->powerOff();
}

void MainWindow::trashVm()
{
    const Vm v = *current();
    if (QMessageBox::question(this, v.name, tr("Move %1 and everything in its folder to the trash?\n\n%2")
                              .arg(v.name, v.dir)) != QMessageBox::Yes)
        return;
    if (!QFile::moveToTrash(v.dir)) {
        QMessageBox::warning(this, v.name, tr("The folder could not be moved to the trash."));
        return;
    }
    delete m_runners.take(v.dir);
    reload();
}

void MainWindow::fillMedia()
{
    m_media->clear();
    const Vm *v = current();
    if (!v)
        return;
    m_media->addAction(tr("Asking lemu..."))->setEnabled(false);
    Runner *r = runner(v->dir);
    r->media([this, r](const QList<Medium> &l) {
        m_media->clear();
        for (const Medium &m : l) {
            auto *sub = m_media->addMenu(m.label + ": " + (m.file.isEmpty() ? tr("empty") : QFileInfo(m.file).fileName()));
            sub->addAction(tr("Insert..."), this, [this, r, m] {
                const QString f = pickFile(this, m.label.contains("floppy") || m.label.startsWith("fd") ? FileRef::Floppy : FileRef::Cdrom);
                if (!f.isEmpty())
                    r->insert(m, f);
            });
            sub->addAction(tr("Eject"), this, [r, m] { r->eject(m); })->setEnabled(!m.file.isEmpty());
        }
        if (l.isEmpty())
            m_media->addAction(tr("No CD or floppy drives"))->setEnabled(false);
        m_media->addSeparator();
        m_media->addAction(tr("Discs changed here go back at the next start"))->setEnabled(false);
    });
}

void MainWindow::openSettings()
{
    SettingsDialog d(this);
    if (d.exec() == QDialog::Accepted)
        reload();
}
