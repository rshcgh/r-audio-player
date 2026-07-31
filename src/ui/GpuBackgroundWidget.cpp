#include "ui/GpuBackgroundWidget.h"

#include <QOpenGLContext>
#include <QPainter>

#include <utility>

GpuBackgroundWidget::GpuBackgroundWidget(QWidget* parent)
    : QOpenGLWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
}

void GpuBackgroundWidget::setFrame(const QImage& image, bool fillMode)
{
    frame = image;
    fill = fillMode;
    update();
}

void GpuBackgroundWidget::setFailureHandler(std::function<void()> handler)
{
    failureHandler = std::move(handler);
}

bool GpuBackgroundWidget::rendererReady() const
{
    return ready && isValid();
}

void GpuBackgroundWidget::initializeGL()
{
    ready = context() != nullptr;

    if (ready)
    {
        initializeOpenGLFunctions();
    }

    if (!ready)
    {
        reportFailure();
        return;
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void GpuBackgroundWidget::paintGL()
{
    if (!ready || !context())
    {
        reportFailure();
        return;
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);

    if (frame.isNull())
    {
        painter.fillRect(rect(), palette().window());
        return;
    }

    if (!fill)
    {
        painter.drawImage(rect(), frame);
        return;
    }

    const QSizeF sourceSize = frame.size();
    const QSizeF targetSize = size();
    const qreal scale = qMax(targetSize.width() / qMax<qreal>(1.0, sourceSize.width()), targetSize.height() / qMax<qreal>(1.0, sourceSize.height()));
    const QSizeF scaled(sourceSize.width() * scale, sourceSize.height() * scale);
    const QRectF target((targetSize.width() - scaled.width()) * 0.5, (targetSize.height() - scaled.height()) * 0.5, scaled.width(), scaled.height());
    painter.drawImage(target, frame);
}

void GpuBackgroundWidget::reportFailure()
{
    if (failureReported)
    {
        return;
    }

    failureReported = true;
    ready = false;

    if (failureHandler)
    {
        failureHandler();
    }
}
