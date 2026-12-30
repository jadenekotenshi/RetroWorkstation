// SPDX-License-Identifier: GPL-2.0-or-later
#include "ui.h"
#include "engine.h"
#include "vm.h"
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

QString Settings::library()
{
    return QSettings().value("library", QDir::homePath() + "/RetroWorkstation").toString();
}
void Settings::setLibrary(const QString &path) { QSettings().setValue("library", path); }
Emulators Settings::emulators() { return Emulators(QSettings().value("lemuFolders").toStringList()); }
QString Settings::pictures()
{
    return QSettings().value("pictures", QStandardPaths::writableLocation(QStandardPaths::PicturesLocation) + "/RetroWorkstation").toString();
}
QString Settings::screenPlace()
{
    const QSettings s;                          // until 0.6 it was one or the other
    const QString p = s.value("screenPlace", s.value("screenInApp", true).toBool() ? "app" : "window").toString();
    return p == "own" || p == "window" ? p : "app";
}
void Settings::setScreenPlace(const QString &place) { QSettings().setValue("screenPlace", place); }
void Settings::setFolders(const QStringList &f) { QSettings().setValue("lemuFolders", f); }

QIcon archIcon(const QString &arch)
{
    struct Badge { const char *text; QRgb colour; };
    static const QHash<QString, Badge> badges{
        {"m68k", {"68k", 0x4a4a52}}, {"sparc", {"SPARC", 0x5b3f8c}}, {"sparc64", {"SPARC\n64", 0x45307a}},
        {"hppa", {"PA", 0x1f6f8b}}, {"alpha", {"AXP", 0x8c2f39}}, {"mips", {"MIPS", 0x2f6b4f}},
        {"mips64", {"MIPS", 0x2f6b4f}}, {"mips64el", {"MIPS", 0x2f6b4f}}, {"mipsel", {"MIPS", 0x2f6b4f}},
        {"ppc", {"PPC", 0x2b5797}}, {"ppc64", {"PPC\n64", 0x1f4378}}, {"i386", {"x86", 0x7a5c1e}},
        {"x86_64", {"x86\n64", 0x664c15}}, {"ia64", {"IA64", 0x0b6e6e}}, {"arm", {"ARM", 0x3d6b1f}}};
    const Badge b = badges.value(arch, {"?", 0x666666});
    QIcon icon;
    for (int px : {32, 64, 128}) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        p.setBrush(QColor(b.colour));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(1, 1, px - 2, px - 2), px * 0.16, px * 0.16);
        const QString text = b.text;
        const QStringList lines = text.split('\n');
        qsizetype widest = 0;
        for (const QString &l : lines)
            widest = qMax(widest, l.size());
        QFont f = QApplication::font();
        f.setBold(true);
        f.setPixelSize(int(px * (widest <= 3 ? 0.36 : widest == 4 ? 0.30 : 0.245)));
        p.setFont(f);
        p.setPen(Qt::white);
        p.drawText(QRect(0, 0, px, px), Qt::AlignCenter, text);
        p.end();
        icon.addPixmap(pm);
    }
    return icon;
}

QString fileFilter(FileRef::Role role)
{
    const QString all = QObject::tr("All files (*)");
    switch (role) {
    case FileRef::Disk:
        return QObject::tr("Disk images (*.qcow2 *.img *.raw *.disk *.dsk *.hda *.vmdk *.vhd *.vhdx *.aif)") + ";;" + all;
    case FileRef::Cdrom:
        return QObject::tr("CD images (*.iso *.cdr *.img *.toast *.aif)") + ";;" + all;
    case FileRef::Floppy:
        return QObject::tr("Floppy images (*.img *.ima *.dsk *.flp *.vfd *.image *.aif)") + ";;" + all;
    default:
        return all;
    }
}

QString pickFile(QWidget *parent, FileRef::Role role, const QString &start)
{
    QSettings s;
    const QString key = "lastFolder/" + QString::number(role);
    const QString from = start.isEmpty() ? s.value(key, QDir::homePath()).toString() : start;
    const QString title = QObject::tr("Choose: %1").arg(roleName(role));
    const QString f = role == FileRef::Folder ? QFileDialog::getExistingDirectory(parent, title, from)
                                              : QFileDialog::getOpenFileName(parent, title, from, fileFilter(role));
    if (!f.isEmpty())
        s.setValue(key, QFileInfo(f).absolutePath());
    return f;
}

