/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "referenceboard_dock.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QMouseEvent>
#include <QNativeGestureEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTouchEvent>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <klocalizedstring.h>

#include <KoCanvasBase.h>
#include <KoCanvasResourceProvider.h>
#include <KoColor.h>
#include <KoColorSpaceRegistry.h>
#include <KoFileDialog.h>
#ifdef Q_OS_IOS
#include <KoIOSFileAccess.h>
#endif

ReferenceBoardCanvas::ReferenceBoardCanvas(QWidget *parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    setMouseTracking(false);
    setMinimumSize(180, 180);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QPointF ReferenceBoardCanvas::viewToBoard(const QPointF &p) const
{
    return (p - m_pan) / m_zoom;
}

QPointF ReferenceBoardCanvas::boardToView(const QPointF &p) const
{
    return p * m_zoom + m_pan;
}

QRectF ReferenceBoardCanvas::boardToViewRect(const QRectF &r) const
{
    return QRectF(boardToView(r.topLeft()), r.size() * m_zoom);
}

int ReferenceBoardCanvas::hitTestItem(const QPointF &boardPt) const
{
    for (int i = m_items.size() - 1; i >= 0; --i) {
        if (m_items[i].boardRect().contains(boardPt)) {
            return i;
        }
    }
    return -1;
}

bool ReferenceBoardCanvas::hitTestResizeHandle(int idx, const QPointF &viewPt) const
{
    if (idx < 0 || idx >= m_items.size()) {
        return false;
    }
    const QRectF vr = boardToViewRect(m_items[idx].boardRect());
    const QRectF handle(vr.right() - 22.0, vr.bottom() - 22.0, 26.0, 26.0);
    return handle.contains(viewPt);
}

bool ReferenceBoardCanvas::sampleColorAt(const QPointF &boardPt, QColor *outColor) const
{
    const int idx = hitTestItem(boardPt);
    if (idx < 0) {
        return false;
    }
    const ReferenceItem &item = m_items[idx];
    const QImage &src = item.grayscale ? item.grayImage : item.image;
    if (src.isNull() || item.scale <= 0.0) {
        return false;
    }
    qreal lx = (boardPt.x() - item.pos.x()) / item.scale;
    qreal ly = (boardPt.y() - item.pos.y()) / item.scale;
    if (item.flipH) {
        lx = src.width() - 1.0 - lx;
    }
    const int px = qBound(0, static_cast<int>(lx), src.width() - 1);
    const int py = qBound(0, static_cast<int>(ly), src.height() - 1);
    *outColor = src.pixelColor(px, py);
    return true;
}

void ReferenceBoardCanvas::addImages(const QStringList &paths)
{
    QPointF cursor = viewToBoard(QPointF(20.0, 20.0));
    bool addedAny = false;
    for (const QString &path : paths) {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        QImage img = reader.read();
        if (img.isNull()) {
            continue;
        }
        img = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        ReferenceItem item;
        item.image = img;
        item.grayImage = img.convertToFormat(QImage::Format_Grayscale8).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const qreal targetW = qMax(140.0, width() * 0.72 / m_zoom);
        item.scale = (img.width() > 0) ? (targetW / img.width()) : 1.0;
        item.pos = cursor;
        cursor += QPointF(24.0 / m_zoom, 24.0 / m_zoom);
        m_items.append(item);
        m_selected = m_items.size() - 1;
        addedAny = true;
    }
    if (addedAny) {
        emit selectionChanged(m_selected, m_items[m_selected].opacity);
        update();
    }
}

void ReferenceBoardCanvas::flipSelectedH()
{
    if (m_selected < 0 || m_selected >= m_items.size()) {
        return;
    }
    m_items[m_selected].flipH = !m_items[m_selected].flipH;
    update();
}

void ReferenceBoardCanvas::toggleSelectedGrayscale()
{
    if (m_selected < 0 || m_selected >= m_items.size()) {
        return;
    }
    m_items[m_selected].grayscale = !m_items[m_selected].grayscale;
    update();
}

void ReferenceBoardCanvas::setSelectedOpacity(qreal opacity)
{
    if (m_selected < 0 || m_selected >= m_items.size()) {
        return;
    }
    m_items[m_selected].opacity = qBound(0.1, opacity, 1.0);
    update();
}

void ReferenceBoardCanvas::deleteSelected()
{
    if (m_selected < 0 || m_selected >= m_items.size()) {
        return;
    }
    m_items.removeAt(m_selected);
    m_selected = m_items.isEmpty() ? -1 : m_items.size() - 1;
    emit selectionChanged(m_selected, m_selected >= 0 ? m_items[m_selected].opacity : 1.0);
    update();
}

void ReferenceBoardCanvas::clearBoard()
{
    m_items.clear();
    m_selected = -1;
    m_pan = QPointF(0.0, 0.0);
    m_zoom = 1.0;
    emit selectionChanged(-1, 1.0);
    update();
}

void ReferenceBoardCanvas::zoomBy(qreal factor)
{
    const QPointF center(width() * 0.5, height() * 0.5);
    const QPointF boardCenter = viewToBoard(center);
    m_zoom = qBound(0.1, m_zoom * factor, 12.0);
    m_pan = center - boardCenter * m_zoom;
    update();
}

void ReferenceBoardCanvas::fitAll()
{
    if (m_items.isEmpty()) {
        m_pan = QPointF(0.0, 0.0);
        m_zoom = 1.0;
        update();
        return;
    }
    QRectF bounds = m_items.first().boardRect();
    for (int i = 1; i < m_items.size(); ++i) {
        bounds = bounds.united(m_items[i].boardRect());
    }
    if (bounds.width() <= 1.0 || bounds.height() <= 1.0) {
        return;
    }
    const qreal margin = 16.0;
    const qreal availW = qMax(32.0, width() - margin * 2.0);
    const qreal availH = qMax(32.0, height() - margin * 2.0);
    m_zoom = qBound(0.1, qMin(availW / bounds.width(), availH / bounds.height()), 8.0);
    m_pan = QPointF(width() * 0.5, height() * 0.5) - bounds.center() * m_zoom;
    update();
}

void ReferenceBoardCanvas::setColorPickMode(bool enabled)
{
    m_pickMode = enabled;
    setCursor(enabled ? Qt::CrossCursor : Qt::ArrowCursor);
}

void ReferenceBoardCanvas::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::Antialiasing, true);

    // PureRef-style dark neutral corkboard background
    p.fillRect(rect(), QColor(28, 28, 30));

    if (m_items.isEmpty()) {
        p.setPen(QColor(145, 145, 152));
        p.drawText(rect().adjusted(16, 16, -16, -16),
                   Qt::AlignCenter | Qt::TextWordWrap,
                   i18n("Reference Board (PureRef-style)\n\nTap '+ Photos' or '+ Files' to import reference images.\nDrag images to arrange, drag corner to resize, drag background to pan."));
        return;
    }

    for (int i = 0; i < m_items.size(); ++i) {
        const ReferenceItem &item = m_items[i];
        const QRectF vr = boardToViewRect(item.boardRect());
        if (!vr.intersects(rect())) {
            continue;
        }
        p.save();
        p.setOpacity(item.opacity);
        const QImage &img = item.grayscale ? item.grayImage : item.image;
        if (item.flipH) {
            p.translate(vr.center());
            p.scale(-1.0, 1.0);
            p.drawImage(QRectF(-vr.width() * 0.5, -vr.height() * 0.5, vr.width(), vr.height()), img);
        } else {
            p.drawImage(vr, img);
        }
        p.restore();

        if (i == m_selected) {
            p.setPen(QPen(QColor(74, 158, 255), 2.0));
            p.setBrush(Qt::NoBrush);
            p.drawRect(vr);

            // Bottom-right resize handle
            const QRectF handle(vr.right() - 16.0, vr.bottom() - 16.0, 16.0, 16.0);
            p.setBrush(QColor(74, 158, 255));
            p.setPen(Qt::NoPen);
            p.drawRoundedRect(handle, 3.0, 3.0);
        }
    }
}

