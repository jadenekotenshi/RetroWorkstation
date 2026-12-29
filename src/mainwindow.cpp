// SPDX-License-Identifier: GPL-2.0-or-later
#include "mainwindow.h"
#include "editor.h"
#include "guestbar.h"
#include "importdialog.h"
#include "screen.h"
#include "settingsdialog.h"
#include "ui.h"
#include "wizard.h"
#ifndef Q_OS_WIN
#include <unistd.h>
#endif
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDateTime>
#include <QDir>
#include <QFontDatabase>
#include <QLabel>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QPointer>
#include <QRegularExpression>
#include <QScreen>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTextBrowser>
#include <QToolBar>
#include <QTimer>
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
    m_tabs->tabBar()->setFocusPolicy(Qt::TabFocus);
    // Added and removed by showScreen: Qt's Mac style crashes on a hidden tab.
    m_screenPage = new QWidget(this);
    m_screenPage->hide();
    auto *sv = new QVBoxLayout(m_screenPage);
    sv->setContentsMargins(0, 0, 0, 0);
    auto *sh = m_screenRow = new QHBoxLayout;
    sh->setContentsMargins(6, 4, 6, 0);
    m_hint = new QLabel;
    m_hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    sh->addWidget(m_hint, 1);
    auto *console = new QPushButton(tr("Console"));
    auto *cm = new QMenu(console);
    for (int n = 1; n <= 6; ++n)
        connect(cm->addAction(n == 1 ? tr("1: Screen") : tr("Console %1").arg(n)), &QAction::triggered, this,
                [this, n] { m_screen->showConsole(n); m_screen->setFocus(); });
    console->setMenu(cm);
    console->setToolTip(tr("lemu's text consoles: serial ports and its monitor, as many as the machine has"));
    sh->addWidget(console);
    m_full = new QPushButton(tr("Full screen"));
    m_full->setCheckable(true);
    sh->addWidget(m_full);
    sv->addLayout(sh);
    m_screen = new ScreenView;
    sv->addWidget(m_screen, 1);
    connect(m_full, &QPushButton::toggled, this, &MainWindow::setFull);
    connect(m_screen, &ScreenView::capturedChanged, this, &MainWindow::screenHint);
    connect(m_screen, &ScreenView::resized, this, &MainWindow::fitScreen);
    m_tabs->addTab(m_overview, tr("Overview"));
    m_tabs->addTab(m_notes, tr("Notes"));
    m_tabs->addTab(m_log, tr("Log"));
    auto *detail = new QWidget;
    auto *dv = m_detail = new QVBoxLayout(detail);
    dv->addWidget(m_title);
    m_guest = new GuestBar;
    dv->addWidget(m_guest);
    connect(m_guest, &GuestBar::screenshot, this, &MainWindow::takePicture);
    connect(m_guest, &GuestBar::aboutToAsk, m_screen, &ScreenView::release);
    dv->addWidget(m_tabs, 1);

    auto *welcome = new QWidget;
    auto *wv = new QVBoxLayout(welcome);
    wv->addStretch();
    auto *hello = new QLabel(tr("<h2>No virtual machines yet</h2><p>Pick a workstation and its system, "
                                "and RetroWorkstation sets up the emulator for it.</p>"));
    hello->setAlignment(Qt::AlignCenter);
    auto *make = new QPushButton(tr("New virtual machine..."));
    make->setDefault(true);
    auto *where = new QPushButton(tr("Tell RetroWorkstation where lemu is..."));
    wv->addWidget(hello);
    wv->addWidget(make, 0, Qt::AlignCenter);
    auto *import = new QPushButton(tr("Import run scripts..."));
    connect(import, &QPushButton::clicked, this, &MainWindow::importScripts);
    wv->addWidget(import, 0, Qt::AlignCenter);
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

    auto *bar = m_bar = addToolBar(tr("Tools"));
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
    m_shot = act(tr("Screenshot"), &MainWindow::takePicture, QKeySequence("Ctrl+Shift+S"));
    auto *keys = new QMenu(tr("Send keys"), this);
    m_keysAction = keys->menuAction();
    connect(keys, &QMenu::aboutToShow, this, [this, keys] {
        m_screen->release();
        m_guest->fillKeys(keys);
    });

    bar->addAction(fresh);
    bar->addSeparator();
    bar->addAction(m_start);
    bar->addAction(m_pause);
    bar->addAction(m_off);
    bar->addSeparator();
    bar->addAction(m_edit);

    auto *file = menuBar()->addMenu(tr("File"));
    file->addAction(fresh);
    file->addAction(act(tr("Import run scripts..."), &MainWindow::importScripts, QKeySequence("Ctrl+I")));
    file->addSeparator();
    auto *prefs = act(tr("Settings..."), &MainWindow::openSettings, QKeySequence::Preferences);
    prefs->setMenuRole(QAction::PreferencesRole);
    file->addAction(prefs);
    auto *quit = act(tr("Quit"), &QWidget::close, QKeySequence::Quit);
    quit->setMenuRole(QAction::QuitRole);
    file->addAction(quit);
    auto *about = new QAction(tr("About RetroWorkstation"), this);
    about->setMenuRole(QAction::AboutRole);
    connect(about, &QAction::triggered, this, [this] {
        QMessageBox::about(this, tr("About RetroWorkstation"),
                           tr("<b>RetroWorkstation %1</b><p>Runs vintage workstations in lemu, IRIS, es40 and Previous.</p>"
                              "<p><a href=\"https://github.com/jadenekotenshi/RetroWorkstation\">github.com/jadenekotenshi/RetroWorkstation</a></p>"
                              "<p>Free software under the GNU GPL, version 2 or later. Uses Qt %2.</p>")
                               .arg(RW_VERSION, qVersion()));
    });
    file->addAction(about);
    auto *machine = menuBar()->addMenu(tr("Machine"));
    machine->addActions({m_start, m_pause, m_button, m_reset, m_off});
    machine->addSeparator();
    machine->addActions({m_mediaAction, m_keysAction, m_shot});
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
    m_saved = new QLabel;
    statusBar()->addWidget(m_saved, 1);
    connect(m_saved, &QLabel::linkActivated, this, [](const QString &folder) { QDesktopServices::openUrl(QUrl(folder)); });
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
    const bool other = !v.engine.isEmpty();
    const QString bin = Engine::program(v, Settings::emulators());
    const auto l = other ? QSharedPointer<Lemu>() : Lemu::probe(bin);
    const auto row = [](const QString &k, const QString &val) {
        return val.isEmpty() ? QString() : "<tr><td style=\"padding-right:14px\"><b>" + k + "</b></td><td>" + val + "</td></tr>";
    };
    QString h = "<p>" + v.summary.toHtmlEscaped() + "</p>";
    if (other && !QFileInfo(bin).isExecutable())
        h += tr("<p style=\"color:#c0392b\"><b>%1 is not here.</b> Get it from <a href=\"%2\">%2</a> and add its folder in "
                "Settings, or choose another emulator with Edit.</p>").arg(Engine::label(v.engine), Engine::home(v.engine));
    else if (other && !Engine::toConvert(v).isEmpty())
        h += tr("<p>%1 cannot read some of its disks as they are. RetroWorkstation offers to copy them at the start.</p>")
                 .arg(Engine::label(v.engine));
    else if (!l && !other)
        h += tr("<p style=\"color:#c0392b\"><b>No lemu for %1.</b> Add its folder in Settings.</p>").arg(archLabel(v.arch));
    else if (l && !l->isLemu)
        h += tr("<p style=\"color:#b9770e\">This would use ordinary QEMU, which lacks many of lemu's machines.</p>");
    if (l && !l->machine(v.machine()))
        h += tr("<p style=\"color:#c0392b\"><b>%1 has no machine called %2.</b></p>").arg(bin.toHtmlEscaped(), v.machine().toHtmlEscaped());
    QStringList gone;
    for (const FileRef &f : v.missing(l ? l->dataDirs : QStringList()))
        gone << "<li>" + roleName(f.role) + ": " + f.path.toHtmlEscaped() + "</li>";
    if (!gone.isEmpty())
        h += tr("<p style=\"color:#c0392b\"><b>Files still missing:</b></p><ul>%1</ul>"
                "<p>Put them in the VM's folder under these names, or choose others with Edit.</p>").arg(gone.join(QString()));
    const QString engineMachine = Engine::machineName(v);
    const Machine *m = l ? l->machine(v.machine()) : nullptr;
    h += "<table cellspacing=\"4\">";
    h += row(tr("State"), stateText(s));
    h += row(tr("Machine"), (other ? engineMachine : m && !m->description.isEmpty() ? m->description + " (" + v.machine() + ")" : v.machine()).toHtmlEscaped());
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
    h += row(tr("Emulator"), (Engine::label(v.engine) + ": " + bin).toHtmlEscaped());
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
    m_edit->setEnabled(v);
    m_edit->setText(on ? tr("View settings...") : tr("Edit..."));
    m_trash->setEnabled(v && !on);
    m_open->setEnabled(v);
    for (QAction *a : {m_pause, m_button, m_reset, m_off, m_mediaAction, m_shot, m_keysAction})
        a->setEnabled(ready);
    Runner *r = v ? runner(v->dir) : nullptr;
    if (ready && !r->full()) {                  // what the others can be asked to do
        m_pause->setEnabled(false);
        m_button->setEnabled(false);
        m_reset->setEnabled(r->controlled());
        m_keysAction->setEnabled(r->controlled());
        m_shot->setEnabled(false);
    }
    m_pause->setText(s == Runner::Paused ? tr("Resume") : tr("Pause"));
    m_guest->show(v ? *v : Vm(), ready ? r : nullptr);
    if (!v)
        return;
    m_title->setText(v->name);
    showScreen();
    if (m_tabs->currentWidget() == m_screenPage)
        return;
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

