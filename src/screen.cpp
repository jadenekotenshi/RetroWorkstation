// SPDX-License-Identifier: GPL-2.0-or-later
#include "screen.h"
#include "keymap.h"
#ifdef Q_OS_MACOS
#include "screen_mac.h"
#endif
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QtEndian>

namespace {
enum Encoding { Raw = 0, CopyRect = 1, RichCursor = -239, DesktopSize = -223, PointerType = -257, ExtKeys = -258 };
constexpr int LeftCtrl = 0x1d, RightCtrl = 0x9d, LeftAlt = 0x38, RightAlt = 0xb8;

QByteArray be16(quint16 v) { QByteArray b(2, 0); qToBigEndian(v, b.data()); return b; }
QByteArray be32(quint32 v) { QByteArray b(4, 0); qToBigEndian(v, b.data()); return b; }

// lemu's text consoles go by the character; for keys without one, X's names.
quint32 symbol(int qnum, quint32 c)
{
    switch (qnum) {
    case 0x01: return 0xff1b;
    case 0x0e: return 0xff08;
    case 0x0f: return 0xff09;
    case 0x1c: return 0xff0d;
    case 0x9c: return 0xff8d;
    case LeftCtrl: return 0xffe3;
    case RightCtrl: return 0xffe4;
    case LeftAlt: return 0xffe9;
    case RightAlt: return 0xffea;
    case 0x2a: return 0xffe1;
    case 0x36: return 0xffe2;
    case 0x3a: return 0xffe5;
    case 0xdb: return 0xffeb;
    case 0xdc: return 0xffec;
    }
    return c < 0xe000 ? c : 0;                  // Apple's arrows and function keys are above
}

int qnumOf(const QKeyEvent *e)
{
#ifdef Q_OS_MACOS
    const quint32 n = e->nativeVirtualKey();
    return n < 256 ? macKeys[n] : 0;
#elif defined(Q_OS_WIN)
    return windowsKey(e->nativeScanCode());
#else
    const quint32 n = e->nativeScanCode();      // X11 and Wayland add 8
    return n >= 8 && n < 264 ? linuxKeys[n - 8] : 0;
#endif
}
}

ScreenView::ScreenView(QWidget *parent) : QWidget(parent)
{
    setFocusPolicy(Qt::ClickFocus);
    setMouseTracking(true);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setMinimumSize(320, 200);
    m_retry.setInterval(200);
    connect(&m_retry, &QTimer::timeout, this, &ScreenView::connectNow);
    m_awake.setInterval(150);
    connect(&m_awake, &QTimer::timeout, this, &ScreenView::stayAwake);
    m_awake.start();
    connect(&m_socket, &LocalSocket::connected, this, [this] { m_retry.stop(); });
    connect(&m_socket, &LocalSocket::readyRead, this, &ScreenView::read);
    connect(&m_socket, &LocalSocket::disconnected, this, [this] {
        release();
        reset();
        if (!m_name.isEmpty())
            m_retry.start();                    // the one who opened us knows whether the VM is gone
    });
}

ScreenView::~ScreenView()
{
    m_socket.disconnect(this);
    release();
}

void ScreenView::open(const QString &socket)
{
    if (socket == m_name)
        return;
    release();
    m_name = socket;
    m_socket.abort();
    reset();
    m_image = {};
    m_retry.stop();
    if (!m_name.isEmpty()) {
        m_retry.start();
        connectNow();
    }
    update();
}

void ScreenView::reset()
{
    m_step = Version;
    m_need = 12;
    m_rects = 0;
    m_absolute = m_extKeys = m_hasShape = false;
    m_buttons = 0;
    updateCursor();
}

void ScreenView::connectNow()
{
    if (m_socket.state() == LocalSocket::UnconnectedState)
        m_socket.connectToServer(m_name);
}

void ScreenView::read()
{
    while (m_socket.bytesAvailable() >= m_need && step()) { }
}

