// SPDX-License-Identifier: GPL-2.0-or-later
#include "network.h"
#include "ui.h"
#include <QComboBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QVBoxLayout>

bool parseForward(const QString &text, Forward *f)
{
    static const QRegularExpression re("^(tcp|udp|):([^:]*):(\\d+)-([^:]*):(\\d+)$");
    const auto m = re.match(text);
    if (!m.hasMatch())
        return false;
    *f = {m.captured(1).isEmpty() ? "tcp" : m.captured(1), m.captured(2), m.captured(3), m.captured(4), m.captured(5)};
    return true;
}

QString forwardText(const Forward &f)
{
    return QString("%1:%2:%3-%4:%5").arg(f.proto, f.hostAddr, f.hostPort, f.guestAddr, f.guestPort);
}

static const QStringList userKeys{"net", "host", "dns", "hostfwd", "guestfwd", "hostname", "restrict", "tftp", "bootfile",
                                  "tftp-server-name", "smb", "smbserver", "ipv4", "ipv6", "dhcpstart", "domainname", "dnssearch"};

NetworkBox::NetworkBox(OptionList *options, QWidget *parent) : QWidget(parent), m_o(options)
{
    auto *v = new QVBoxLayout(this);
    m_nics = new QListWidget;
    m_nics->setMaximumHeight(90);
    v->addWidget(m_nics);
    auto *add = new QPushButton(tr("Add card"));
    auto *del = new QPushButton(tr("Remove card"));
    v->addLayout(buttons({add, del}));
    m_nicBox = new QWidget;
    auto *f = new QFormLayout(m_nicBox);
    f->setContentsMargins(0, 0, 0, 0);
    f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    backend = new QComboBox;
    model = new QComboBox;
    model->setEditable(true);
    model->setInsertPolicy(QComboBox::NoInsert);
    model->lineEdit()->setPlaceholderText(tr("the machine's own"));
    m_ifname = new QLineEdit;
    m_ifLabel = new QLabel(tr("This computer's interface:"));
    m_mac = new QLineEdit;
    m_mac->setPlaceholderText(tr("chosen by lemu"));
    f->addRow(tr("Connected to:"), backend);
    f->addRow(m_ifLabel, m_ifname);
    f->addRow(tr("Card model:"), model);
    f->addRow(tr("Ethernet address:"), m_mac);
    m_forwardBox = new QWidget;
    auto *fv = new QVBoxLayout(m_forwardBox);
    fv->setContentsMargins(0, 0, 0, 0);
    fv->addWidget(new QLabel(tr("Ports on this computer that lead to the guest:")));
    forwards = new QTableWidget(0, 5);
    forwards->setHorizontalHeaderLabels({tr("Protocol"), tr("Here: address"), tr("Here: port"), tr("Guest address"), tr("Guest port")});
    forwards->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    forwards->verticalHeader()->hide();
    fv->addWidget(forwards);
    auto *fadd = new QPushButton(tr("Add port"));
    auto *fdel = new QPushButton(tr("Remove port"));
    fv->addLayout(buttons({fadd, fdel}));
    f->addRow(m_forwardBox);
    v->addWidget(m_nicBox, 1);
    v->addStretch();

    connect(m_nics, &QListWidget::currentRowChanged, this, [this] {
        m_userSettings.clear();
        showCard();
    });
    connect(add, &QPushButton::clicked, this, [this] {
        m_o->removeIf([](const Option &o) { return (o.name == "nic" || o.name == "net") && o.value == "none"; });
        m_o->append({"nic", "user", true});
        fill(int(m_o->nics().size()) - 1);
    });
    connect(del, &QPushButton::clicked, this, [this] {
        const NetInfo n = currentNic();
        if (n.backend < 0)
            return;
        const int hi = qMax(n.backend, n.device), lo = qMin(n.backend, n.device);
        m_o->removeAt(hi);
        if (lo >= 0)
            m_o->removeAt(lo);
        // without any, lemu would add its default card again
        if (m_o->nics().isEmpty() && m_o->find("nic") < 0 && m_o->find("net") < 0)
            m_o->append({"nic", "none", true});
        fill();
    });
    connect(backend, &QComboBox::activated, this, [this] { setBackend(backend->currentData().toString()); });
    connect(model, &QComboBox::currentTextChanged, this, [this](const QString &t) {
        if (!m_loading)
            setCard("model", t.trimmed());
    });
    connect(m_mac, &QLineEdit::textEdited, this, [this](const QString &t) { setCard("mac", t.trimmed()); });
    connect(m_ifname, &QLineEdit::textEdited, this, [this](const QString &t) {
        const NetInfo n = currentNic();
        if (n.backend < 0)
            return;
        Props p((*m_o)[n.backend].value);
        const QString key = n.type == "bridge" ? "br" : "ifname";
        if (t.trimmed().isEmpty())
            p.remove(key);
        else
            p.set(key, t.trimmed());
        (*m_o)[n.backend].value = p.toString();
    });
    connect(forwards, &QTableWidget::cellChanged, this, [this] {
        if (!m_loading)
            saveForwards();
    });
    connect(fadd, &QPushButton::clicked, this, [this] {
        int port = 2323;
        QStringList used;
        for (int r = 0; r < forwards->rowCount(); ++r)
            used << forwards->item(r, 2)->text();
        while (used.contains(QString::number(port)))
            ++port;
        m_loading = true;
        const int r = forwards->rowCount();
        forwards->insertRow(r);
        const QStringList cells{"tcp", "127.0.0.1", QString::number(port), QString(), "23"};
        for (int c = 0; c < 5; ++c)
            forwards->setItem(r, c, new QTableWidgetItem(cells[c]));
        m_loading = false;
        saveForwards();
    });
    connect(fdel, &QPushButton::clicked, this, [this] {
        forwards->removeRow(forwards->currentRow());
        saveForwards();
    });
}

