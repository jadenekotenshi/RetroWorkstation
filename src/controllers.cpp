// SPDX-License-Identifier: GPL-2.0-or-later
#include "controllers.h"
#include "ui.h"
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardItemModel>

QList<ScsiCard> AddControllerDialog::choices(const Lemu &l, const OptionList &o)
{
    QList<ScsiCard> out;
    const bool isaOnly = Props(o.value("M")).type().startsWith("isapc");
    const QList<ScsiCard> there = o.scsiCards();
    for (const ScsiCard &c : ScsiCard::known()) {
        const auto has = std::find_if(l.devices.begin(), l.devices.end(), [&](const Device &d) { return d.name == c.type; });
        if (has == l.devices.end() || (isaOnly && has->bus != "ISA"))
            continue;
        // two of this one would want the same port and interrupt
        if (c.type == "aha154x" && std::any_of(there.begin(), there.end(), [&](const ScsiCard &x) { return x.type == c.type; }))
            continue;
        out << c;
    }
    return out;
}

AddControllerDialog::AddControllerDialog(const QList<ScsiCard> &cards, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Add SCSI controller"));
    auto *form = new QFormLayout(this);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    card = new QComboBox;
    for (const ScsiCard &c : cards)
        card->addItem(c.name, c.type);
    form->addRow(tr("Card:"), card);
    m_about = new QLabel;
    m_about->setWordWrap(true);
    m_about->setMinimumWidth(420);
    form->addRow(m_about);
    m_romBox = new QWidget;
    auto *h = new QHBoxLayout(m_romBox);
    h->setContentsMargins(0, 0, 0, 0);
    romFile = new QLineEdit;
    romFile->setPlaceholderText(tr("BIOS of the card, eg aha1540b320_330.bin (optional)"));
    auto *pick = new QPushButton(tr("Choose..."));
    h->addWidget(romFile, 1);
    h->addWidget(pick);
    form->addRow(m_romBox);
    auto *hint = new QLabel(tr("The guest needs a driver for the card. The IDE drives stay as they are."));
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(b);
    const auto update = [this] {
        m_about->setText(ScsiCard::find(type()).about);
        m_romBox->setVisible(type() == "aha154x");
        adjustSize();
    };
    connect(card, &QComboBox::currentIndexChanged, this, update);
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString p = pickFile(this, FileRef::Firmware);
        if (!p.isEmpty())
            romFile->setText(p);
    });
    connect(b, &QDialogButtonBox::accepted, this, [this] {
        if (!rom().isEmpty() && !QFileInfo::exists(rom()))
            QMessageBox::warning(this, tr("RetroWorkstation"), tr("There is no file %1.").arg(rom()));
        else
            accept();
    });
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    update();
}

QString AddControllerDialog::type() const { return card->currentData().toString(); }
QString AddControllerDialog::rom() const { return type() == "aha154x" ? romFile->text().trimmed() : QString(); }

ControllerBox::ControllerBox(OptionList *options, QWidget *parent) : QWidget(parent), m_o(options)
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    auto *label = new QLabel(tr("New drives go &on:"));
    m_list = new QComboBox;
    m_list->setObjectName("controller");
    m_list->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    label->setBuddy(m_list);
    auto *more = new QPushButton(tr("Add SCSI controller..."));
    m_remove = new QPushButton(tr("Remove controller"));
    h->addWidget(label);
    h->addWidget(m_list);
    h->addWidget(more);
    h->addWidget(m_remove);
    h->addStretch();
    connect(more, &QPushButton::clicked, this, &ControllerBox::add);
    connect(m_remove, &QPushButton::clicked, this, &ControllerBox::remove);
    const auto update = [this] {
        const QList<ScsiCard> all = m_o->scsiCards();
        m_remove->setVisible(std::any_of(all.begin(), all.end(), [this](const ScsiCard &c) { return c.option >= keep; }));
        m_remove->setEnabled(std::any_of(all.begin(), all.end(), [this](const ScsiCard &c) { return c.option >= keep && c.bus == current(); }));
    };
    connect(m_list, &QComboBox::currentIndexChanged, this, update);
}

void ControllerBox::setVm(const QSharedPointer<Lemu> &l, const QString &arch, bool lemuRunsIt)
{
    m_lemu = l;
    m_arch = arch;
    setVisible(lemuRunsIt && (arch == "i386" || arch == "x86_64") && m_o->hasIde(arch));
}

QString ControllerBox::current() const { return isHidden() ? QString() : m_list->currentData().toString(); }

QString ControllerBox::label(const ScsiCard &c, const QList<ScsiCard> &all)
{
    return all.size() > 1 ? tr("%1 (%2)").arg(c.name, c.bus.section('.', 0, 0)) : c.name;
}

void ControllerBox::fill(const QString &select)
{
    const bool first = !m_list->count();
    QString want = select.isEmpty() ? m_list->currentData().toString() : select;
    m_list->clear();
    m_list->addItem(tr("IDE"), OptionList::ide);
    const QList<ScsiCard> cards = m_o->scsiCards();
    for (const ScsiCard &c : cards)
        m_list->addItem(label(c, cards), c.bus);
    // as the last disk, which is what lemu's recipes and existing VMs go by
    const DriveInfo *last = nullptr;
    const QList<DriveInfo> all = m_o->drives(m_arch);
    for (const DriveInfo &d : all)
        if (d.role == FileRef::Disk)
            last = &d;
    QString usual = OptionList::ide;
    if (last && (last->bus != DriveInfo::Ide || !last->group.isEmpty())) {
        usual.clear();
        for (const ScsiCard &c : cards)
            if (last->scsi && last->group == c.group())
                usual = c.bus;
        if (usual.isEmpty())                    // virtio, or a card not known here
            m_list->insertItem(0, tr("The same as the last disk"), QString());
    }
    if (first && select.isEmpty())
        want = usual;
    int n = m_list->findData(want);
    if (n < 0)
        n = qMax(0, m_list->findData(usual));
    m_list->setCurrentIndex(n);
    emit m_list->currentIndexChanged(n);        // the buttons
}

void ControllerBox::add()
{
    if (!m_lemu) {
        QMessageBox::information(this, tr("RetroWorkstation"), tr("lemu for this architecture is needed to list its devices."));
        return;
    }
    const QList<ScsiCard> cards = AddControllerDialog::choices(*m_lemu, *m_o);
    if (cards.isEmpty()) {
        QMessageBox::information(this, tr("RetroWorkstation"), tr("This lemu has no more SCSI controllers for this machine."));
        return;
    }
    AddControllerDialog d(cards, this);
    if (d.exec() != QDialog::Accepted)
        return;
    fill(m_o->addScsiCard(d.type(), d.rom().isEmpty() ? QString() : nameRom(d.rom())));
    emit changed();
}

void ControllerBox::remove()
{
    const QString on = current();
    for (const ScsiCard &c : m_o->scsiCards()) {
        if (c.bus != on || c.option < keep)
            continue;
        if (m_o->usesBus(c, m_arch) || (alsoUsed && alsoUsed(c.bus))) {
            QMessageBox::information(this, tr("RetroWorkstation"), tr("Remove the drives on this controller first."));
            return;
        }
        m_o->removeAt(c.option);
        break;
    }
    fill();
    emit changed();
}