void ScreenView::ask(bool all)
{
    m_socket.write(QByteArray(1, 3) + QByteArray(1, all ? 0 : 1) + be32(0) + be16(quint16(m_image.width())) +
                   be16(quint16(m_image.height())));
}

// lemu looks for changes less and less often, down to every 3 seconds, while
// nothing happens; any key puts it back to 30 times a second. This one is "let go"
// without having been pressed, which lemu keeps from the guest.
void ScreenView::stayAwake()
{
    if (m_extKeys && m_step >= Message && isVisible() && !window()->isMinimized())
        m_socket.write(QByteArray(1, char(255)) + QByteArray(1, 0) + be16(0) + be32(0xff13) + be32(0));
}

// Handles what m_need bytes hold and says what comes next.
bool ScreenView::step()
{
    const auto next = [this](Step s, qint64 need) {
        m_step = s;
        m_need = need;
        return true;
    };
    const auto u16 = [](const QByteArray &b, int at) { return qFromBigEndian<quint16>(b.constData() + at); };
    const auto u32 = [](const QByteArray &b, int at) { return qFromBigEndian<quint32>(b.constData() + at); };
    switch (m_step) {
    case Version:
        m_socket.read(12);
        m_socket.write("RFB 003.008\n");
        return next(Security, 1);
    case Security: {
        const int n = quint8(m_socket.peek(1).at(0));
        if (m_socket.bytesAvailable() < 1 + n)
            return next(Security, 1 + n);
        if (!m_socket.read(1 + n).mid(1).contains(char(1))) {
            m_socket.abort();                   // wants a password: not the server we started
            return false;
        }
        m_socket.write(QByteArray(1, 1));
        return next(Result, 4);
    }
    case Result:
        if (u32(m_socket.read(4), 0)) {
            m_socket.abort();
            return false;
        }
        m_socket.write(QByteArray(1, 1));       // others may look too
        return next(Init, 24);
    case Init: {
        const QByteArray b = m_socket.read(24);
        m_image = QImage(u16(b, 0), u16(b, 2), QImage::Format_RGB32);
        m_image.fill(Qt::black);
        // 32 bits, as QImage has them
        QByteArray f(4, 0);
        f += QByteArray::fromHex("2018") + QByteArray(1, Q_BYTE_ORDER == Q_BIG_ENDIAN) + QByteArray::fromHex("01") +
             be16(255) + be16(255) + be16(255) + QByteArray::fromHex("100800") + QByteArray(3, 0);
        m_socket.write(f);
        const QList<qint32> can{CopyRect, Raw, DesktopSize, PointerType, ExtKeys, RichCursor};
        QByteArray e = QByteArray(1, 2) + QByteArray(1, 0) + be16(quint16(can.size()));
        for (qint32 c : can)
            e += be32(quint32(c));
        m_socket.write(e);
        ask(true);
        emit resized();
        update();
        return next(Name, u32(b, 20));
    }
    case Name:
        m_socket.read(m_need);
        return next(Message, 1);
    case Message:
        switch (m_socket.peek(1).at(0)) {
        case 0: return next(Rects, 4);
        case 1: {                               // colours, which we did not ask for
            const QByteArray b = m_socket.peek(6);
            return b.size() < 6 ? next(Message, 6) : next(Skip, 6 + 6 * u16(b, 4));
        }
        case 2:
            m_socket.read(1);
            QApplication::beep();
            return next(Message, 1);
        case 3: {
            const QByteArray b = m_socket.peek(8);
            return b.size() < 8 ? next(Message, 8) : next(Skip, 8 + qAbs(qint64(qint32(u32(b, 4)))));
        }
        default:
            qWarning("Unknown message from lemu's VNC server");
            m_socket.abort();
            return false;
        }
    case Skip:
        m_socket.read(m_need);
        return next(Message, 1);
    case Rects:
        m_rects = u16(m_socket.read(4), 2);
        return m_rects ? next(Rect, 12) : next(Message, 1);
    case Rect: {
        const QByteArray b = m_socket.peek(12);
        m_x = u16(b, 0);
        m_y = u16(b, 2);
        m_w = u16(b, 4);
        m_h = u16(b, 6);
        m_encoding = qint32(u32(b, 8));
        qint64 size = 12;
        if (m_encoding == Raw)
            size += qint64(m_w) * m_h * 4;
        else if (m_encoding == CopyRect)
            size += 4;
        else if (m_encoding == RichCursor)
            size += qint64(m_w) * m_h * 4 + (m_w + 7) / 8 * m_h;
        if (m_socket.bytesAvailable() < size)
            return next(Rect, size);
        m_socket.read(12);
        if (!drawRect()) {
            m_socket.abort();
            return false;
        }
        if (--m_rects)
            return next(Rect, 12);
        ask(m_whole);
        m_whole = false;
        return next(Message, 1);
    }
    }
    return false;
}