NetInfo NetworkBox::currentNic() const
{
    const QList<NetInfo> l = m_o->nics();
    const int n = m_nics->currentRow();
    return n >= 0 && n < l.size() ? l[n] : NetInfo{};
}

void NetworkBox::fill(int select)
{
    {
        const QSignalBlocker b(m_nics);
        m_nics->clear();
        int k = 1;
        for (const NetInfo &n : m_o->nics())
            m_nics->addItem(tr("Card %1: %2, %3").arg(k++).arg(n.model.isEmpty() ? tr("the machine's own") : n.model,
                                                             n.type == "user" ? tr("private network (NAT)") : n.type));
        m_nics->setCurrentRow(select);
    }
    showCard();
}

void NetworkBox::showCard()
{
    const bool was = m_loading;
    m_loading = true;
    const NetInfo n = currentNic();
    m_nicBox->setVisible(n.backend >= 0);
    if (n.backend >= 0) {
        const Props p((*m_o)[n.backend].value);
        backend->clear();
        const auto add = [&](const QString &text, const QString &type) {
            const bool can = !m_runsIt || !m_lemu || m_lemu->netdevs.isEmpty() || m_lemu->netdevs.contains(type);
            backend->addItem(can ? text : tr("%1 (not in this lemu)").arg(text), type);
            if (!can)
                qobject_cast<QStandardItemModel *>(backend->model())->item(backend->count() - 1)->setEnabled(false);
        };
        add(tr("Private network (NAT)"), "user");
#ifdef Q_OS_MACOS
        add(tr("Bridged: on your network"), "vmnet-bridged");
        add(tr("Shared with this Mac and other VMs"), "vmnet-shared");
        add(tr("Only this Mac and other VMs"), "vmnet-host");
#else
        add(tr("Bridge"), "bridge");
        add(tr("TAP interface"), "tap");
#endif
        if (backend->findData(n.type) < 0)
            add(n.type, n.type);
        backend->setCurrentIndex(backend->findData(n.type));
        const bool named = n.type == "vmnet-bridged" || n.type == "bridge" || n.type == "tap";
        m_ifname->setVisible(named);
        m_ifLabel->setVisible(named);
        m_ifname->setText(p.get(n.type == "bridge" ? "br" : "ifname"));
        model->clear();
        model->addItem(QString());
        if (m_lemu)
            for (const Device &d : m_lemu->devices)
                if (d.category == "Network")
                    model->addItem(d.name);
        model->setCurrentText(n.model);
        m_mac->setText(n.mac);
        m_forwardBox->setVisible(n.type == "user");
        forwards->setRowCount(0);
        for (const Props::Item &i : p.items) {
            Forward f;
            if (i.key != "hostfwd" || !parseForward(i.value, &f))
                continue;
            const int r = forwards->rowCount();
            forwards->insertRow(r);
            const QStringList cells{f.proto, f.hostAddr, f.hostPort, f.guestAddr, f.guestPort};
            for (int c = 0; c < 5; ++c)
                forwards->setItem(r, c, new QTableWidgetItem(cells[c]));
        }
    }
    m_loading = was;
}

