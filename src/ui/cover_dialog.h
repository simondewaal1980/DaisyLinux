#pragma once

#include <QDialog>
#include <QImage>

class QLabel;
class QSlider;

namespace daisy {

class CoverCropWidget;

/// Preview/crop dialog for covers: square crop with zoom and positioning.
class CoverDialog : public QDialog {
    Q_OBJECT
public:
    explicit CoverDialog(const QImage &source, const QString &bookTitle = QString(),
                         QWidget *parent = nullptr);

    QImage editedCover(int size = 600) const;

    double zoom() const;
    void setZoom(double zoom);
    void setPan(double horizontal, double vertical);

private slots:
    void onZoomSlider(int value);
    void onHorizontalSlider(int value);
    void onVerticalSlider(int value);
    void onCenter();

private:
    void syncSliders();

    QImage source_;
    CoverCropWidget *crop_ = nullptr;
    QSlider *zoomSlider_ = nullptr;
    QSlider *horizontalSlider_ = nullptr;
    QSlider *verticalSlider_ = nullptr;
    QLabel *zoomValueLabel_ = nullptr;
    QLabel *infoLabel_ = nullptr;
};

} // namespace daisy