void MainWindow::importScripts()
{
    ImportDialog d(this);
    d.exec();
    if (!d.made.isEmpty())
        reload(d.made.first());
}

void MainWindow::editVm()
{
    if (!m_edit->isEnabled())
        return;
    if (runner(current()->dir)->state() != Runner::Stopped) {
        viewVm();
        return;
    }
    for (Editor *old : findChildren<Editor *>())
        if (old->vm.dir == current()->dir)
            old->close();                       // from when it ran
    Editor e(*current(), this);
    if (e.exec() == QDialog::Accepted)
        reload();
}

// Beside the guest, which can be used meanwhile.
void MainWindow::viewVm()
{
    m_screen->release();
    Vm v = *current();
    for (Editor *old : findChildren<Editor *>())
        if (old->vm.dir == v.dir && old->isVisible()) {
            old->raise();
            old->activateWindow();
            return;
        }
    Runner *r = runner(v.dir);
    if (const OptionList o = r->startedOptions(); !o.isEmpty())
        v.options = o;
    auto *e = new Editor(v, this, Editor::View);
    e->setAttribute(Qt::WA_DeleteOnClose);
    QStringList command;
    for (const QString &a : r->startedCommand())
        command << shellQuote(a);
    e->showCommand(command.join(' '));
    const auto discs = [r, e = QPointer<Editor>(e)] {
        if (r->state() == Runner::Stopped || !r->controlled()) {
            e->showDiscs({});
            return;
        }
        r->media([e](const QList<Medium> &l) {
            QStringList in;
            for (const Medium &m : l)
                in << m.label + ": " + (m.file.isEmpty() ? tr("empty") : m.file);
            if (e)
                e->showDiscs(in.isEmpty() ? QString() : tr("In the CD and floppy drives now:") + '\n' + in.join('\n'));
        });
    };
    connect(r, &Runner::changed, e, discs);
    discs();
    e->show();
}

