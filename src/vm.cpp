// SPDX-License-Identifier: GPL-2.0-or-later
#include "vm.h"
#include "engine.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <algorithm>

static bool fail(QString *error, const QString &text)
{
    if (error)
        *error = text;
    return false;
}

static Props readSettings(const QJsonValue &v)
{
    Props p;
    const QJsonObject o = v.toObject();
    for (auto i = o.begin(); i != o.end(); ++i)
        p.set(i.key(), i.value().toString());
    return p;
}

QString Vm::place(const QString &usual) const
{
#ifdef Q_OS_WIN
    return "window";                            // no local sockets for VNC there
#endif
    if (!engine.isEmpty() || screen == "window")
        return "window";
    if (!screen.isEmpty())
        return screen == "own" ? "own" : "app";
    // Someone who set up another kind of display wants that.
    static const QRegularExpression window("^(default|cocoa|sdl|gtk)?(,|$)");
    if (usual == "window" || !window.match(display).hasMatch())
        return "window";
    // These cards draw the pointer themselves, and VNC does not say where it is.
    static const QRegularExpression own("^(ati|radeon|nvidia|quadro|vmware|vmsvga|virtio$|virtio-(vga|gpu)|apple-gfx)");
    for (const Option &o : options) {
        if (o.name == "nographic" || o.name == "vnc" || o.name == "display" || o.name == "spice")
            return "window";
        if ((o.name == "vga" || o.name == "device") && own.match(Props(o.value).type()).hasMatch())
            return "window";
    }
    return usual;
}

bool Vm::useNat()
{
    bool any = false;
    for (const NetInfo &n : options.nics())
        if (n.type.startsWith("vmnet-")) {
            Props p(options[n.backend].value);
            p.setType("user");
            for (const char *k : {"ifname", "isolated", "start-address", "end-address", "subnet-mask"})
                p.remove(QLatin1StringView(k));
            options[n.backend].value = p.toString();
            any = true;
        }
    return any;
}

bool Vm::load(const QString &d, QString *error)
{
    QFile f(d + "/vm.json");
    if (!f.open(QIODevice::ReadOnly))
        return fail(error, f.fileName() + ": " + f.errorString());
    dir = d;
    return read(f.readAll(), f.fileName(), error);
}

bool Vm::read(const QByteArray &json, const QString &what, QString *error)
{
    QJsonParseError pe;
    const QJsonObject o = QJsonDocument::fromJson(json, &pe).object();
    if (pe.error != QJsonParseError::NoError)
        return fail(error, what + ": " + pe.errorString());
    if (o["version"].toInt() != 1)
        return fail(error, QObject::tr("%1: made by a newer RetroWorkstation").arg(what));
    name = o["name"].toString();
    arch = o["arch"].toString();
    summary = o["summary"].toString();
    notes = o["notes"].toString();
    family = o["family"].toString();
    templateId = o["template"].toString();
    unixzoo = o["unixzoo"].toString();
    emulator = o["emulator"].toString();
    display = o["display"].toString();
    screen = o["screen"].toString();
    engine = o["engine"].toString();
    engineProgram = o["engineProgram"].toString();
    settings = readSettings(o["settings"]);
    options = OptionList::fromJson(o["options"].toArray());
    cd = OptionList::fromJson(o["cd"].toArray());
    if (name.isEmpty() || arch.isEmpty())
        return fail(error, QObject::tr("%1: no name or architecture").arg(what));
    return true;
}

QByteArray Vm::json() const
{
    QJsonObject o{{"version", 1}, {"name", name}, {"arch", arch}, {"summary", summary},
                        {"notes", notes}, {"family", family}, {"template", templateId},
                        {"unixzoo", unixzoo}, {"emulator", emulator}, {"display", display},
                        {"options", options.toJson()}, {"cd", cd.toJson()}};
    if (!screen.isEmpty())
        o["screen"] = screen;
    if (!engine.isEmpty())
        o["engine"] = engine;
    if (!engineProgram.isEmpty())
        o["engineProgram"] = engineProgram;
    if (!settings.items.isEmpty()) {
        QJsonObject s;
        for (const Props::Item &i : settings.items)
            s[i.key] = i.value;
        o["settings"] = s;
    }
    return QJsonDocument(o).toJson();
}

bool Vm::save(QString *error) const
{
    if (!QDir().mkpath(dir))
        return fail(error, QObject::tr("Cannot make the folder %1").arg(dir));
    QSaveFile f(dir + "/vm.json");
    if (!f.open(QIODevice::WriteOnly) || f.write(json()) < 0 || !f.commit())
        return fail(error, f.fileName() + ": " + f.errorString());
    return true;
}

QString Vm::path(const QString &file) const
{
    return QDir(dir).absoluteFilePath(file);
}

