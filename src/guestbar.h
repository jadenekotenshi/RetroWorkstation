// SPDX-License-Identifier: GPL-2.0-or-later
// The row of controls for a running guest: its drives, a picture of its
// screen, special keys and its network.
#pragma once
#include "runner.h"
#include <QPointer>
#include <QTimer>
#include <QWidget>
class QBoxLayout;
class QMenu;
class QPushButton;

// Two arrows that light up while packets come in and go out.
class TrafficLight : public QWidget {
    Q_OBJECT
public:
    explicit TrafficLight(QWidget *parent = nullptr);
    void watch(Runner *r);
    QSize sizeHint() const override;
    bool lit(bool out) const { return m_lit[out] > 0; }
protected:
    void paintEvent(QPaintEvent *) override;
private:
    void look();
    QPointer<Runner> m_runner;
    QTimer m_timer;
    quint64 m_seen[2] = {0, 0}, m_told = 0;
    int m_lit[2] = {0, 0};
};

class GuestBar : public QWidget {
    Q_OBJECT
public:
    explicit GuestBar(QWidget *parent = nullptr);
    void show(const Vm &vm, Runner *r);        // r: one that runs, or null to hide
    void fillKeys(QMenu *menu);                // for the menu bar too
signals:
    void screenshot(bool copy);                // to the clipboard, or to a file
    void aboutToAsk();                         // a menu or window needs the keyboard
private:
    void drives(const QList<Medium> &l);
    void insert(int n);
    QBoxLayout *m_rows, *m_drives;             // one row, or two with many drives
    QList<QPushButton *> m_buttons;
    QList<Medium> m_media;
    QPushButton *m_shot, *m_keys;
    TrafficLight *m_light;
    QPointer<Runner> m_runner;
    Vm m_vm;
};