bool ScreenView::drawRect()
{
    const QRect r(m_x, m_y, m_w, m_h);
    switch (m_encoding) {
    case Raw: {
        const QByteArray b = m_socket.read(qint64(m_w) * m_h * 4);
        if (!m_image.rect().contains(r))
            return r.isEmpty();
        for (int y = 0; y < m_h; ++y)
            memcpy(m_image.scanLine(m_y + y) + m_x * 4, b.constData() + qsizetype(y) * m_w * 4, size_t(m_w) * 4);
        break;
    }
    case CopyRect: {
        const QByteArray b = m_socket.read(4);
        const QRect from(qFromBigEndian<quint16>(b.constData()), qFromBigEndian<quint16>(b.constData() + 2), m_w, m_h);
        if (!m_image.rect().contains(r) || !m_image.rect().contains(from))
            return false;
        const QImage part = m_image.copy(from);
        for (int y = 0; y < m_h; ++y)
            memcpy(m_image.scanLine(m_y + y) + m_x * 4, part.constScanLine(y), size_t(m_w) * 4);
        break;
    }
    case DesktopSize:
        m_image = QImage(m_w, m_h, QImage::Format_RGB32);
        m_image.fill(Qt::black);
        m_whole = true;                         // or lemu waits for the guest to change something
        emit resized();
        update();
        return true;
    case PointerType:
        if (m_absolute != bool(m_x)) {
            release();                          // the mouse is taken in another way now
            m_absolute = m_x;
            updateCursor();
            emit capturedChanged();
        }
        return true;
    case ExtKeys:
        m_extKeys = true;
        return true;
    case RichCursor: {
        const QByteArray pixels = m_socket.read(qint64(m_w) * m_h * 4), mask = m_socket.read((m_w + 7) / 8 * m_h);
        QImage i(m_w, m_h, QImage::Format_ARGB32);
        for (int y = 0; y < m_h; ++y)
            for (int x = 0; x < m_w; ++x) {
                const bool on = mask.at(y * ((m_w + 7) / 8) + x / 8) & (0x80 >> (x % 8));
                quint32 p;
                memcpy(&p, pixels.constData() + (qsizetype(y) * m_w + x) * 4, 4);
                i.setPixel(x, y, on ? p | 0xff000000 : 0);
            }
        m_hasShape = m_w && m_h;
        if (m_hasShape)
            m_shape = QCursor(QPixmap::fromImage(i), m_x, m_y);
        updateCursor();
        emit capturedChanged();
        return true;
    }
    default:
        return false;                           // cannot tell where the next one starts
    }
    const QRectF t = target();
    const double s = t.width() / m_image.width();
    update(QRectF(t.x() + m_x * s, t.y() + m_y * s, m_w * s, m_h * s).toAlignedRect().adjusted(-2, -2, 2, 2));
    return true;
}

// ---- drawing

QSize ScreenView::sizeHint() const { return m_image.isNull() ? QSize(640, 480) : m_image.size(); }