void MainWindow::startVm()
{
    Vm v = *current();
    const Emulators emus = Settings::emulators();
    const QString bin = Engine::program(v, emus);
    QString error;
    const bool other = !v.engine.isEmpty();
    if (other && !QFileInfo(bin).isExecutable()) {
        QMessageBox::warning(this, v.name, tr("%1 is not here yet. Add its folder in Settings, or choose another emulator "
                                              "for this VM with Edit.").arg(Engine::label(v.engine)));
        return;
    }
    const auto l = other ? QSharedPointer<Lemu>() : Lemu::probe(bin, &error);
    if (!l && !other) {
        QMessageBox::warning(this, v.name, bin.isEmpty() ? tr("There is no lemu for %1 yet. Add its folder in Settings.")
                                                               .arg(archLabel(v.arch)) : error);
        return;
    }
    QStringList gone, discs;
    for (const FileRef &f : v.missing(l ? l->dataDirs : QStringList()))
        (f.role == FileRef::Cdrom || f.role == FileRef::Floppy ? discs : gone) << roleName(f.role) + ": " + v.path(f.path);
    if (gone.isEmpty() && !discs.isEmpty()) {   // eg on a disk that is not plugged in
        if (QMessageBox::question(this, v.name, tr("These are missing:\n\n%1\n\nStart with those drives empty this time?")
                                                    .arg(discs.join('\n'))) != QMessageBox::Yes)
            return;
        for (const DriveInfo &d : v.options.drives())
            if ((d.role == FileRef::Cdrom || d.role == FileRef::Floppy) && !d.file.isEmpty() && !QFileInfo::exists(v.path(d.file)))
                v.options.setDriveFile(d, {}, {});
    }
    if (!gone.isEmpty()) {
        QMessageBox::warning(this, v.name, tr("These files are missing:\n\n%1").arg(gone.join('\n')));
        return;
    }
#ifdef Q_OS_MACOS
    // macOS lets only root bridge; lemu has a helper for that, installed once
    Vm nat = v;
    if (const QString helper = "/usr/local/bin/lemu-vmnet"; l && nat.useNat() && geteuid() != 0 && !QFileInfo::exists(helper)) {
        QMessageBox box(QMessageBox::Question, v.name, tr("Start %1 with a private network this time?").arg(v.name),
                        QMessageBox::Cancel, this);
        QString have = QFileInfo(bin).absolutePath() + "/lemu-vmnet";
        box.setInformativeText(tr("It is set to join your own network, which needs lemu's helper. To install that once, run this in "
                                  "Terminal:\n\nsudo install -o root -g admin -m 4750 \"%1\" %2\n\nWith a private network the "
                                  "guest can reach out, but other computers cannot reach it.")
                                   .arg(QFileInfo::exists(have) ? have : "lemu-vmnet", helper));
        box.setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto *yes = box.addButton(tr("Use a private network"), QMessageBox::AcceptRole);
        box.exec();
        if (box.clickedButton() != yes)
            return;
        v = nat;
    }
#endif
    if (!Engine::toConvert(v).isEmpty()) {
        Vm changed = *current();                // without the drives emptied above for this time only
        if (!convertDisks(this, changed, emus))
            return;
        if (!changed.save(&error)) {
            QMessageBox::warning(this, v.name, error);
            return;
        }
        reload(changed.dir);
        startVm();
        return;
    }
    Launch launch;
    launch.vgaBios = emus.vgaBios();
    launch.screen = v.inApp(Settings::screenInApp());
    if (launch.screen)
        v.display.clear();
    launch.options = v.options;
    if (!Engine::prepare(v, bin, &launch, &error)) {
        QMessageBox::warning(this, v.name, error);
        return;
    }
    if (l)
        launch.args << l->launchArgs;
    m_fit = launch.screen;
    if (!runner(v.dir)->start(launch, &error))
        QMessageBox::warning(this, v.name, error);
    else if (launch.screen && m_tabs->indexOf(m_screenPage) >= 0)
        m_tabs->setCurrentWidget(m_screenPage);
}