void NetworkBox::setBackend(const QString &type)
{
    const NetInfo n = currentNic();
    if (n.backend < 0 || n.type == type)
        return;
    Props p((*m_o)[n.backend].value), user;
    if (n.type == "user") {                     // kept until the card or the window is left
        user.items = p.items;
        user.items.removeIf([](const Props::Item &i) { return !userKeys.contains(i.key); });
        m_userSettings[QString::number(n.backend)] = user.toString();
        p.items.removeIf([](const Props::Item &i) { return !i.bare && userKeys.contains(i.key); });
    }
    p.remove("ifname");
    p.remove("br");
    p.setType(type);
    if (type == "user")
        p.items << Props(m_userSettings.value(QString::number(n.backend))).items;
    else if (type == "vmnet-bridged")
        p.set("ifname", "en0");
    else if (type == "bridge")
        p.set("br", "br0");
    (*m_o)[n.backend].value = p.toString();
    fill(m_nics->currentRow());
}

void NetworkBox::setCard(const QString &key, const QString &value)
{
    const NetInfo n = currentNic();
    if (n.backend < 0)
        return;
    const int at = n.nic ? n.backend : n.device;
    if (at < 0)
        return;
    Props p((*m_o)[at].value);
    const bool device = (*m_o)[at].name == "device", net = (*m_o)[at].name == "net";
    if (key == "model" && device) {
        if (!value.isEmpty())
            p.setType(value);
    } else {
        const QString k = key == "mac" && net ? "macaddr" : key;
        if (value.isEmpty())
            p.remove(k);
        else
            p.set(k, value);
    }
    (*m_o)[at].value = p.toString();
}

void NetworkBox::saveForwards()
{
    const NetInfo n = currentNic();
    if (n.backend < 0)
        return;
    Props p((*m_o)[n.backend].value);
    p.items.removeIf([](const Props::Item &i) {         // odd ones are not in the table: keep them
        Forward f;
        return i.key == "hostfwd" && parseForward(i.value, &f);
    });
    for (int r = 0; r < forwards->rowCount(); ++r) {
        const auto cell = [&](int c) { return forwards->item(r, c) ? forwards->item(r, c)->text().trimmed() : QString(); };
        const Forward f{cell(0).toLower(), cell(1), cell(2), cell(3), cell(4)};
        Forward check;
        const bool good = parseForward(forwardText(f), &check);
        m_loading = true;
        for (int c = 0; c < 5; ++c)
            if (forwards->item(r, c))
                forwards->item(r, c)->setBackground(good ? QBrush() : QBrush(QColor(200, 60, 50, 70)));
        m_loading = false;
        if (good)
            p.items << Props::Item{"hostfwd", forwardText(f), false};
    }
    (*m_o)[n.backend].value = p.toString();
}
