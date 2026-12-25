// SPDX-License-Identifier: GPL-2.0-or-later
#include "vm.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>

static bool fail(QString *error, const QString &text)
{
    if (error)
        *error = text;
    return false;
}

bool Vm::load(const QString &d, QString *error)
{
    QFile f(d + "/vm.json");
    if (!f.open(QIODevice::ReadOnly))
        return fail(error, f.fileName() + ": " + f.errorString());
    QJsonParseError pe;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll(), &pe).object();
    if (pe.error != QJsonParseError::NoError)
        return fail(error, f.fileName() + ": " + pe.errorString());
    if (o["version"].toInt() != 1)
        return fail(error, QObject::tr("%1: made by a newer RetroWorkstation").arg(f.fileName()));
    dir = d;
    name = o["name"].toString();
    arch = o["arch"].toString();
    summary = o["summary"].toString();
    notes = o["notes"].toString();
    family = o["family"].toString();
    templateId = o["template"].toString();
    unixzoo = o["unixzoo"].toString();
    emulator = o["emulator"].toString();
    display = o["display"].toString();
    options = OptionList::fromJson(o["options"].toArray());
    cd = OptionList::fromJson(o["cd"].toArray());
    if (name.isEmpty() || arch.isEmpty())
        return fail(error, QObject::tr("%1: no name or architecture").arg(f.fileName()));
    return true;
}

bool Vm::save(QString *error) const
{
    if (!QDir().mkpath(dir))
        return fail(error, QObject::tr("Cannot make the folder %1").arg(dir));
    QSaveFile f(dir + "/vm.json");
    const QJsonObject o{{"version", 1}, {"name", name}, {"arch", arch}, {"summary", summary},
                        {"notes", notes}, {"family", family}, {"template", templateId},
                        {"unixzoo", unixzoo}, {"emulator", emulator}, {"display", display},
                        {"options", options.toJson()}, {"cd", cd.toJson()}};
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit())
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
        if (!f.required || QFileInfo::exists(path(f.path)))
            continue;
        bool found = false;
        if (f.role == FileRef::Firmware)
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
    return v;
}

QList<Template> loadTemplates(QString *error)
{
    QList<Template> out;
    QFile f(":/templates/lemu.json");
    QJsonParseError pe{};
    if (!f.open(QIODevice::ReadOnly)) {
        fail(error, f.errorString());
        return out;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll(), &pe).object();
    if (pe.error != QJsonParseError::NoError)
        fail(error, pe.errorString());
    for (const QJsonValue &v : root["templates"].toArray()) {
        const QJsonObject o = v.toObject();
        out << Template{o["id"].toString(), o["name"].toString(), o["vendor"].toString(),
                        o["family"].toString(), o["arch"].toString(), o["summary"].toString(),
                        o["notes"].toString(), o["unixzoo"].toString(),
                        OptionList::fromJson(o["options"].toArray()), OptionList::fromJson(o["cd"].toArray())};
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
    return out;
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