QRectF ScreenView::target() const
{
    if (m_image.isNull())
        return QWidget::rect();
    double s = qMin(double(width()) / m_image.width(), double(height()) / m_image.height());
    if (!m_enlarge)
        s = qMin(s, 1.0);
    const QSizeF z = QSizeF(m_image.size()) * s;
    return QRectF(QPointF(qRound((width() - z.width()) / 2), qRound((height() - z.height()) / 2)), z);
}

QPoint ScreenView::toGuest(const QPointF &p) const
{
    const QRectF t = target();
    const double s = t.width() / qMax(1, m_image.width());
    return {qBound(0, int((p.x() - t.x()) / s), qMax(0, m_image.width() - 1)),
            qBound(0, int((p.y() - t.y()) / s), qMax(0, m_image.height() - 1))};
}

void ScreenView::setEnlarge(bool on)
{
    m_enlarge = on;
    update();
}

void ScreenView::paintEvent(QPaintEvent *e)
{
    QPainter p(this);
    p.fillRect(e->rect(), Qt::black);
    if (m_image.isNull()) {
        p.setPen(Qt::gray);
        p.drawText(QWidget::rect(), Qt::AlignCenter, m_name.isEmpty() ? QString() : tr("Waiting for the screen..."));
        return;
    }
    const QRectF t = target();
    p.setClipRect(e->rect());
    p.setRenderHint(QPainter::SmoothPixmapTransform, t.width() != m_image.width());
    p.drawImage(t, m_image);
}

void ScreenView::updateCursor()
{
    // With a relative mouse the guest has its own pointer: hide ours while captured.
    setCursor(m_absolute ? (m_hasShape ? m_shape : QCursor(Qt::BlankCursor))
                         : m_captured ? QCursor(Qt::BlankCursor) : QCursor(Qt::ArrowCursor));
}

// ---- keyboard and mouse

void ScreenView::capture()
{
    if (m_captured || m_step < Message)
        return;
    m_captured = true;
    m_chord = false;
    updateCursor();
#ifdef Q_OS_MACOS
    if (QGuiApplication::platformName() == "cocoa")
        m_monitor = macCapture([this](int code, unsigned c, bool down) { key(code < 256 ? macKeys[code] : 0, c, down); },
                           m_absolute ? std::function<void(int, int)>() : [this](int dx, int dy) { moveBy(dx, dy); });
#else
    grabKeyboard();
    if (!m_absolute)
        QCursor::setPos(mapToGlobal(QWidget::rect().center()));
#endif
    emit capturedChanged();
}

void ScreenView::release()
{
    if (!m_captured)
        return;
    m_captured = false;
    const QSet<int> held = m_down;              // or the guest would think they still are
    for (int k : held)
        key(k, 0, false);
    m_down.clear();
    if (m_buttons) {
        m_buttons = 0;
        pointer();
    }
#ifdef Q_OS_MACOS
    macRelease(m_monitor);
    m_monitor = nullptr;
#else
    releaseKeyboard();
#endif
    updateCursor();
    emit capturedChanged();
}

void ScreenView::key(int qnum, quint32 sym, bool down)
{
    if (!qnum || m_step < Message || (!down && !m_down.contains(qnum)))
        return;
    down ? (void)m_down.insert(qnum) : (void)m_down.remove(qnum);
    if (m_extKeys)
        m_socket.write(QByteArray(1, char(255)) + QByteArray(1, 0) + be16(down) + be32(symbol(qnum, sym)) + be32(quint32(qnum)));
    else
        m_socket.write(QByteArray(1, 4) + QByteArray(1, down) + be16(0) + be32(symbol(qnum, sym)));
    // Control and Alt pressed and let go, with nothing in between, gives them back.
    const auto held = [this](int a, int b) { return m_down.contains(a) || m_down.contains(b); };
    const bool modifier = qnum == LeftCtrl || qnum == RightCtrl || qnum == LeftAlt || qnum == RightAlt;
    if (down)
        m_chord = modifier && held(LeftCtrl, RightCtrl) && held(LeftAlt, RightAlt);
    else if (m_chord && modifier) {
        m_chord = false;
        if (m_captured)
            release();
    }
}

