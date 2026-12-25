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
    app.setWindowIcon(archIcon("sparc"));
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
