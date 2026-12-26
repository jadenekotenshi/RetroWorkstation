// SPDX-License-Identifier: GPL-2.0-or-later
#include "combos.h"
#include <QObject>
#include <QRegularExpression>

QList<Combo> combos(const Vm &vm)
{
    const auto tr = [](const char *s) { return QObject::tr(s); };
    const QString m = vm.machine();
    QList<Combo> l;
    if (vm.arch == "sparc" || vm.arch == "sparc64") {
        l << Combo{tr("Stop-A (the ok prompt; \"go\" continues)"), {"stop", "a"}, {}}
          << Combo{tr("Stop"), {"stop"}, {}};
        for (const char *k : {"Help", "Again", "Props", "Undo", "Front", "Copy", "Open", "Paste", "Find", "Cut", "Compose"})
            l << Combo{k, {QString(k).toLower()}, tr("Sun keys")};
        return l;
    }
    if (m.startsWith("next")) {
        // lemu gives the Turbo machines the later ADB keyboard, which has a power key of its own
        const bool adb = m.contains("turbo");
        l << Combo{tr("Command-` (NeXTSTEP: restart or power off, \"n\" cancels)"), {"meta_l", "grave_accent"}, {}}
          << Combo{tr("Command-Alternate-keypad * (restart at once)"), {"meta_l", "alt", "kp_multiply"}, {}}
          << Combo{tr("Power"), {adb ? "power" : "f10"}, {}};
        if (!adb)
            l << Combo{tr("Brightness up"), {"f2"}, {}} << Combo{tr("Brightness down"), {"f1"}, {}}
              << Combo{tr("Volume up"), {"f6"}, {}} << Combo{tr("Volume down"), {"f5"}, {}};
        return l;
    }
    if (m.startsWith("mac") && !m.startsWith("macxl"))
        return {{tr("Command-Option-Esc (force quit)"), {"meta_l", "alt", "esc"}, {}},
                {tr("Command-Control-Power (restart at once)"), {"meta_l", "ctrl", "power"}, {}},
                {tr("Power"), {"power"}, {}}};
    l << Combo{tr("Ctrl-Alt-Del"), {"ctrl", "alt", "delete"}, {}}
      << Combo{tr("Ctrl-Alt-Backspace (ends an X server)"), {"ctrl", "alt", "backspace"}, {}};
    if (vm.arch == "i386" || vm.arch == "x86_64")
        l << Combo{tr("Alt-Num Lock (NeXTSTEP: restart or halt)"), {"alt", "num_lock"}, {}};
    if (vm.arch.startsWith("mips"))
        l << Combo{tr("Ctrl-Shift-F12-keypad / (IRIX: restart graphics)"), {"ctrl", "shift", "f12", "kp_divide"}, {}};
    l << Combo{tr("Ctrl-Esc"), {"ctrl", "esc"}, {}} << Combo{tr("Alt-Tab"), {"alt", "tab"}, {}}
      << Combo{tr("Alt-F4"), {"alt", "f4"}, {}} << Combo{tr("Print Screen"), {"print"}, {}}
      << Combo{tr("Pause / Break"), {"pause"}, {}} << Combo{tr("Ctrl-Break"), {"ctrl", "pause"}, {}};
    for (int n = 1; n <= 12; ++n)
        l << Combo{tr("Ctrl-Alt-F%1").arg(n), {"ctrl", "alt", "f" + QString::number(n)}, tr("Ctrl-Alt-F keys")};
    return l;
}

QStringList parseKeys(const QString &text)
{
    static const QHash<QString, QString> names{
        {"control", "ctrl"}, {"option", "alt"}, {"alternate", "alt"}, {"altgr", "alt_r"}, {"cmd", "meta_l"}, {"command", "meta_l"},
        {"meta", "meta_l"}, {"win", "meta_l"}, {"windows", "meta_l"}, {"del", "delete"}, {"ins", "insert"}, {"return", "ret"},
        {"enter", "ret"}, {"escape", "esc"}, {"space", "spc"}, {"break", "pause"}, {"l1", "stop"}, {"`", "grave_accent"},
        {"~", "grave_accent"}, {"-", "minus"}, {"=", "equal"}, {"/", "slash"}, {"\\", "backslash"}, {".", "dot"}, {",", "comma"},
        {";", "semicolon"}, {"'", "apostrophe"}, {"[", "bracket_left"}, {"]", "bracket_right"}, {"pageup", "pgup"},
        {"pagedown", "pgdn"}, {"numlock", "num_lock"}, {"capslock", "caps_lock"}, {"printscreen", "print"}};
    QStringList out;
    static const QRegularExpression between("\\s*\\+\\s*|\\s+|(?<=\\w)-(?=.)");
    for (const QString &k : text.trimmed().toLower().split(between, Qt::SkipEmptyParts))
        out << names.value(k, k);
    return out;
}