// The Screen tab is there while the VM shown has a screen for it.
void MainWindow::showScreen()
{
    const Vm *v = current();
    const QString socket = v ? runner(v->dir)->screenSocket() : QString();
    const bool on = !socket.isEmpty(), was = m_tabs->indexOf(m_screenPage) >= 0;
    if (!on && m_full->isChecked())
        m_full->setChecked(false);
    m_screen->open(socket);
    screenHint();
    if (on == was)
        return;
    const QSignalBlocker b(m_tabs);             // we are inside showCurrent
    if (on) {
        m_tabs->insertTab(0, m_screenPage, tr("Screen"));
        m_tabs->setCurrentIndex(0);
    } else {
        m_tabs->removeTab(0);
        m_screenPage->hide();
    }
}

void MainWindow::screenHint()
{
#ifdef Q_OS_MACOS
    const QString keys = tr("Control and Option");
#else
    const QString keys = tr("Ctrl and Alt");
#endif
    m_hint->setText(m_screen->captured() ? tr("Press %1 together to get keyboard and mouse back").arg(keys)
                    : m_screen->pointerHidden() ? tr("This card's pointer cannot be shown here. Edit > General has lemu's own window")
                    : m_screen->absolute() ? tr("Click to type in the guest") : tr("Click to use the guest's keyboard and mouse"));
}

