// SPDX-License-Identifier: GPL-2.0-or-later
#include "guestbar.h"
#include "combos.h"
#include "ui.h"
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLocale>
#include <QMenu>
#include <QPainter>
#include <QPushButton>
#include <QSettings>

// ---- network

TrafficLight::TrafficLight(QWidget *parent) : QWidget(parent)
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_timer.setInterval(80);
    connect(&m_timer, &QTimer::timeout, this, &TrafficLight::look);
}

QSize TrafficLight::sizeHint() const
{
    const QFontMetrics f = fontMetrics();
    return {f.horizontalAdvance(tr("Network")) + 2 * f.height() + 10, f.height() + 6};
}

void TrafficLight::watch(Runner *r)
{
    const Traffic *t = r ? r->traffic() : nullptr;
    setVisible(t);
    if (m_runner != r) {
        m_runner = r;
        m_seen[0] = t ? t->in.packets.load() : 0;
        m_seen[1] = t ? t->out.packets.load() : 0;
        m_lit[0] = m_lit[1] = 0;
        m_told = ~quint64(0);
    }
    t ? m_timer.start() : m_timer.stop();
    if (t)
        look();
}

void TrafficLight::look()
{
    const Traffic *t = m_runner ? m_runner->traffic() : nullptr;
    if (!t || !isVisible())
        return;
    const quint64 now[2] = {t->in.packets, t->out.packets};
    bool change = false;
    for (int i = 0; i < 2; ++i) {
        const bool was = m_lit[i] > 0;
        if (now[i] != m_seen[i])
            m_lit[i] = 2;                       // long enough to see
        else if (m_lit[i])
            --m_lit[i];
        m_seen[i] = now[i];
        change |= was != (m_lit[i] > 0);
    }
    if (change)
        update();
    if (const quint64 all = t->in.bytes + t->out.bytes; all != m_told) {
        m_told = all;
        const QLocale l;
        const QString s = tr("Network, since RetroWorkstation has been watching\nReceived: %1\nSent: %2")
                              .arg(l.formattedDataSize(qint64(t->in.bytes)), l.formattedDataSize(qint64(t->out.bytes)));
        setToolTip(s);
        setAccessibleName(s);
    }
}

void TrafficLight::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double h = fontMetrics().height(), w = fontMetrics().horizontalAdvance(tr("Network"));
    p.setPen(palette().color(QPalette::WindowText));
    p.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, tr("Network"));
    p.setPen(Qt::NoPen);
    for (int i = 0; i < 2; ++i) {
        QColor off = palette().color(QPalette::WindowText);
        off.setAlphaF(0.22f);
        p.setBrush(m_lit[i] ? (i ? QColor(0xf0, 0x90, 0x10) : QColor(0x20, 0xb0, 0x40)) : off);
        const QPointF c(w + 8 + h * (i + 0.5), height() / 2.0);
        const double r = h * 0.34, d = i ? -r : r;      // in points down, out points up
        p.drawPolygon(QPolygonF{c + QPointF(-r, -d * 0.8), c + QPointF(r, -d * 0.8), c + QPointF(0, d)});
    }
}

// ---- the row

GuestBar::GuestBar(QWidget *parent) : QWidget(parent)
{
    m_rows = new QBoxLayout(QBoxLayout::LeftToRight, this);
    m_rows->setContentsMargins(0, 0, 0, 0);
    m_drives = new QHBoxLayout;
    auto *tools = new QHBoxLayout;
    m_rows->addLayout(m_drives);
    m_rows->addLayout(tools, 1);
    m_rows->setAlignment(m_drives, Qt::AlignLeft);
    const auto button = [tools](const QString &text) {
        auto *b = new QPushButton(text);
        b->setFocusPolicy(Qt::TabFocus);
        tools->addWidget(b);
        return b;
    };
    m_shot = button(tr("Screenshot"));
    auto *shot = new QMenu(m_shot);
    m_shot->setMenu(shot);
    shot->addAction(tr("Save to a file"), this, [this] { emit screenshot(false); });
    shot->addAction(tr("Copy to the clipboard"), this, [this] { emit screenshot(true); });
    connect(shot, &QMenu::aboutToShow, this, &GuestBar::aboutToAsk);
    m_keys = button(tr("Send keys"));
    auto *menu = new QMenu(m_keys);
    m_keys->setMenu(menu);
    connect(menu, &QMenu::aboutToShow, this, [this, menu] {
        emit aboutToAsk();
        fillKeys(menu);
    });
    m_light = new TrafficLight;
    tools->addWidget(m_light);
    tools->addStretch();
    hide();
}