void ReferenceBoardCanvas::mousePressEvent(QMouseEvent *event)
{
    const QPointF viewPt = event->position();
    const QPointF boardPt = viewToBoard(viewPt);
    m_lastMouseView = viewPt;

    if (m_pickMode) {
        QColor sampled;
        if (sampleColorAt(boardPt, &sampled)) {
            emit colorPicked(sampled);
        }
        return;
    }

    if (m_selected >= 0 && hitTestResizeHandle(m_selected, viewPt)) {
        m_dragMode = DragResizeItem;
        m_dragStartBoard = boardPt;
        m_itemStartScale = m_items[m_selected].scale;
        m_itemStartWidth = qMax(10.0, m_items[m_selected].displaySize().width());
        return;
    }

    const int hit = hitTestItem(boardPt);
    if (hit >= 0) {
        if (hit != m_items.size() - 1) {
            ReferenceItem moved = m_items.takeAt(hit);
            m_items.append(moved);
            m_selected = m_items.size() - 1;
        } else {
            m_selected = hit;
        }
        m_dragMode = DragMoveItem;
        m_dragStartBoard = boardPt;
        m_itemStartPos = m_items[m_selected].pos;
        emit selectionChanged(m_selected, m_items[m_selected].opacity);
        update();
    } else {
        m_dragMode = DragPan;
    }
}

