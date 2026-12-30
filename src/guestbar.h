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
    // With power: Pause, Reset and Turn off come first. A separate window has its own.
    explicit GuestBar(bool power = false, QWidget *parent = nullptr);
    void showPower(bool on) { m_power->setVisible(on); }
    void show(const Vm &vm, Runner *r);        // r: one that runs, or null to hide
    void fillKeys(QMenu *menu);                // for the menu bar too
signals:
    void pause();
    void reset();
    void powerOff();
    void screenshot(bool copy);                // to the clipboard, or to a file
    void aboutToAsk();                         // a menu or window needs the keyboard
private:
    void drives(const QList<Medium> &l);
    void insert(int n);
    void place(bool below);                    // the drives: many get a row of their own
    QBoxLayout *m_rows, *m_top, *m_drives;
    const int m_beside;                        // so many drives fit in the first row
    bool m_below = false;
    QWidget *m_power;
    QPushButton *m_pause, *m_reset;
    QList<QPushButton *> m_buttons;
    QList<Medium> m_media;
    QPushButton *m_shot, *m_keys;
    TrafficLight *m_light;
    QPointer<Runner> m_runner;
    Vm m_vm;
};