void ScreenView::showConsole(int n)
{
    for (int k : {LeftCtrl, LeftAlt, 1 + n})
        key(k, k == 1 + n ? quint32('0' + n) : 0, true);
    for (int k : {1 + n, LeftAlt, LeftCtrl}) {
        m_chord = false;
        key(k, 0, false);
    }
    if (m_step >= Message)
        ask(true);
}

void ScreenView::pointer()
{
    if (m_step < Message)
        return;
    const QPoint p = m_absolute ? m_at : QPoint(0x7fff, 0x7fff);
    m_socket.write(QByteArray(1, 5) + QByteArray(1, char(m_buttons | m_wheel)) + be16(quint16(p.x())) + be16(quint16(p.y())));
}

void ScreenView::moveBy(int dx, int dy)
{
    if (m_step < Message || m_absolute)
        return;
    const auto part = [](int d) { return quint16(0x7fff + qBound(-0x7fff, d, 0x7fff)); };
    m_socket.write(QByteArray(1, 5) + QByteArray(1, char(m_buttons)) + be16(part(dx)) + be16(part(dy)));
}

static int buttonBit(Qt::MouseButton b)
{
    return b == Qt::LeftButton ? 1 : b == Qt::MiddleButton ? 2 : b == Qt::RightButton ? 4 : 0;
}

void ScreenView::mousePressEvent(QMouseEvent *e)
{
    const bool was = m_captured;
    if (!was)
        capture();
    if (!was && !m_absolute)
        return;                                 // this click only takes the mouse
    m_at = toGuest(e->position());
    m_buttons |= buttonBit(e->button());
    pointer();
}

void ScreenView::mouseReleaseEvent(QMouseEvent *e)
{
    const int b = buttonBit(e->button());
    if (!(m_buttons & b))
        return;
    m_at = toGuest(e->position());
    m_buttons &= ~b;
    pointer();
}

void ScreenView::mouseMoveEvent(QMouseEvent *e)
{
    if (m_absolute) {
        m_at = toGuest(e->position());
        pointer();
        return;
    }
#ifndef Q_OS_MACOS
    if (!m_captured)
        return;
    const QPoint d = e->position().toPoint() - QWidget::rect().center();
    if (d.isNull())
        return;                                 // our own setPos
    moveBy(d.x(), d.y());
    QCursor::setPos(mapToGlobal(QWidget::rect().center()));
#endif
}

void ScreenView::wheelEvent(QWheelEvent *e)
{
    if (!m_captured && !m_absolute)
        return;
    m_turn += e->angleDelta().y();
    for (; qAbs(m_turn) >= 120; m_turn += m_turn > 0 ? -120 : 120) {
        m_wheel = m_turn > 0 ? 8 : 16;
        pointer();
        m_wheel = 0;
        pointer();
    }
}

bool ScreenView::event(QEvent *e)
{
    // no shortcuts, and Tab is a key like any other
    if (m_captured && e->type() == QEvent::ShortcutOverride) {
        e->accept();
        return true;
    }
    if (m_captured && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
        auto *k = static_cast<QKeyEvent *>(e);
        e->type() == QEvent::KeyPress ? keyPressEvent(k) : keyReleaseEvent(k);
        return true;
    }
    if (e->type() == QEvent::WindowDeactivate)
        release();
    return QWidget::event(e);
}

void ScreenView::keyPressEvent(QKeyEvent *e)
{
    if (m_captured && !m_monitor)               // the monitor has seen it already
        key(qnumOf(e), e->text().isEmpty() ? 0 : e->text().at(0).unicode(), true);
}

void ScreenView::keyReleaseEvent(QKeyEvent *e)
{
    if (m_captured && !m_monitor && !e->isAutoRepeat())
        key(qnumOf(e), 0, false);
}

void ScreenView::focusOutEvent(QFocusEvent *e)
{
    release();
    QWidget::focusOutEvent(e);
}

void ScreenView::hideEvent(QHideEvent *e)
{
    release();
    QWidget::hideEvent(e);
}
