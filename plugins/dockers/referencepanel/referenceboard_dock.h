/*
 *  SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef REFERENCEBOARD_DOCK_H
#define REFERENCEBOARD_DOCK_H

#include <QColor>
#include <QDockWidget>
#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QVector>
#include <QWidget>

#include <KoCanvasObserverBase.h>
#include <kis_canvas2.h>

class QPushButton;
class QSlider;

struct ReferenceItem {
    QImage image;
    QImage grayImage;
    QPointF pos;
    qreal scale {1.0};
    qreal opacity {1.0};
    bool flipH {false};
    bool grayscale {false};

    QSizeF displaySize() const {
        return QSizeF(image.width() * scale, image.height() * scale);
    }
    QRectF boardRect() const {
        return QRectF(pos, displaySize());
    }
};

class ReferenceBoardCanvas : public QWidget
{
    Q_OBJECT
public:
    explicit ReferenceBoardCanvas(QWidget *parent = nullptr);

    void addImages(const QStringList &paths);
    void flipSelectedH();
    void toggleSelectedGrayscale();
    void setSelectedOpacity(qreal opacity);
    void deleteSelected();
    void clearBoard();
    void zoomBy(qreal factor);
    void fitAll();
    void setColorPickMode(bool enabled);

Q_SIGNALS:
    void colorPicked(const QColor &color);
    void selectionChanged(int index, qreal opacity);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    bool event(QEvent *event) override;

private:
    QPointF viewToBoard(const QPointF &p) const;
    QPointF boardToView(const QPointF &p) const;
    QRectF boardToViewRect(const QRectF &r) const;
    int hitTestItem(const QPointF &boardPt) const;
    bool hitTestResizeHandle(int idx, const QPointF &viewPt) const;
    bool sampleColorAt(const QPointF &boardPt, QColor *outColor) const;

    QVector<ReferenceItem> m_items;
    int m_selected {-1};
    QPointF m_pan {0.0, 0.0};
    qreal m_zoom {1.0};
    bool m_pickMode {false};

    enum DragMode { DragNone, DragPan, DragMoveItem, DragResizeItem };
    DragMode m_dragMode {DragNone};
    QPointF m_lastMouseView;
    QPointF m_dragStartBoard;
    QPointF m_itemStartPos;
    qreal m_itemStartScale {1.0};
    qreal m_itemStartWidth {1.0};
};

class ReferenceBoardDock : public QDockWidget, public KoCanvasObserverBase
{
    Q_OBJECT
public:
    ReferenceBoardDock();
    QString observerName() override { return QStringLiteral("ReferenceBoardDock"); }
    void setCanvas(KoCanvasBase *canvas) override;
    void unsetCanvas() override;

private Q_SLOTS:
    void slotAddImages();
    void slotPickPhotos();
    void slotColorPicked(const QColor &color);
    void slotSelectionChanged(int index, qreal opacity);
    void slotOpacityChanged(int value);

private:
    QPointer<KisCanvas2> m_canvas;
    ReferenceBoardCanvas *m_board {nullptr};
    QSlider *m_opacitySlider {nullptr};
    QPushButton *m_btnPickColor {nullptr};
};

#endif // REFERENCEBOARD_DOCK_H
