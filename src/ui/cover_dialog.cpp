#include "ui/cover_dialog.h"

#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QSignalBlocker>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <functional>
#include <cmath>

namespace daisy {

/// Interactive square crop preview. Drag to pan, wheel to zoom; sliders in the
/// dialog mirror the same state for keyboard/AT users.
class CoverCropWidget : public QWidget {
public:
    explicit CoverCropWidget(const QImage &source, QWidget *parent = nullptr)
        : QWidget(parent)
        , source_(source)
    {
        setMinimumSize(320, 320);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setAccessibleName(QStringLiteral("Omslagvoorbeeld"));
        setAccessibleDescription(QStringLiteral(
            "Voorbeeld van de omslag. Sleep om te verschuiven, gebruik het muiswiel om te zoomen "
            "of gebruik de schuiven in het venster."));
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::OpenHandCursor);
    }

    double zoom() const { return zoom_; }
    double horizontal() const { return panX_; }
    double vertical() const { return panY_; }

    void setZoom(double z)
    {
        zoom_ = qBound(1.0, z, 4.0);
        clampPan();
        update();
    }

    void setPan(double h, double v)
    {
        panX_ = qBound(-1.0, h, 1.0);
        panY_ = qBound(-1.0, v, 1.0);
        clampPan();
        update();
    }

    QImage renderSquare(int size = 600) const
    {
        QImage out(size, size, QImage::Format_RGB32);
        out.fill(Qt::white);
        if (source_.isNull() || source_.width() <= 0 || source_.height() <= 0 || size <= 0)
            return out;
        const double baseScale = std::max(static_cast<double>(size) / source_.width(),
                                          static_cast<double>(size) / source_.height());
        const double scale = baseScale * zoom_;
        const double dispW = source_.width() * scale;
        const double dispH = source_.height() * scale;
        const double maxPanX = std::max(0.0, (dispW - size) / 2.0);
        const double maxPanY = std::max(0.0, (dispH - size) / 2.0);
        const double left = (size - dispW) / 2.0 + panX_ * maxPanX;
        const double top = (size - dispH) / 2.0 + panY_ * maxPanY;
        QPainter p(&out);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(QRectF(left, top, dispW, dispH), source_, QRectF(source_.rect()));
        p.end();
        return out;
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), palette().color(QPalette::Window));
        const int side = std::max(0, std::min(width(), height()) - 8);
        const QRect target((width() - side) / 2, (height() - side) / 2, side, side);
        if (!source_.isNull())
            p.drawImage(target, renderSquare(qMax(64, side)));
        else {
            p.fillRect(target, Qt::white);
            p.setPen(palette().color(QPalette::Text));
            p.drawText(target, Qt::AlignCenter, QStringLiteral("Geen afbeelding"));
        }
        p.setPen(QPen(palette().color(QPalette::Mid), 2));
        p.drawRect(target.adjusted(0, 0, -1, -1));
    }

    void mousePressEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && !source_.isNull()) {
            dragging_ = true;
            lastPos_ = event->pos();
            setCursor(Qt::ClosedHandCursor);
        }
        QWidget::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (dragging_ && !source_.isNull() && source_.width() > 0 && source_.height() > 0) {
            const QPoint delta = event->pos() - lastPos_;
            lastPos_ = event->pos();
            const int side = qMax(1, std::min(width(), height()) - 8);
            const double baseScale = std::max(static_cast<double>(side) / source_.width(),
                                              static_cast<double>(side) / source_.height());
            const double scale = baseScale * zoom_;
            const double maxPanX = std::max(1.0, (source_.width() * scale - side) / 2.0);
            const double maxPanY = std::max(1.0, (source_.height() * scale - side) / 2.0);
            panX_ = qBound(-1.0, panX_ - delta.x() / maxPanX, 1.0);
            panY_ = qBound(-1.0, panY_ - delta.y() / maxPanY, 1.0);
            update();
        }
        QWidget::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override
    {
        if (event->button() == Qt::LeftButton && dragging_) {
            dragging_ = false;
            setCursor(Qt::OpenHandCursor);
            if (onChanged)
                onChanged();
        }
        QWidget::mouseReleaseEvent(event);
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const double step = event->angleDelta().y() > 0 ? 0.1 : -0.1;
        setZoom(zoom_ + step);
        if (onChanged)
            onChanged();
        event->accept();
    }

    void keyPressEvent(QKeyEvent *event) override
    {
        bool handled = true;
        switch (event->key()) {
        case Qt::Key_Plus:
        case Qt::Key_Equal: setZoom(zoom_ + 0.1); break;
        case Qt::Key_Minus: setZoom(zoom_ - 0.1); break;
        case Qt::Key_Left: setPan(panX_ - 0.06, panY_); break;
        case Qt::Key_Right: setPan(panX_ + 0.06, panY_); break;
        case Qt::Key_Up: setPan(panX_, panY_ - 0.06); break;
        case Qt::Key_Down: setPan(panX_, panY_ + 0.06); break;
        default: handled = false; break;
        }
        if (handled && onChanged)
            onChanged();
        if (!handled)
            QWidget::keyPressEvent(event);
    }

