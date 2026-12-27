// SPDX-License-Identifier: GPL-2.0-or-later
#include "mainwindow.h"
#include "ui.h"
#include <QApplication>
#include <QDir>
#include <QLockFile>
#include <QMessageBox>
#include <QStandardPaths>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setOrganizationName("RetroWorkstation");
    app.setApplicationName("RetroWorkstation");
    app.setApplicationVersion(RW_VERSION);
#ifdef Q_OS_MACOS
    // Finder starts programs with a short PATH that lacks Homebrew and MacPorts.
    QByteArrayList path = qgetenv("PATH").split(':');
    for (const char *p : {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin"})
        if (!path.contains(p) && QDir(p).exists())
            path << p;
    qputenv("PATH", path.join(':'));
#else
    // The Mac app has its own icon. On Linux it is there once installed.
    const QString id = "io.github.jadenekotenshi.RetroWorkstation";
    app.setDesktopFileName(id);
    app.setWindowIcon(QIcon::fromTheme(id, archIcon("sparc")));
#endif
    // Each VM's control socket has room for one RetroWorkstation.
    const QString data = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(data);
    QLockFile lock(data + "/lock");
    lock.setStaleLockTime(0);
    if (!lock.tryLock(200)) {
        QMessageBox::information(nullptr, "RetroWorkstation", QObject::tr("RetroWorkstation is already open."));
        return 1;
    }
    MainWindow w;
    w.show();
    return app.exec();
}