bool runBusy(QWidget *parent, const QString &text, const std::function<QString()> &work)
{
    QProgressDialog box(text, QString(), 0, 0, parent);
    box.setWindowModality(Qt::WindowModal);
    box.setMinimumDuration(400);
    QString error;
    QEventLoop loop;
    QThread *t = QThread::create([&] { error = work(); });
    QObject::connect(t, &QThread::finished, &loop, &QEventLoop::quit);
    t->start();
    loop.exec();
    t->wait();
    delete t;
    box.reset();
    if (!error.isEmpty())
        QMessageBox::warning(parent, QObject::tr("RetroWorkstation"), error);
    return error.isEmpty();
}

bool runLong(QWidget *parent, const QString &text, const std::function<bool(Progress *, QString *)> &work)
{
    QProgressDialog box(text, QObject::tr("Cancel"), 0, 1000, parent);
    box.setWindowModality(Qt::WindowModal);
    box.setMinimumDuration(400);
    box.setAutoReset(false);
    box.setAutoClose(false);
    Progress progress;
    QString error;
    bool ok = false;
    QEventLoop loop;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &box, [&] {
        if (!progress.stop)
            box.setValue(progress.total > 0 ? int(qMin<double>(999, 1000.0 * double(progress.done) / double(progress.total))) : 0);
    });
    QObject::connect(&box, &QProgressDialog::canceled, &box, [&] { progress.stop = true; });
    QThread *t = QThread::create([&] { ok = work(&progress, &error); });
    QObject::connect(t, &QThread::finished, &loop, &QEventLoop::quit);
    box.setValue(0);
    timer.start(100);
    t->start();
    loop.exec();
    t->wait();
    delete t;
    timer.stop();
    box.reset();
    if (!ok && !progress.stop)
        QMessageBox::warning(parent, QObject::tr("RetroWorkstation"), error);
    return ok;
}

bool convertDisks(QWidget *parent, Vm &vm, const Emulators &emus)
{
    const QList<DriveInfo> l = Engine::toConvert(vm);
    if (l.isEmpty())
        return true;
    QStringList names;
    for (const DriveInfo &d : l)
        names << d.file;
    if (QMessageBox::question(parent, vm.name,
                              QObject::tr("%1 cannot read the format of these disks:\n\n%2\n\nMake plain copies in the VM's "
                                          "folder and use those? The originals stay as they are, and changes to one do not "
                                          "show in the other.").arg(Engine::label(vm.engine), names.join('\n'))) != QMessageBox::Yes)
        return false;
    const QString img = emus.tool("qemu-img", emus.find(vm.arch));
    if (img.isEmpty()) {
        QMessageBox::warning(parent, vm.name, QObject::tr("This needs qemu-img, which comes with lemu. Add its folder in Settings."));
        return false;
    }
    QList<std::pair<DriveInfo, QString>> made;
    const bool ok = runBusy(parent, QObject::tr("Copying disks..."), [&]() -> QString {
        for (const DriveInfo &d : l) {
            const QString base = QFileInfo(d.file).completeBaseName();
            QString to = base + ".raw";
            for (int n = 2; QFileInfo::exists(vm.path(to)); ++n)
                to = QString("%1-%2.raw").arg(base).arg(n);
            QProcess p;
            p.setProcessEnvironment(emulatorEnvironment(img));
            p.setProcessChannelMode(QProcess::MergedChannels);
            p.start(img, {"convert", "-O", "raw", vm.path(d.file), vm.path(to)});
            if (!p.waitForFinished(-1) || p.exitCode()) {
                QFile::remove(vm.path(to));
                return QString::fromUtf8(p.readAll()).trimmed() + p.errorString();
            }
            made << std::pair{d, to};
        }
        return {};
    });
    if (!ok) {
        for (const auto &m : made)
            QFile::remove(vm.path(m.second));       // copies made just now
        return false;
    }
    for (const auto &m : made)
        vm.options.setDriveFile(m.first, m.second, "raw");
    return true;
}

