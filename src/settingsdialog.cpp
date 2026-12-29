// SPDX-License-Identifier: GPL-2.0-or-later
#include "settingsdialog.h"
#include "engine.h"
#include "ui.h"
#include "vm.h"
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Settings"));
    resize(640, 520);
    auto *v = new QVBoxLayout(this);
    v->addWidget(new QLabel(tr("New virtual machines go in this folder:")));
    auto *h = new QHBoxLayout;
    m_library = new QLineEdit(Settings::library());
    auto *pick = new QPushButton(tr("Choose..."));
    h->addWidget(m_library);
    h->addWidget(pick);
    v->addLayout(h);
    v->addSpacing(8);
    v->addWidget(new QLabel(tr("Look for lemu, IRIS, es40 and Previous in these folders, top one first, then where programs usually are:")));
    m_folders = new QListWidget;
    m_folders->addItems(Settings::emulators().folders);
    m_folders->setMaximumHeight(110);
    auto *side = new QVBoxLayout;
    auto *add = new QPushButton(tr("Add..."));
    auto *up = new QPushButton(tr("Move up"));
    auto *del = new QPushButton(tr("Remove"));
    for (auto *b : {add, up, del})
        side->addWidget(b);
    side->addStretch();
    auto *fh = new QHBoxLayout;
    fh->addWidget(m_folders);
    fh->addLayout(side);
    v->addLayout(fh);
    m_note = new QLabel(tr("A lemu build folder, its source folder, or a kit's folder all work."));
    m_note->setWordWrap(true);
    v->addWidget(m_note);
    m_found = new QTreeWidget;
    m_found->setHeaderLabels({tr("Architecture"), tr("Machines"), tr("Version"), tr("Program")});
    m_found->setRootIsDecorated(false);
    v->addWidget(m_found, 1);
    m_screen = new QComboBox;
    m_screen->addItem(tr("Inside the main window"), "app");
    m_screen->addItem(tr("In a separate RetroWorkstation window"), "own");
    m_screen->addItem(tr("In lemu's own window"), "window");
    m_screen->setToolTip(tr("Each VM can choose for itself, with Edit. Takes effect at the next start."));
    m_screen->setCurrentIndex(m_screen->findData(Settings::screenPlace()));
    auto *sh = new QHBoxLayout;
    auto *label = new QLabel(tr("Show lemu's guests:"));
    sh->addWidget(label);
    sh->addWidget(m_screen);
    sh->addStretch();
#ifdef Q_OS_WIN
    label->hide();
    m_screen->hide();
#endif
    v->addLayout(sh);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    v->addWidget(b);
    connect(b, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(pick, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder for virtual machines"), m_library->text());
        if (!d.isEmpty())
            m_library->setText(d);
    });
    connect(add, &QPushButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder with emulators"));
        if (!d.isEmpty() && m_folders->findItems(d, Qt::MatchExactly).isEmpty()) {
            m_folders->addItem(d);
            look();
        }
    });
    connect(up, &QPushButton::clicked, this, [this] {
        const int r = m_folders->currentRow();
        if (r > 0) {
            m_folders->insertItem(r - 1, m_folders->takeItem(r));
            m_folders->setCurrentRow(r - 1);
            look();
        }
    });
    connect(del, &QPushButton::clicked, this, [this] {
        delete m_folders->currentItem();
        look();
    });
    look();
}

QStringList SettingsDialog::folders() const
{
    QStringList l;
    for (int i = 0; i < m_folders->count(); ++i)
        l << m_folders->item(i)->text();
    return l;
}

void SettingsDialog::look()
{
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_found->clear();
    const Emulators e(folders());
    bool stock = false;
    for (const QString &a : e.arches()) {
        const QString bin = e.find(a);
        QString error;
        const auto l = Lemu::probe(bin, &error);
        auto *i = new QTreeWidgetItem(m_found, {archLabel(a), l ? QString::number(l->machines.size()) : "-",
                                                l ? (l->isLemu ? "lemu " : "QEMU ") + l->version : error, bin});
        i->setIcon(0, archIcon(a));
        i->setToolTip(3, bin);
        if (l && !l->isLemu) {
            stock = true;
            for (int c = 0; c < 4; ++c)
                i->setForeground(c, palette().placeholderText());
        }
    }
    for (const char *id : {"iris", "es40", "previous"}) {
        const QString engine = QLatin1StringView(id), bin = Engine::find(engine, e);
        if (bin.isEmpty())
            continue;
        const QString arch = engine == "iris" ? "mips64" : engine == "es40" ? "alpha" : "m68k";
        auto *i = new QTreeWidgetItem(m_found, {archLabel(arch), "-", (Engine::label(engine) + ' ' + Engine::version(engine, bin)).trimmed(), bin});
        i->setIcon(0, archIcon(arch));
        i->setToolTip(3, bin);
    }
    for (int c = 0; c < 3; ++c)
        m_found->resizeColumnToContents(c);
    m_note->setText(m_found->topLevelItemCount() == 0
                        ? tr("Nothing found yet. Add a lemu build folder, its source folder, or a kit's folder.")
                        : stock ? tr("Grey entries are ordinary QEMU, which lacks many of lemu's machines.")
                                : tr("A lemu build folder, its source folder, or a kit's folder all work."));
    QApplication::restoreOverrideCursor();
}

void SettingsDialog::accept()
{
    if (!m_library->text().trimmed().isEmpty())
        Settings::setLibrary(QDir(m_library->text().trimmed()).absolutePath());
    Settings::setFolders(folders());
    Settings::setScreenPlace(m_screen->currentData().toString());
    QDialog::accept();
}
