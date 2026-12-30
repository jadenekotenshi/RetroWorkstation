// SPDX-License-Identifier: GPL-2.0-or-later
#include "guestwindow.h"
#include "screen.h"
#include "ui.h"
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QTimer>

ScreenPanel::ScreenPanel(const QString &moveText, QWidget *parent) : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    row = new QHBoxLayout;
    row->setContentsMargins(6, 4, 6, 0);
    m_hint = new QLabel;
    m_hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    row->addWidget(m_hint, 1);
    view = new ScreenView;
    auto *console = new QPushButton(tr("Console"));
    auto *menu = new QMenu(console);
    for (int n = 1; n <= 6; ++n)
        connect(menu->addAction(n == 1 ? tr("1: Screen") : tr("Console %1").arg(n)), &QAction::triggered, this,
                [this, n] { view->showConsole(n); view->setFocus(); });
    console->setMenu(menu);
    console->setToolTip(tr("lemu's text consoles: serial ports and its monitor, as many as the machine has"));
    row->addWidget(console);
    move = new QPushButton(moveText);
    row->addWidget(move);
    fit = new QPushButton;
    fit->setFocusPolicy(Qt::TabFocus);
    row->addWidget(fit);
    connect(fit, &QPushButton::clicked, this, [this] {
        if (window()->isMaximized()) {
            window()->showNormal();
            QTimer::singleShot(0, this, &ScreenPanel::fitWindow);
        } else
            fitWindow();
    });
    full = new QPushButton(tr("Full screen"));
    full->setCheckable(true);
    row->addWidget(full);
    v->addLayout(row);
    v->addWidget(view, 1);
    connect(view, &ScreenView::capturedChanged, this, &ScreenPanel::hint);
    connect(view, &ScreenView::resized, this, &ScreenPanel::showSize);
    view->installEventFilter(this);
    showSize();
}

void ScreenPanel::showSize()
{
    const QSize s = view->image().size();
    fit->setText(s.isEmpty() ? tr("Fit window") : tr("Fit to %1 x %2").arg(s.width()).arg(s.height()));
    fit->setToolTip(tr("Make the window as large as the guest's screen"));
    // the buttons may need more width than a small screen
    const QSize least = window()->minimumSize() - (window()->size() - view->size());
    fit->setEnabled(!s.isEmpty() && view->size() != s.expandedTo(least));
}

bool ScreenPanel::eventFilter(QObject *o, QEvent *e)
{
    if (o == view && e->type() == QEvent::Resize)
        showSize();
    return QWidget::eventFilter(o, e);
}

void ScreenPanel::fitWindow()
{
    QWidget *w = window();
    const QSize guest = view->image().size();
    if (guest.isEmpty() || w->isFullScreen())
        return;
    const QRect room = w->screen()->availableGeometry();
    const QSize frame = w->frameGeometry().size() - w->size(), around = w->size() - view->size();
    QSize size = guest;
    if (const QSize most = room.size() - frame - around; guest.width() > most.width() || guest.height() > most.height()) {
        size = guest.scaled(most, Qt::KeepAspectRatio);
        say(tr("The desktop has room for %1% of the guest's size").arg(100 * size.width() / guest.width()));
    }
    w->resize(size + around);
    const QRect now = w->frameGeometry();
    if (!room.contains(now))                    // keep it on the desktop
        w->move(qMax(room.left(), qMin(now.x(), room.right() - now.width() + 1)),
                qMax(room.top(), qMin(now.y(), room.bottom() - now.height() + 1)));
}

void ScreenPanel::hint()
{
#ifdef Q_OS_MACOS
    const QString keys = tr("Control and Option");
#else
    const QString keys = tr("Ctrl and Alt");
#endif
    m_hint->setText(view->captured() ? tr("Press %1 together to get keyboard and mouse back").arg(keys)
                    : !m_said.isEmpty() ? m_said
                    : view->pointerHidden() ? tr("This card's pointer cannot be shown here. Edit > General has lemu's own window")
                    : view->absolute() ? tr("Click to type in the guest") : tr("Click to use the guest's keyboard and mouse"));
}

void ScreenPanel::say(const QString &text)
{
    m_said = text;
    hint();
    QTimer::singleShot(10000, this, [this, text] {
        if (m_said == text) {
            m_said.clear();
            hint();
        }
    });
}

GuestWindow::GuestWindow(const Vm &v, Runner *r, QWidget *parent) : QWidget(parent, Qt::Window), vm(v), m_runner(r)
{
    setWindowTitle(v.name);
    setWindowIcon(archIcon(v.arch));
    auto *top = new QVBoxLayout(this);
    top->setContentsMargins(0, 0, 0, 0);
    top->setSpacing(0);
    m_controls = new QWidget;
    m_row = new QHBoxLayout(m_controls);
    m_row->setContentsMargins(6, 4, 6, 0);
    const auto button = [&](const QString &text, void (GuestWindow::*signal)()) {
        auto *b = new QPushButton(text);
        b->setFocusPolicy(Qt::TabFocus);
        connect(b, &QPushButton::clicked, this, signal);
        m_row->addWidget(b);
        return b;
    };
    m_pause = button(tr("Pause"), &GuestWindow::pause);
    m_reset = button(tr("Reset..."), &GuestWindow::reset);
    m_off = button(tr("Turn off..."), &GuestWindow::powerOff);
    m_bar = new GuestBar;
    m_row->addWidget(m_bar, 1);
    top->addWidget(m_controls);
    panel = new ScreenPanel(tr("Back to main window"));
    top->addWidget(panel, 1);
    connect(m_bar, &GuestBar::screenshot, this, &GuestWindow::screenshot);
    connect(m_bar, &GuestBar::aboutToAsk, panel->view, &ScreenView::release);
    connect(panel->move, &QPushButton::clicked, this, &GuestWindow::dock);
    connect(panel->full, &QPushButton::toggled, this, &GuestWindow::setFull);
    connect(panel->view, &ScreenView::resized, this, &GuestWindow::fit);
    resize(900, 720);
    update();
}

void GuestWindow::update()
{
    if (!m_runner)
        return;
    const Runner::State s = m_runner->state();
    const bool ready = s == Runner::Running || s == Runner::Paused;
    for (QPushButton *b : {m_pause, m_reset, m_off})
        b->setEnabled(ready);
    m_pause->setText(s == Runner::Paused ? tr("Resume") : tr("Pause"));
    m_bar->show(vm, ready ? m_runner : nullptr);
    panel->view->open(m_runner->screenSocket());
    panel->hint();
}

// Once, to the guest's own size or as much of it as the desktop has room for.
void GuestWindow::fit()
{
    if (m_fitted || isMaximized() || isFullScreen() || !isVisible() || panel->view->image().isNull())
        return;
    m_fitted = true;
    panel->fitWindow();
}

void GuestWindow::setFull(bool on)
{
    // one row in place of two, to leave the guest more room
    on ? panel->row->insertWidget(1, m_bar) : m_row->addWidget(m_bar, 1);
    m_controls->setVisible(!on);
    panel->move->setVisible(!on);
    panel->fit->setVisible(!on);
    panel->full->setText(on ? tr("Leave full screen") : tr("Full screen"));
    panel->view->setEnlarge(on);
    on ? showFullScreen() : showNormal();
    if (on)
        panel->view->setFocus();
}

void GuestWindow::dismiss()
{
    m_dismissed = true;
    panel->view->release();
    close();
    deleteLater();
}

void GuestWindow::closeEvent(QCloseEvent *e)
{
    e->accept();
    if (!m_dismissed)
        emit dock();
}