QList<FileRef> Vm::missing(const QStringList &dataDirs) const
{
    QList<FileRef> out;
    for (const FileRef &f : options.files(arch)) {
        if (!Engine::uses(*this, f) || Engine::replaceable(*this, f) || QFileInfo::exists(path(f.path)))
            continue;
        bool found = false;
        if (f.role == FileRef::Firmware && engine.isEmpty())
            for (const QString &d : dataDirs)
                found |= QFileInfo::exists(QDir(d).filePath(f.path));
        if (!found)
            out << f;
    }
    return out;
}

QStringList Vm::arguments() const
{
    Props n;
    n.items << Props::Item{name, {}, true};
    QStringList a{"-name", n.toString()};
    a << options.arguments();
    if (!display.isEmpty())
        a << "-display" << display;
    return a;
}

Vm Template::instantiate() const
{
    Vm v;
    v.name = name;
    v.arch = arch;
    v.summary = summary;
    v.notes = notes;
    v.family = family;
    v.templateId = id;
    v.unixzoo = unixzoo;
    v.options = options;
    v.cd = cd;
    v.engine = engine;
    v.settings = settings;
    return v;
}

QList<Template> loadTemplates(QString *error)
{
    QList<Template> out;
    for (const char *name : {":/templates/lemu.json", ":/templates/engines.json"}) {
        QFile f(QLatin1StringView{name});
        QJsonParseError pe{};
        if (!f.open(QIODevice::ReadOnly)) {
            fail(error, f.fileName() + ": " + f.errorString());
            return out;
        }
        const QJsonObject root = QJsonDocument::fromJson(f.readAll(), &pe).object();
        if (pe.error != QJsonParseError::NoError)
            fail(error, f.fileName() + ": " + pe.errorString());
        for (const QJsonValue &v : root["templates"].toArray()) {
            const QJsonObject o = v.toObject();
            out << Template{o["id"].toString(), o["name"].toString(), o["vendor"].toString(),
                            o["family"].toString(), o["arch"].toString(), o["summary"].toString(),
                            o["notes"].toString(), o["unixzoo"].toString(),
                            OptionList::fromJson(o["options"].toArray()), OptionList::fromJson(o["cd"].toArray()),
                            o["engine"].toString(), readSettings(o["settings"])};
        }
    }
    return out;
}

QList<Vm> loadLibrary(const QString &root, QStringList *errors)
{
    QList<Vm> out;
    const QDir d(root);
    for (const QString &sub : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase)) {
        if (!QFileInfo::exists(d.filePath(sub + "/vm.json")))
            continue;
        Vm v;
        QString e;
        if (v.load(d.absoluteFilePath(sub), &e))
            out << v;
        else if (errors)
            *errors << e;
    }
    QFile f(d.filePath("order.json"));
    if (f.open(QIODevice::ReadOnly)) {
        QHash<QString, int> place;
        for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array())
            place.insert(v.toString(), int(place.size()));
        const auto at = [&](const Vm &v) { return place.value(QFileInfo(v.dir).fileName(), int(place.size())); };
        std::stable_sort(out.begin(), out.end(), [&](const Vm &a, const Vm &b) { return at(a) < at(b); });
    }
    return out;
}

bool saveOrder(const QString &root, const QStringList &folders)
{
    QSaveFile f(QDir(root).filePath("order.json"));
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(QJsonArray::fromStringList(folders)).toJson()) >= 0 && f.commit();
}

QString freeFolder(const QString &root, const QString &name)
{
    static const QRegularExpression odd("[^\\w.+-]+", QRegularExpression::UseUnicodePropertiesOption);
    QString base = name.simplified().replace(odd, "-");
    while (base.startsWith('.') || base.startsWith('-'))
        base.remove(0, 1);
    while (base.endsWith('-') || base.endsWith('.'))
        base.chop(1);
    if (base.isEmpty())
        base = "vm";
    QString p = QDir(root).absoluteFilePath(base);
    for (int n = 2; QFileInfo::exists(p); ++n)
        p = QDir(root).absoluteFilePath(base + '-' + QString::number(n));
    return p;
}

QString archLabel(const QString &a)
{
    static const QHash<QString, QString> names{
        {"m68k", "Motorola 68k"}, {"sparc", "SPARC"}, {"sparc64", "SPARC64"}, {"hppa", "PA-RISC"},
        {"alpha", "Alpha"}, {"mips", "MIPS"}, {"mipsel", "MIPS (LE)"}, {"mips64", "MIPS64"},
        {"mips64el", "MIPS64 (LE)"}, {"ppc", "PowerPC"}, {"ppc64", "POWER / PowerPC64"},
        {"i386", "x86"}, {"x86_64", "x86-64"}, {"ia64", "Itanium"}, {"arm", "ARM"}};
    return names.value(a, a);
}
