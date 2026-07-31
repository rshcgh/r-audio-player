#pragma once

#include <QImage>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>

#include <functional>

class GpuBackgroundWidget final : public QOpenGLWidget, protected QOpenGLFunctions
{
public:
    explicit GpuBackgroundWidget(QWidget* parent = nullptr);

    void setFrame(const QImage& image, bool fill);
    void setFailureHandler(std::function<void()> handler);
    bool rendererReady() const;

protected:
    void initializeGL() override;
    void paintGL() override;

private:
    QImage frame;
    bool fill = true;
    bool ready = false;
    bool failureReported = false;
    std::function<void()> failureHandler;

    void reportFailure();
};
