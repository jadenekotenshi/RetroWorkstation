// SPDX-License-Identifier: GPL-2.0-or-later
#include "importdialog.h"
#include "import.h"
#include "ui.h"
#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

ImportDialog::ImportDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Import run scripts"));
    resize(860, 480);
    auto *v = new QVBoxLayout(this);
    auto *about = new QLabel(tr("Makes a VM from each shell script that starts lemu or QEMU. Disks, ROMs and NVRAM stay where "
                                "they are, so the script keeps working too.\n\nImporting runs the script with a stand-in for lemu, "
                                "so only import scripts you trust."));
    about->setWordWrap(true);
    v->addWidget(about);
    auto *h = new QHBoxLayout;
    auto *file = new QPushButton(tr("Add scripts..."));
    auto *folder = new QPushButton(tr("Look in a folder..."));
    h->addWidget(file);
    h->addWidget(folder);
    h->addStretch();
    v->addLayout(h);
    m_list = new QTreeWidget;
    m_list->setRootIsDecorated(false);
    m_list->setHeaderLabels({tr("Script"), tr("Run it with"), tr("Result")});
    m_list->headerItem()->setToolTip(1, tr("Settings and arguments for the script, eg: NET=user -cd"));
    m_list->setColumnWidth(0, 330);
    m_list->setColumnWidth(1, 140);
    m_list->setWordWrap(true);
    m_list->setEditTriggers(QTreeWidget::NoEditTriggers);
    connect(m_list, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *i) {
        if (i->flags() & Qt::ItemIsEditable)
            m_list->editItem(i, 1);
    });
    v->addWidget(m_list, 1);
    m_note = new QLabel(tr("Double-click \"Run it with\" to give a script settings or arguments, eg: NET=user -cd"));
    v->addWidget(m_note);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Close);
    m_go = b->addButton(tr("Import"), QDialogButtonBox::ActionRole);
    v->addWidget(b);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::accept);
    connect(m_go, &QPushButton::clicked, this, &ImportDialog::run);
    connect(m_list, &QTreeWidget::itemChanged, this, &ImportDialog::update);
    connect(file, &QPushButton::clicked, this, [this] {
        add(QFileDialog::getOpenFileNames(this, tr("Run scripts"), {}, tr("Shell scripts (*.sh *.command);;All files (*)")));
    });
    connect(folder, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder with run scripts"));
        if (d.isEmpty())
            return;
        const QStringList l = findScripts(d);
        if (l.isEmpty())
            QMessageBox::information(this, windowTitle(), tr("No script in %1 or the folders in it starts lemu or QEMU.").arg(d));
        add(l);
    });
    update();
}

void ImportDialog::add(const QStringList &scripts)
{
    for (const QString &s : scripts) {
        bool have = false;
        for (int i = 0; i < m_list->topLevelItemCount(); ++i)
            have |= m_list->topLevelItem(i)->toolTip(0) == s;
        if (have)
            continue;
        auto *i = new QTreeWidgetItem(m_list, {QFileInfo(s).dir().dirName() + '/' + QFileInfo(s).fileName()});
        i->setToolTip(0, s);
        i->setFlags(i->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
        i->setCheckState(0, Qt::Checked);
    }
    update();
}

void ImportDialog::update()
{
    int n = 0;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i)
        n += m_list->topLevelItem(i)->checkState(0) == Qt::Checked;
    m_go->setEnabled(n > 0);
}

void ImportDialog::run()
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (int n = 0; n < m_list->topLevelItemCount(); ++n) {
        auto *i = m_list->topLevelItem(n);
        if (i->checkState(0) != Qt::Checked)
            continue;
        ScriptImport r;
        QString error;
        bool ok = importScript(i->toolTip(0), i->text(1), &r, &error);
        if (ok) {
            r.vm.dir = freeFolder(Settings::library(), r.vm.name);
            ok = r.vm.save(&error);
        }
        const QString said = ok ? (QStringList{tr("Imported as %1.").arg(r.vm.name)} + r.remarks).join('\n') : error;
        i->setText(2, said);
        i->setToolTip(2, said);
        if (ok) {
            made << r.vm.dir;
            i->setCheckState(0, Qt::Unchecked);     // not twice
        }
        QApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    }
    QApplication::restoreOverrideCursor();
    update();
}