void fillMachines(QComboBox *box, const Lemu *lemu, const QString &current)
{
    const QSignalBlocker block(box);
    box->clear();
    if (lemu)
        for (const Machine &m : lemu->machines) {
            const QString n = m.alias.isEmpty() ? m.name : m.alias;
            box->addItem(m.description.isEmpty() ? n : n + " - " + m.description, n);
            if (m.name == current || n == current)
                box->setCurrentIndex(box->count() - 1);
        }
    const Machine *m = lemu ? lemu->machine(current) : nullptr;
    if (!m && !current.isEmpty()) {
        box->insertItem(0, current, current);
        box->setCurrentIndex(0);
    } else if (m && !m->alias.isEmpty() && m->name == current)
        box->setItemData(box->currentIndex(), current);     // keep a fixed version as it is
}

QHBoxLayout *buttons(std::initializer_list<QPushButton *> l)
{
    auto *h = new QHBoxLayout;
    for (QPushButton *b : l)
        h->addWidget(b);
    h->addStretch();
    return h;
}

QString machineIn(const QComboBox *box) { return box->currentData().toString(); }

ScsiSize::ScsiSize(double start, QWidget *parent) : QComboBox(parent)
{
    int at = -1;
    for (double gb : {1.0, 2.0, 4.3, 9.1, 18.0, 36.0, 73.0, 146.0, 300.0}) {
        if (at < 0 && gb >= start)
            at = count();
        addItem(tr("%1 GB").arg(gb), gb);
    }
    addItem(tr("Custom, in GB:"), 0);
    setMaxVisibleItems(count());
    setCurrentIndex(at < 0 ? count() - 1 : at);
}

double ScsiSize::gigabytes(const QString &custom) const
{
    return isCustom() ? gigabytesIn(custom) : currentData().toDouble();
}

double gigabytesIn(const QString &text) { return QString(text).replace(',', '.').toDouble(); }

NewDiskDialog::NewDiskDialog(const QString &name, bool scsi, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("New disk"));
    auto *form = new QFormLayout(this);
    m_name = new QLineEdit(name);
    m_size = new QComboBox;
    m_size->setEditable(true);
    m_size->addItems({"0.5", "1", "2", "4", "9", "18", "36"});
    m_size->setCurrentText("2");
    m_format = new QComboBox;
    m_format->addItem(tr("qcow2 (grows as it fills, snapshots)"), "qcow2");
    m_format->addItem(tr("raw (plain image, any tool can read it)"), "raw");
    if (name.endsWith(".raw"))
        m_format->setCurrentIndex(1);
    form->addRow(tr("File name:"), m_name);
    if (scsi) {
        m_scsi = new ScsiSize(gigabytesIn(m_size->currentText()));
        auto *h = new QHBoxLayout;
        h->addWidget(m_scsi);
        h->addWidget(m_size, 1);
        const auto update = [this] { m_size->setVisible(m_scsi->isCustom()); };
        connect(m_scsi, &QComboBox::currentIndexChanged, this, update);
        update();
        form->addRow(tr("Size:"), h);
    } else
        form->addRow(tr("Size in GB:"), m_size);
    form->addRow(tr("Format:"), m_format);
    auto *hint = new QLabel(tr("Many old systems cannot use more than 2 GB on one disk or partition."));
    hint->setWordWrap(true);
    form->addRow(hint);
    auto *b = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(b, &QDialogButtonBox::accepted, this, [this] {
        if (gigabytes() > 0 && !fileName().isEmpty())
            accept();
    });
    connect(b, &QDialogButtonBox::rejected, this, &QDialog::reject);
    form->addRow(b);
}

QString NewDiskDialog::fileName() const { return m_name->text().trimmed(); }
QString NewDiskDialog::format() const { return m_format->currentData().toString(); }
double NewDiskDialog::gigabytes() const
{
    return m_scsi ? m_scsi->gigabytes(m_size->currentText()) : gigabytesIn(m_size->currentText());
}