void GuestBar::show(const Vm &vm, Runner *r)
{
    m_vm = vm;
    if (m_runner != r)
        drives({});
    m_runner = r;
    setVisible(r && r->controlled());
    m_light->watch(isHidden() ? nullptr : r);
    if (isHidden())
        return;
    m_shot->setEnabled(r->full());
    m_shot->setToolTip(r->full() ? tr("Save or copy a picture of the guest's screen")
                                 : tr("%1 cannot give RetroWorkstation a picture of its screen").arg(Engine::label(vm.engine)));
    m_keys->setToolTip(tr("Press keys in the guest that this keyboard does not have, or that this computer keeps for itself"));
    // The window may be closed before the answer comes.
    r->media([this, self = QPointer<GuestBar>(this), r = QPointer<Runner>(r)](const QList<Medium> &l) {
        if (self && r && r == m_runner)
            drives(l);
    });
}

void GuestBar::drives(const QList<Medium> &l)
{
    const auto same = [&] {
        if (l.size() != m_media.size())
            return false;
        for (int i = 0; i < l.size(); ++i)
            if (l[i].device != m_media[i].device)
                return false;
        return true;
    };
    if (!same()) {                              // else keep the buttons: a menu may be open
        for (QPushButton *b : std::as_const(m_buttons)) {
            m_drives->removeWidget(b);
            b->hide();
            b->deleteLater();
        }
        m_buttons.clear();
        m_rows->setDirection(l.size() > 2 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        for (int i = 0; i < l.size(); ++i) {
            auto *b = new QPushButton;
            b->setFocusPolicy(Qt::TabFocus);
            auto *menu = new QMenu(b);
            b->setMenu(menu);
            menu->addAction(tr("Insert..."), this, [this, i] { insert(i); });
            auto *out = menu->addAction(tr("Eject"), this, [this, i] {
                if (m_runner)
                    m_runner->eject(m_media[i]);
            });
            connect(menu, &QMenu::aboutToShow, this, [this, i, out] {
                emit aboutToAsk();
                out->setEnabled(!m_media[i].file.isEmpty());
            });
            m_drives->addWidget(b);
            m_buttons << b;
        }
    }
    m_media = l;
    for (int i = 0; i < l.size(); ++i) {
        const QString drive = l[i].position.isEmpty() ? l[i].label : l[i].position + " (" + l[i].label + ')';
        const QString file = QFileInfo(l[i].file).fileName();
        QPushButton *b = m_buttons[i];
        b->setText(l[i].name + ": " + (file.isEmpty() ? tr("empty") : fontMetrics().elidedText(file, Qt::ElideMiddle, l.size() > 3 ? 90 : 150)));
        b->setToolTip(tr("%1\nThe next start has the discs set under Edit again.")
                          .arg(file.isEmpty() ? drive : drive + ": " + l[i].file));
    }
}

void GuestBar::insert(int n)
{
    emit aboutToAsk();
    const QPointer<Runner> r = m_runner;
    const Medium m = m_media[n];
    const QString f = pickFile(this, isFloppy(m) ? FileRef::Floppy : FileRef::Cdrom);
    if (r && !f.isEmpty())
        r->insert(m, f);
}

void GuestBar::fillKeys(QMenu *menu)
{
    menu->clear();
    if (!m_runner)
        return;
    QHash<QString, QMenu *> groups;
    const auto send = [this](const QStringList &k) {
        if (m_runner)
            m_runner->sendKeys(k);
    };
    for (const Combo &c : combos(m_vm)) {
        QMenu *to = menu;
        if (!c.group.isEmpty()) {
            if (!groups.contains(c.group))
                groups[c.group] = menu->addMenu(c.group);
            to = groups[c.group];
        }
        to->addAction(c.label, this, [send, c] { send(c.keys); });
    }
    menu->addSeparator();
    menu->addAction(tr("Other keys..."), this, [this, send] {
        QSettings s;
        bool ok = false;
        const QString t = QInputDialog::getText(this, tr("Other keys"), tr("Keys to press together, for example ctrl+alt+f2 or stop+n:"),
                                                QLineEdit::Normal, s.value("otherKeys").toString(), &ok);
        const QStringList k = parseKeys(t);
        if (!ok || k.isEmpty())
            return;
        s.setValue("otherKeys", t);
        send(k);
    });
}
