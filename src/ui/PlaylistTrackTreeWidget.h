#pragma once

#include <QTreeWidget>
#include <QString>

class PlaylistTrackTreeWidget : public QTreeWidget
{
public:
    explicit PlaylistTrackTreeWidget(QWidget* parent = nullptr);

    void setHintText(const QString& text);

protected:
    void paintEvent(QPaintEvent* event) override;
    void startDrag(Qt::DropActions supportedActions) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QString hintText;
};
