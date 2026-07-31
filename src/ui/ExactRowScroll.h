#pragma once

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QScrollBar>
#include <QWheelEvent>

namespace ExactRowScroll
{
inline bool handle(QAbstractItemView* view, QWheelEvent* event)
{
    if (!view || !event || !view->verticalScrollBar())
    {
        return false;
    }

    QScrollBar* bar = view->verticalScrollBar();
    int rows = 0;
    const QPoint pixels = event->pixelDelta();
    const QModelIndex top = view->indexAt(QPoint(1, 1));
    const int rowHeight = top.isValid() ? qMax(1, view->visualRect(top).height()) : qMax(1, view->fontMetrics().height() + 8);

    if (!pixels.isNull() && pixels.y() != 0)
    {
        const int accumulated = view->property("exactPixelWheelRemainder").toInt() + pixels.y();
        rows = accumulated / rowHeight;
        view->setProperty("exactPixelWheelRemainder", accumulated % rowHeight);
    }
    else
    {
        const int delta = event->angleDelta().y();

        if (delta == 0)
        {
            return false;
        }

        const int accumulated = view->property("exactAngleWheelRemainder").toInt() + delta;
        const int notches = accumulated / 120;
        view->setProperty("exactAngleWheelRemainder", accumulated % 120);
        rows = notches * qMax(1, QApplication::wheelScrollLines());
    }

    const int visibleRows = qMax(1, view->viewport()->height() / rowHeight);
    rows = qBound(-visibleRows, rows, visibleRows);

    if (rows == 0)
    {
        event->accept();
        return true;
    }

    bar->setValue(qBound(bar->minimum(), bar->value() - rows, bar->maximum()));
    event->accept();
    return true;
}

inline bool handlePixels(QAbstractScrollArea* area, QWheelEvent* event, int step)
{
    if (!area || !event || !area->verticalScrollBar())
    {
        return false;
    }

    step = qMax(1, step);
    int pixelsToMove = 0;
    const QPoint pixels = event->pixelDelta();

    if (!pixels.isNull() && pixels.y() != 0)
    {
        const int accumulated = area->property("exactPixelWheelRemainder").toInt() + pixels.y();
        const int rows = accumulated / step;
        area->setProperty("exactPixelWheelRemainder", accumulated % step);
        pixelsToMove = rows * step;
    }
    else
    {
        const int delta = event->angleDelta().y();

        if (delta == 0)
        {
            return false;
        }

        const int accumulated = area->property("exactAngleWheelRemainder").toInt() + delta;
        const int notches = accumulated / 120;
        area->setProperty("exactAngleWheelRemainder", accumulated % 120);
        pixelsToMove = notches * step;
    }

    if (pixelsToMove != 0)
    {
        QScrollBar* bar = area->verticalScrollBar();
        bar->setValue(qBound(bar->minimum(), bar->value() - pixelsToMove, bar->maximum()));
    }

    event->accept();
    return true;
}
}