void ReferenceBoardCanvas::mouseMoveEvent(QMouseEvent *event)
{
    const QPointF viewPt = event->position();
    const QPointF boardPt = viewToBoard(viewPt);

    if (m_pickMode && (event->buttons() & Qt::LeftButton)) {
        QColor sampled;
        if (sampleColorAt(boardPt, &sampled)) {
            emit colorPicked(sampled);
        }
        return;
    }

    if (m_dragMode == DragPan) {
        m_pan += (viewPt - m_lastMouseView);
        m_lastMouseView = viewPt;
        update();
    } else if (m_dragMode == DragMoveItem && m_selected >= 0 && m_selected < m_items.size()) {
        m_items[m_selected].pos = m_itemStartPos + (boardPt - m_dragStartBoard);
        update();
    } else if (m_dragMode == DragResizeItem && m_selected >= 0 && m_selected < m_items.size()) {
        const qreal dx = boardPt.x() - m_dragStartBoard.x();
        const qreal newW = qMax(32.0, m_itemStartWidth + dx);
        const qreal ratio = newW / m_itemStartWidth;
        m_items[m_selected].scale = qBound(0.05, m_itemStartScale * ratio, 10.0);
        update();
    }
}

void ReferenceBoardCanvas::mouseReleaseEvent(QMouseEvent *)
{
    m_dragMode = DragNone;
}

void ReferenceBoardCanvas::wheelEvent(QWheelEvent *event)
{
    const qreal factor = (event->angleDelta().y() > 0) ? 1.15 : (1.0 / 1.15);
    const QPointF viewPt = event->position();
    const QPointF boardPt = viewToBoard(viewPt);
    m_zoom = qBound(0.1, m_zoom * factor, 12.0);
    m_pan = viewPt - boardPt * m_zoom;
    update();
    event->accept();
}

bool ReferenceBoardCanvas::event(QEvent *event)
{
    if (event->type() == QEvent::NativeGesture) {
        QNativeGestureEvent *ng = static_cast<QNativeGestureEvent *>(event);
        if (ng->gestureType() == Qt::ZoomNativeGesture) {
            const qreal factor = 1.0 + ng->value();
            if (factor > 0.1 && factor < 10.0) {
                const QPointF viewPt = ng->position();
                const QPointF boardPt = viewToBoard(viewPt);
                m_zoom = qBound(0.1, m_zoom * factor, 12.0);
                m_pan = viewPt - boardPt * m_zoom;
                update();
            }
            return true;
        }
    }
    return QWidget::event(event);
}