public:
    std::function<void()> onChanged;

private:
    void clampPan()
    {
        if (source_.isNull() || source_.width() <= 0 || source_.height() <= 0)
            return;
        const double baseScale = std::max(1.0 / source_.width(), 1.0 / source_.height());
        const double scale = baseScale * zoom_;
        const bool canX = source_.width() * scale > 1.0 + 1e-9;
        const bool canY = source_.height() * scale > 1.0 + 1e-9;
        if (!canX)
            panX_ = 0.0;
        if (!canY)
            panY_ = 0.0;
    }

    QImage source_;
    double zoom_ = 1.0;
    double panX_ = 0.0;
    double panY_ = 0.0;
    bool dragging_ = false;
    QPoint lastPos_;
};

CoverDialog::CoverDialog(const QImage &source, const QString &bookTitle, QWidget *parent)
    : QDialog(parent)
    , source_(source)
{
    setObjectName(QStringLiteral("coverDialog"));
    setWindowTitle(QStringLiteral("Omslag aanpassen"));
    setModal(true);
    resize(700, 760);

    auto *layout = new QVBoxLayout(this);
    QString heading = QStringLiteral("Omslag aanpassen");
    if (!bookTitle.trimmed().isEmpty())
        heading += QStringLiteral(" voor: %1").arg(bookTitle.trimmed());
    auto *title = new QLabel(heading, this);
    title->setWordWrap(true);
    QFont f = title->font();
    f.setBold(true);
    title->setFont(f);
    layout->addWidget(title);

    infoLabel_ = new QLabel(QStringLiteral(
        "Sleep in het voorbeeld of gebruik de schuiven om de omslag te verschuiven en te zoomen. "
        "De afbeelding wordt vierkant bijgesneden en als schone lokale kopie opgeslagen (600×600). "
        "De oorspronkelijke omslag blijft herstelbaar."), this);
    infoLabel_->setWordWrap(true);
    layout->addWidget(infoLabel_);

    crop_ = new CoverCropWidget(source_, this);
    layout->addWidget(crop_, 1);

    auto *form = new QFormLayout;
    zoomSlider_ = new QSlider(Qt::Horizontal, this);
    zoomSlider_->setRange(100, 400);
    zoomSlider_->setValue(100);
    zoomSlider_->setAccessibleName(QStringLiteral("Zoom"));
    zoomValueLabel_ = new QLabel(QStringLiteral("100%"), this);
    zoomValueLabel_->setMinimumWidth(48);
    auto *zoomRow = new QHBoxLayout;
    zoomRow->addWidget(zoomSlider_, 1);
    zoomRow->addWidget(zoomValueLabel_);
    form->addRow(QStringLiteral("&Zoom:"), zoomRow);

    horizontalSlider_ = new QSlider(Qt::Horizontal, this);
    horizontalSlider_->setRange(-100, 100);
    horizontalSlider_->setValue(0);
    horizontalSlider_->setAccessibleName(QStringLiteral("Horizontale positie"));
    form->addRow(QStringLiteral("&Horizontale positie:"), horizontalSlider_);

    verticalSlider_ = new QSlider(Qt::Horizontal, this);
    verticalSlider_->setRange(-100, 100);
    verticalSlider_->setValue(0);
    verticalSlider_->setAccessibleName(QStringLiteral("Verticale positie"));
    form->addRow(QStringLiteral("&Verticale positie:"), verticalSlider_);

    auto *centerButton = new QPushButton(QStringLiteral("Centreren"), this);
    centerButton->setAccessibleName(QStringLiteral("Omslag centreren en zoom op 100% zetten"));
    form->addRow(QString(), centerButton);
    layout->addLayout(form);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    if (QPushButton *save = buttons->button(QDialogButtonBox::Ok)) {
        save->setText(QStringLiteral("Opslaan"));
        save->setAccessibleName(QStringLiteral("Omslag opslaan"));
        save->setDefault(true);
    }
    if (QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel)) {
        cancel->setText(QStringLiteral("Annuleren"));
        cancel->setAccessibleName(QStringLiteral("Omslag niet opslaan"));
    }
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);

    connect(zoomSlider_, &QSlider::valueChanged, this, &CoverDialog::onZoomSlider);
    connect(horizontalSlider_, &QSlider::valueChanged, this, &CoverDialog::onHorizontalSlider);
    connect(verticalSlider_, &QSlider::valueChanged, this, &CoverDialog::onVerticalSlider);
    connect(centerButton, &QPushButton::clicked, this, &CoverDialog::onCenter);
    crop_->onChanged = [this]() { syncSliders(); };
    syncSliders();
}

