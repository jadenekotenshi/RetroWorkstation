// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "runner.h"
#include "vm.h"
#include <QMainWindow>
class QLabel;
class QListWidget;
class QListWidgetItem;
class QMenu;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTabWidget;
class QTextBrowser;
class QToolBar;
class QVBoxLayout;
class GuestBar;
class GuestWindow;
class ScreenPanel;
class ScreenView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow();
    void reload(const QString &select = {});
    void select(const QString &dir);
protected:
    void closeEvent(QCloseEvent *e) override;
private:
    void showCurrent();
    void showScreen();
    void fitScreen();
    void setFull(bool on);
    void updateItem(const QString &dir);
    void newVm();
    void importScripts();
    void editVm();
    void viewVm();
    void startVm();
    void importVm();
    void exportVm();
    void pause(const QString &dir);
    void reset(const Vm &v, QWidget *parent);
    void powerOff(const Vm v, QWidget *parent);
    void syncWindow(const QString &dir);
    void undock(const QString &dir, bool own);     // false: back into the Screen tab
    void raiseWindow(const QString &dir);
    void trashVm();
    void fillMedia();
    void takePicture(bool copy, GuestWindow *window = nullptr);
    void savePicture(const QString &name, const QImage &image, bool copy, GuestWindow *window);
    void tell(const QString &html);
    void saved(const QString &path);
    void openSettings();
    Vm *current();
    Runner *runner(const QString &dir);
    QString overview(const Vm &v, Runner::State s) const;

    QList<Vm> m_vms;
    QHash<QString, Runner *> m_runners;
    QListWidget *m_list;
    QStackedWidget *m_stack;
    QLabel *m_title;
    QTabWidget *m_tabs;
    QTextBrowser *m_overview;
    QPlainTextEdit *m_notes, *m_log;
    QMenu *m_media;
    QToolBar *m_bar;
    ScreenPanel *m_screenPage;
    QHash<QString, GuestWindow *> m_windows;  // by VM folder
    QHash<QString, bool> m_own;           // moved by hand, until the VM ends
    ScreenView *m_screen;
    QLabel *m_saved;
    GuestBar *m_guest;
    QVBoxLayout *m_detail;
    QPushButton *m_full;
    bool m_fit = false;                   // size the window to the guest once
    QAction *m_start, *m_pause, *m_button, *m_reset, *m_off, *m_edit, *m_export, *m_undock, *m_open, *m_trash, *m_mediaAction, *m_shot, *m_copyShot, *m_keysAction;
};