ReferenceBoardDock::ReferenceBoardDock()
    : QDockWidget(i18nc("@title:window PureRef-style reference board docker", "Reference Board"))
{
    QWidget *root = new QWidget(this);
    QVBoxLayout *vbox = new QVBoxLayout(root);
    vbox->setContentsMargins(2, 2, 2, 2);
    vbox->setSpacing(4);

    // Row 1: + Photos (iPad Photos library), + Files, Pick Color, Fit, Zoom -, Zoom +
    QHBoxLayout *row1 = new QHBoxLayout();
    row1->setSpacing(3);
#ifdef Q_OS_IOS
    QPushButton *btnPhotos = new QPushButton(i18n("+ Photos"), root);
    btnPhotos->setToolTip(i18n("Choose reference images from the iPad Photos library"));
    row1->addWidget(btnPhotos);
#endif
    QPushButton *btnAdd = new QPushButton(i18n("+ Files"), root);
    m_btnPickColor = new QPushButton(i18n("Pick"), root);
    m_btnPickColor->setCheckable(true);
    m_btnPickColor->setToolTip(i18n("Sample colors from reference images directly into Krita's foreground color"));
    QPushButton *btnFit = new QPushButton(i18n("Fit"), root);
    QPushButton *btnZoomOut = new QPushButton(QStringLiteral("-"), root);
    QPushButton *btnZoomIn = new QPushButton(QStringLiteral("+"), root);
    btnZoomOut->setMaximumWidth(26);
    btnZoomIn->setMaximumWidth(26);

    row1->addWidget(btnAdd);
    row1->addWidget(m_btnPickColor);
    row1->addWidget(btnFit);
    row1->addWidget(btnZoomOut);
    row1->addWidget(btnZoomIn);
    vbox->addLayout(row1);

    // Row 2: Flip H, Grayscale, Delete, Opacity slider
    QHBoxLayout *row2 = new QHBoxLayout();
    row2->setSpacing(3);
    QPushButton *btnFlip = new QPushButton(i18n("Flip"), root);
    QPushButton *btnGray = new QPushButton(i18n("Gray"), root);
    QPushButton *btnDel = new QPushButton(i18n("Del"), root);
    m_opacitySlider = new QSlider(Qt::Horizontal, root);
    m_opacitySlider->setRange(10, 100);
    m_opacitySlider->setValue(100);
    m_opacitySlider->setToolTip(i18n("Selected reference image opacity"));

    row2->addWidget(btnFlip);
    row2->addWidget(btnGray);
    row2->addWidget(btnDel);
    row2->addWidget(m_opacitySlider, 1);
    vbox->addLayout(row2);

    m_board = new ReferenceBoardCanvas(root);
    vbox->addWidget(m_board, 1);

#ifdef Q_OS_IOS
    connect(btnPhotos, &QPushButton::clicked, this, &ReferenceBoardDock::slotPickPhotos);
#endif
    connect(btnAdd, &QPushButton::clicked, this, &ReferenceBoardDock::slotAddImages);
    connect(m_btnPickColor, &QPushButton::toggled, m_board, &ReferenceBoardCanvas::setColorPickMode);
    connect(btnFit, &QPushButton::clicked, m_board, &ReferenceBoardCanvas::fitAll);
    connect(btnZoomIn, &QPushButton::clicked, m_board, [this]() { m_board->zoomBy(1.25); });
    connect(btnZoomOut, &QPushButton::clicked, m_board, [this]() { m_board->zoomBy(0.8); });
    connect(btnFlip, &QPushButton::clicked, m_board, &ReferenceBoardCanvas::flipSelectedH);
    connect(btnGray, &QPushButton::clicked, m_board, &ReferenceBoardCanvas::toggleSelectedGrayscale);
    connect(btnDel, &QPushButton::clicked, m_board, &ReferenceBoardCanvas::deleteSelected);
    connect(m_opacitySlider, &QSlider::valueChanged, this, &ReferenceBoardDock::slotOpacityChanged);
    connect(m_board, &ReferenceBoardCanvas::colorPicked, this, &ReferenceBoardDock::slotColorPicked);
    connect(m_board, &ReferenceBoardCanvas::selectionChanged, this, &ReferenceBoardDock::slotSelectionChanged);

    setWidget(root);
}

void ReferenceBoardDock::setCanvas(KoCanvasBase *canvas)
{
    m_canvas = dynamic_cast<KisCanvas2 *>(canvas);
    setEnabled(true); // Keep Reference Board usable even before opening a document
}

void ReferenceBoardDock::unsetCanvas()
{
    m_canvas = nullptr;
}

void ReferenceBoardDock::slotAddImages()
{
    KoFileDialog dialog(this, KoFileDialog::OpenFiles, QStringLiteral("ReferenceBoardImages"));
    dialog.setCaption(i18nc("@title:window", "Add Reference Images"));
    dialog.setMimeTypeFilters(QStringList()
                              << QStringLiteral("image/png")
                              << QStringLiteral("image/jpeg")
                              << QStringLiteral("image/webp")
                              << QStringLiteral("image/bmp"));
    const QStringList files = dialog.filenames();
    if (!files.isEmpty()) {
        m_board->addImages(files);
    }
}

void ReferenceBoardDock::slotPickPhotos()
{
#ifdef Q_OS_IOS
    QPointer<ReferenceBoardCanvas> guard(m_board);
    KoIOSFileAccess::pickPhotosFromLibrary([guard](const QStringList &paths) {
        if (guard && !paths.isEmpty()) {
            guard->addImages(paths);
        }
    });
#else
    slotAddImages();
#endif
}

void ReferenceBoardDock::slotColorPicked(const QColor &color)
{
    if (!m_canvas || !m_canvas->resourceManager() || !color.isValid()) {
        return;
    }
    const KoColorSpace *cs = KoColorSpaceRegistry::instance()->rgb8();
    KoColor koColor(color, cs);
    m_canvas->resourceManager()->setForegroundColor(koColor);
}

void ReferenceBoardDock::slotSelectionChanged(int index, qreal opacity)
{
    m_opacitySlider->blockSignals(true);
    m_opacitySlider->setEnabled(index >= 0);
    m_opacitySlider->setValue(qBound(10, qRound(opacity * 100.0), 100));
    m_opacitySlider->blockSignals(false);
}

void ReferenceBoardDock::slotOpacityChanged(int value)
{
    m_board->setSelectedOpacity(value / 100.0);
}
