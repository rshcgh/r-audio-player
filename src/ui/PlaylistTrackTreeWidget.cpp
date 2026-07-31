#include "ui/PlaylistTrackTreeWidget.h"
#include "ui/ExactRowScroll.h"

#include <QDrag>
#include <QMimeData>
#include <QPainter>
#include <QPaintEvent>
#include <QTreeWidgetItem>
#include <QWheelEvent>

namespace
{
    QByteArray mimeDataForIds(const QVector<int>& ids)
    {
        QByteArray data;

        for (int i = 0; i < ids.size(); ++i)
        {
            if (i > 0)
            {
                data.append(',');
            }

            data.append(QByteArray::number(ids[i]));
        }

        return data;
    }
}

PlaylistTrackTreeWidget::PlaylistTrackTreeWidget(QWidget* parent)
    : QTreeWidget(parent)
{
}

void PlaylistTrackTreeWidget::setHintText(const QString& text)
{
    if (hintText == text)
    {
        return;
    }

    hintText = text;
    viewport()->update();
}

void PlaylistTrackTreeWidget::paintEvent(QPaintEvent* event)
{
    QTreeWidget::paintEvent(event);

    if (!hintText.isEmpty() && topLevelItemCount() == 0)
    {
        QPainter painter(viewport());
        QColor color = palette().color(QPalette::WindowText);
        color.setAlpha(150);
        painter.setPen(color);
        painter.drawText(viewport()->rect().adjusted(12, 0, -12, 0), Qt::AlignCenter | Qt::TextWordWrap, hintText);
    }
}

void PlaylistTrackTreeWidget::startDrag(Qt::DropActions supportedActions)
{
    QVector<int> ids;
    QVector<int> rows;

    for (QTreeWidgetItem* item : selectedItems())
    {
        if (item)
        {
            const int id = item->data(0, Qt::UserRole).toInt();
            const int row = indexOfTopLevelItem(item);

            if (!ids.contains(id))
            {
                ids << id;
            }

            if (row >= 0 && !rows.contains(row))
            {
                rows << row;
            }
        }
    }

    if (ids.isEmpty() && currentItem())
    {
        ids << currentItem()->data(0, Qt::UserRole).toInt();
        const int row = indexOfTopLevelItem(currentItem());

        if (row >= 0)
        {
            rows << row;
        }
    }

    if (ids.isEmpty())
    {
        QTreeWidget::startDrag(supportedActions);
        return;
    }

    auto* mime = new QMimeData;
    mime->setData("application/x-r-audio-player-tracks", mimeDataForIds(ids));
    mime->setData("application/x-r-audio-player-playlist-indexes", mimeDataForIds(rows));
    auto* drag = new QDrag(this);
    drag->setMimeData(mime);
    drag->exec(Qt::MoveAction | Qt::CopyAction, Qt::MoveAction);
}

void PlaylistTrackTreeWidget::wheelEvent(QWheelEvent* event)
{
    if (!ExactRowScroll::handle(this, event))
    {
        QTreeWidget::wheelEvent(event);
    }
}