PropertyTable::PropertyTable(QWidget *parent) : QTableWidget(0, 3, parent)
{
    setHorizontalHeaderLabels({tr("Option"), tr("Value"), tr("What it does")});
    horizontalHeader()->resizeSection(1, 170);
    connect(horizontalHeader(), &QHeaderView::sectionResized, this, [this](int column) { m_moved |= column == 0 && !m_fitting; });
    horizontalHeader()->setStretchLastSection(true);
    verticalHeader()->hide();
    setEditTriggers(NoEditTriggers);
    setSelectionMode(NoSelection);
    setAlternatingRowColors(true);
}

void PropertyTable::show(const QList<Property> &known, const Props &now)
{
    setRowCount(0);
    QList<Property> rows = known;
    for (const Props::Item &i : now.items) {
        const auto same = [&](const Property &p) { return p.name == i.key; };
        if (!i.bare && std::none_of(known.begin(), known.end(), same))
            rows.prepend(Property{i.key, "str", tr("Set in this VM"), {}});
    }
    for (const Property &p : rows) {
        const int r = rowCount();
        insertRow(r);
        auto *name = new QTableWidgetItem(p.name);
        if (now.has(p.name)) {
            QFont f = font();
            f.setBold(true);
            name->setFont(f);
        }
        setItem(r, 0, name);
        if (m_readOnly) {
            const bool set = now.has(p.name);
            auto *value = new QTableWidgetItem(set ? now.get(p.name) : p.def.isEmpty() ? tr("default") : tr("default: %1").arg(p.def));
            value->setToolTip(value->text());
            if (!set)
                value->setForeground(palette().placeholderText());
            setItem(r, 1, value);
            auto *what = new QTableWidgetItem(p.description == "on/off" || p.description == "on/off/auto" ? QString() : p.description);
            what->setToolTip(p.description);
            setItem(r, 2, what);
            continue;
        }
        if (!p.choices.isEmpty()) {
            auto *c = new QComboBox;
            c->setEditable(true);
            c->addItems(p.choices);
            c->setCurrentIndex(-1);
            c->setEditText(now.get(p.name));
            c->lineEdit()->setPlaceholderText(p.def.isEmpty() ? tr("default") : tr("default: %1").arg(p.def));
            connect(c, &QComboBox::editTextChanged, this, [this, k = p.name](const QString &t) { emit edited(k, t.trimmed()); });
            setCellWidget(r, 1, c);
            auto *what = new QTableWidgetItem(p.description);
            what->setToolTip(p.description);
            setItem(r, 2, what);
            continue;
        }
        const bool isBool = p.type == "bool", isAuto = p.type == "OnOffAuto";
        const QString hint = p.def.isEmpty() ? tr("default") : tr("default: %1").arg(p.def);
        if (isBool || isAuto) {
            auto *c = new QComboBox;
            c->addItem(hint, QString());
            for (const char *v : {"on", "off"})
                c->addItem(QLatin1String(v), QLatin1String(v));
            if (isAuto)
                c->addItem("auto", "auto");
            const QString v = now.get(p.name);
            c->setCurrentIndex(qMax(0, v == "true" || v == "yes" ? 1 : v == "false" || v == "no" ? 2 : c->findData(v)));
            connect(c, &QComboBox::currentIndexChanged, this, [this, c, k = p.name] { emit edited(k, c->currentData().toString()); });
            setCellWidget(r, 1, c);
        } else {
            auto *e = new QLineEdit(now.get(p.name));
            e->setPlaceholderText(hint);
            e->setFrame(false);
            connect(e, &QLineEdit::textEdited, this, [this, k = p.name](const QString &t) { emit edited(k, t); });
            setCellWidget(r, 1, e);
        }
        auto *what = new QTableWidgetItem(p.description == "on/off" || p.description == "on/off/auto" ? QString() : p.description);
        what->setToolTip(p.description);
        setItem(r, 2, what);
    }
    if (!m_moved) {                             // else it stays where the user put it
        m_fitting = true;
        resizeColumnToContents(0);
        m_fitting = false;
    }
}