QImage CoverDialog::editedCover(int size) const
{
    return crop_->renderSquare(size);
}

double CoverDialog::zoom() const
{
    return crop_->zoom();
}

void CoverDialog::setZoom(double zoom)
{
    crop_->setZoom(zoom);
    syncSliders();
}

void CoverDialog::setPan(double horizontal, double vertical)
{
    crop_->setPan(horizontal, vertical);
    syncSliders();
}

void CoverDialog::syncSliders()
{
    QSignalBlocker b1(zoomSlider_);
    QSignalBlocker b2(horizontalSlider_);
    QSignalBlocker b3(verticalSlider_);
    zoomSlider_->setValue(static_cast<int>(std::lround(crop_->zoom() * 100.0)));
    horizontalSlider_->setValue(static_cast<int>(std::lround(crop_->horizontal() * 100.0)));
    verticalSlider_->setValue(static_cast<int>(std::lround(crop_->vertical() * 100.0)));
    zoomValueLabel_->setText(QStringLiteral("%1%").arg(zoomSlider_->value()));
    zoomValueLabel_->setAccessibleName(QStringLiteral("Zoom %1 procent").arg(zoomSlider_->value()));
}

void CoverDialog::onZoomSlider(int value)
{
    crop_->setZoom(value / 100.0);
    zoomValueLabel_->setText(QStringLiteral("%1%").arg(value));
    zoomValueLabel_->setAccessibleName(QStringLiteral("Zoom %1 procent").arg(value));
}

void CoverDialog::onHorizontalSlider(int value)
{
    crop_->setPan(value / 100.0, crop_->vertical());
}

void CoverDialog::onVerticalSlider(int value)
{
    crop_->setPan(crop_->horizontal(), value / 100.0);
}

void CoverDialog::onCenter()
{
    crop_->setZoom(1.0);
    crop_->setPan(0.0, 0.0);
    syncSliders();
}

} // namespace daisy
