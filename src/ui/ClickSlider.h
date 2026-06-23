#pragma once

#include <QMouseEvent>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>

class ClickSlider : public QSlider
{
public:
    using QSlider::QSlider;

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton)
        {
            QStyleOptionSlider option;
            initStyleOption(&option);
            const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);

            if (!handle.contains(event->pos()))
            {
                const int position = orientation() == Qt::Horizontal ? event->pos().x() : height() - event->pos().y();
                const int span = orientation() == Qt::Horizontal ? width() : height();
                const int value = QStyle::sliderValueFromPosition(minimum(), maximum(), position, span);
                setSliderDown(true);
                setSliderPosition(value);
                setValue(value);
            }
        }

        QSlider::mousePressEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        QSlider::mouseReleaseEvent(event);
        setSliderDown(false);
    }
};
