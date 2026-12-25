// SPDX-License-Identifier: GPL-2.0-or-later
// A guest's screen, keyboard and mouse, over lemu's VNC server on a local socket.
#pragma once
#include <QImage>
#include <QLocalSocket>
#include <QSet>
#include <QTimer>
#include <QWidget>

class ScreenView : public QWidget {
    Q_OBJECT
public:
    explicit ScreenView(QWidget *parent = nullptr);
    ~ScreenView() override;
    void open(const QString &socket);     // empty: close; the one shown already: nothing
    QString socketName() const { return m_name; }
    const QImage &image() const { return m_image; }
    bool captured() const { return m_captured; }
    bool absolute() const { return m_absolute; }
    bool pointerHidden() const { return m_hasShape && !m_absolute; }  // the card draws it, and VNC does not say where
    void release();                       // give keyboard and mouse back
    void setEnlarge(bool on);             // beyond the guest's own size
    void showConsole(int n);              // 1: the screen, then lemu's text consoles
    void key(int qnum, quint32 sym, bool down);
    void moveBy(int dx, int dy);
    QSize sizeHint() const override;

signals:
    void resized();                       // the guest's screen has another size
    void capturedChanged();

protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;
    void focusOutEvent(QFocusEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private:
    enum Step { Version, Security, Result, Init, Name, Message, Rects, Rect, Skip };
    void connectNow();
    void reset();
    void read();
    bool step();                          // false: needs more data
    bool drawRect();
    void ask(bool all);
    void stayAwake();
    void capture();
    void pointer();                       // sends buttons and position
    void updateCursor();
    QRectF target() const;                // where the picture is drawn
    QPoint toGuest(const QPointF &p) const;

    QString m_name;
    QLocalSocket m_socket;
    QTimer m_retry, m_awake;
    QImage m_image;
    Step m_step = Version;
    qint64 m_need = 0;
    int m_rects = 0;
    quint16 m_x = 0, m_y = 0, m_w = 0, m_h = 0;
    qint32 m_encoding = 0;
    bool m_captured = false, m_absolute = false, m_extKeys = false, m_enlarge = false, m_whole = false;
    bool m_hasShape = false, m_chord = false;
    QCursor m_shape;
    int m_buttons = 0, m_wheel = 0, m_turn = 0;
    QPoint m_at;
    QSet<int> m_down;
    void *m_monitor = nullptr;            // macOS: see screen_mac.mm
};