void MainWindow::fitScreen()
{
    if (!m_fit || isMaximized() || isFullScreen() || !m_screen->isVisible())
        return;
    m_fit = false;
    const QSize more = (m_screen->image().size() - m_screen->size()).expandedTo({0, 0});
    const QRect room = screen()->availableGeometry();
    const QSize frame = frameGeometry().size() - size();
    resize((size() + more).boundedTo(room.size() - frame));
    if (!room.contains(frameGeometry()))        // keep it on the desktop
        move(qMax(room.left(), qMin(x(), room.right() - frameGeometry().width() + 1)),
             qMax(room.top(), qMin(y(), room.bottom() - frameGeometry().height() + 1)));
}

void MainWindow::setFull(bool on)
{
    for (QWidget *w : std::initializer_list<QWidget *>{m_list, m_bar, m_title, m_tabs->tabBar(), statusBar()})
        w->setVisible(!on);
    // its row goes next to the screen's own controls, to leave the guest more room
    on ? m_screenRow->insertWidget(1, m_guest) : m_detail->insertWidget(1, m_guest);
    m_full->setText(on ? tr("Leave full screen") : tr("Full screen"));
    m_screen->setEnlarge(on);
    on ? showFullScreen() : showNormal();
    if (on)
        m_screen->setFocus();
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    QStringList on;
    for (const Vm &v : m_vms)
        if (!runner(v.dir)->screenSocket().isEmpty())
            on << v.name;
    if (!on.isEmpty()) {
        QMessageBox box(QMessageBox::Question, tr("Quit"), tr("These keep running without a window:\n\n%1").arg(on.join('\n')),
                        QMessageBox::Cancel, this);
        box.setInformativeText(tr("Their screens come back when you open RetroWorkstation again. To turn one off, shut it down "
                                  "from inside first."));
        auto *yes = box.addButton(tr("Quit"), QMessageBox::AcceptRole);
        box.setDefaultButton(yes);
        box.exec();
        if (box.clickedButton() != yes) {
            e->ignore();
            return;
        }
    }
    e->accept();
}

void MainWindow::powerOff()
{
    const Vm v = *current();
    QMessageBox box(QMessageBox::Warning, v.name,
                    tr("Turn %1 off at once?").arg(v.name), QMessageBox::Cancel, this);
    box.setInformativeText(tr("This is like pulling the plug: an old Unix that is still running may damage its disk. "
                              "Shut the guest down from inside first."));
    const bool previous = v.engine == "previous";
    if (previous)
        box.setInformativeText(box.informativeText() + "\n\n" + tr("Previous will ask once more in its own window."));
    auto *yes = box.addButton(tr("Turn off"), QMessageBox::DestructiveRole);
    // only when asking nicely did not help
    QPushButton *force = nullptr;
    if (runner(v.dir)->askedOff()) {
        force = box.addButton(tr("Force it"), QMessageBox::DestructiveRole);
        box.setInformativeText(box.informativeText() + "\n\n" + tr("It was asked to end already. Forcing it can lose what the guest wrote last."));
    }
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() == yes) {
        runner(v.dir)->powerOff();
        if (previous)
            statusBar()->showMessage(tr("Answer the question in Previous's window."), 10000);
    } else if (force && box.clickedButton() == force)
        runner(v.dir)->powerOff(true);
}

void MainWindow::trashVm()
{
    const Vm v = *current();
    if (QMessageBox::question(this, v.name, tr("Move %1 and everything in its folder to the trash?\n\n%2\n\nFiles it uses from other folders stay.")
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
    Runner *r = runner(v->dir);
    if (!r->controlled()) {
        m_media->addAction(v->engine == "previous" ? tr("Press F12 in Previous's window to change discs")
                                                   : tr("Press Ctrl+F12 in IRIS's window to change discs"))->setEnabled(false);
        return;
    }
    m_media->addAction(tr("Asking..."))->setEnabled(false);
    r->media([this, r](const QList<Medium> &l) {
        m_media->clear();
        for (const Medium &m : l) {
            auto *sub = m_media->addMenu(m.label + ": " + (m.file.isEmpty() ? tr("empty") : QFileInfo(m.file).fileName()));
            sub->addAction(tr("Insert..."), this, [this, r, m] {
                const QString f = pickFile(this, isFloppy(m) ? FileRef::Floppy : FileRef::Cdrom);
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

void MainWindow::takePicture()
{
    const Vm *v = current();
    if (!v || !m_shot->isEnabled())
        return;
    if (m_tabs->currentWidget() == m_screenPage && !m_screen->image().isNull())
        savePicture(v->name, m_screen->image());        // what is shown, a console too
    else
        runner(v->dir)->picture([this, self = QPointer<MainWindow>(this), name = v->name](const QString &file) {
            if (self)
                savePicture(name, QImage(file));
        });
}

void MainWindow::savePicture(const QString &name, const QImage &image)
{
    const QString folder = Settings::pictures();
    QString file = name;
    file.replace(QRegularExpression("[/\\\\:]"), "-");
    file += QDateTime::currentDateTime().toString(" yyyy-MM-dd 'at' HH.mm.ss");
    QString path = folder + '/' + file + ".png";
    for (int n = 2; QFileInfo::exists(path); ++n)
        path = folder + '/' + file + QString(" (%1).png").arg(n);
    if (image.isNull() || !QDir().mkpath(folder) || !image.save(path)) {
        QMessageBox::warning(this, tr("Screenshot"), image.isNull() ? tr("The guest has no screen to take a picture of.")
                                                                    : tr("Cannot write %1").arg(path));
        return;
    }
    statusBar()->clearMessage();
    m_saved->setText(tr("Saved %1. <a href=\"%2\">Open the folder</a>")
                         .arg(QFileInfo(path).fileName().toHtmlEscaped(), QUrl::fromLocalFile(folder).toString(QUrl::FullyEncoded)));
    const QString now = m_saved->text();
    QTimer::singleShot(20000, this, [this, now] {
        if (m_saved->text() == now)
            m_saved->clear();
    });
}

void MainWindow::openSettings()
{
    SettingsDialog d(this);
    if (d.exec() == QDialog::Accepted)
        reload();
}
