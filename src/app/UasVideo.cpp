#include "UasVideo.h"
#include "Product.h"

#include <QDateTime>
#include <QDir>
#include <QHBoxLayout>
#include <QLabel>
#include <QMediaPlayer>
#include <QPainter>
#include <QPainterPath>
#include <QPlaybackOptions>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>
#include <QVideoFrame>
#include <QVideoSink>

#include <QFontMetricsF>
#include <QRegularExpression>

#include <algorithm>
#include <chrono>
#include <cmath>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {

namespace {

bool isLive(const QUrl& url) {
    const QString s = url.scheme().toLower();
    return !s.isEmpty() && s != QStringLiteral("file") && s != QStringLiteral("qrc");
}

void outlined(QPainter& p, const QPointF& at, const QString& text) {
    QPainterPath path;
    path.addText(at, p.font(), text);
    p.setPen(QPen(QColor(0, 0, 0, 200), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawPath(path);
}

}

VideoView::VideoView(QWidget* parent) : QWidget(parent) {
    setMinimumSize(240, 135);
    setAttribute(Qt::WA_OpaquePaintEvent);
}

void VideoView::setFrame(const QImage& frame) {
    frame_ = frame;
    update();
}

void VideoView::clearFrame() {
    frame_ = QImage();
    update();
}

void VideoView::setOverlay(const QStringList& topLeft, const QStringList& bottomLeft) {
    if (topLeft == topLeft_ && bottomLeft == bottomLeft_) {
        return;
    }
    topLeft_ = topLeft;
    bottomLeft_ = bottomLeft;
    update();
}

void VideoView::setStatus(const QString& text) {
    if (text == status_) {
        return;
    }
    status_ = text;
    update();
}

void VideoView::setReticle(bool on) {
    if (on == reticle_) {
        return;
    }
    reticle_ = on;
    update();
}

void VideoView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    paint(p, rect());
}

QImage VideoView::composed() const {
    if (frame_.isNull()) {
        return {};
    }
    QImage out(frame_.size(), QImage::Format_ARGB32_Premultiplied);
    QPainter p(&out);
    paint(p, out.rect());
    return out;
}

void VideoView::paint(QPainter& p, const QRect& area) const {
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.fillRect(area, Qt::black);
    QRectF picture = area;
    if (!frame_.isNull()) {
        const QSizeF size = QSizeF(frame_.size()).scaled(area.size(), Qt::KeepAspectRatio);
        picture = QRectF(area.x() + (area.width() - size.width()) / 2.0, area.y() + (area.height() - size.height()) / 2.0,
                         size.width(), size.height());
        p.drawImage(picture, frame_);
    }
    if (!frame_.isNull() && reticle_) {
        const QPointF c = picture.center();
        const double arm = std::max(10.0, std::min(picture.width(), picture.height()) / 14.0);
        const double gap = arm / 3.0;
        for (const auto& [a, b] : {std::pair{QPointF(c.x() - gap - arm, c.y()), QPointF(c.x() - gap, c.y())},
                                   std::pair{QPointF(c.x() + gap, c.y()), QPointF(c.x() + gap + arm, c.y())},
                                   std::pair{QPointF(c.x(), c.y() - gap - arm), QPointF(c.x(), c.y() - gap)},
                                   std::pair{QPointF(c.x(), c.y() + gap), QPointF(c.x(), c.y() + gap + arm)}}) {
            p.setPen(QPen(QColor(0, 0, 0, 200), 4.0, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(a, b);
            p.setPen(QPen(Qt::white, 2.0, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(a, b);
        }
        p.setPen(QPen(Qt::white, 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, 2.0, 2.0);
    }
    const double scale = std::clamp(picture.height() / 360.0, 0.8, 2.0);
    QFont font = theme::mono(12);
    font.setPixelSize(static_cast<int>(std::lround(13 * scale)));
    p.setFont(font);
    const double line = QFontMetricsF(font).height();
    const double margin = 8.0 * scale;
    if (!frame_.isNull()) {
        double y = picture.top() + margin + line * 0.8;
        for (const QString& t : topLeft_) {
            outlined(p, QPointF(picture.left() + margin, y), t);
            y += line;
        }
        y = picture.bottom() - margin - line * (static_cast<double>(bottomLeft_.size()) - 0.8);
        for (const QString& t : bottomLeft_) {
            outlined(p, QPointF(picture.left() + margin, y), t);
            y += line;
        }
    }
    if (!status_.isEmpty()) {
        const QFontMetricsF fm(font);
        const QString text = fm.elidedText(status_, Qt::ElideMiddle, area.width() - 2 * margin);
        const double w = fm.horizontalAdvance(text);
        const QPointF at(area.center().x() - w / 2.0, frame_.isNull() ? area.center().y() : area.bottom() - margin);
        outlined(p, at, text);
    }
}

UasVideo::UasVideo(QWidget* parent)
    : QWidget(parent), player_(new QMediaPlayer(this)), sink_(new QVideoSink(this)), view_(new VideoView) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    column->addWidget(view_, 1);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(6, 0, 6, 4);
    row->setSpacing(6);
    playButton_ = new QPushButton(QStringLiteral("Play"));
    playButton_->setIcon(icons::icon(QStringLiteral("play_arrow")));
    playButton_->setCursor(Qt::PointingHandCursor);
    snapButton_ = new QPushButton(QStringLiteral("Snapshot"));
    snapButton_->setIcon(icons::icon(QStringLiteral("photo_camera")));
    snapButton_->setCursor(Qt::PointingHandCursor);
    urlLabel_ = new QLabel;
    urlLabel_->setProperty("role", "hint");
    urlLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    row->addWidget(playButton_);
    row->addWidget(snapButton_);
    row->addWidget(urlLabel_, 1);
    column->addLayout(row);

    player_->setVideoSink(sink_);
    connect(sink_, &QVideoSink::videoFrameChanged, this, &UasVideo::onFrame);
    connect(player_, &QMediaPlayer::errorOccurred, this, [this](QMediaPlayer::Error, const QString& text) {
        if (wanted_) {
            retryLater(text.isEmpty() ? QStringLiteral("The stream could not be opened.") : text);
        }
    });
    connect(player_, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus s) {
        if (!wanted_) {
            return;
        }
        switch (s) {
            case QMediaPlayer::LoadingMedia:
                if (!lastFrame_.isValid() || lastFrame_.elapsed() > kStaleMs) {
                    view_->setStatus(QStringLiteral("Connecting to %1…").arg(url_.toString()));
                }
                break;
            case QMediaPlayer::StalledMedia: view_->setStatus(QStringLiteral("Waiting for the stream…")); break;
            case QMediaPlayer::BufferedMedia:
            case QMediaPlayer::BufferingMedia:
            case QMediaPlayer::LoadedMedia: view_->setStatus(QString()); break;
            case QMediaPlayer::EndOfMedia:
                if (isLive(url_)) {
                    retryLater(QStringLiteral("The stream ended."));
                } else {
                    wanted_ = false;
                    view_->setStatus(QStringLiteral("End of video."));
                    refreshButtons();
                }
                break;
            case QMediaPlayer::InvalidMedia: retryLater(QStringLiteral("That is not a video stream this player can open.")); break;
            case QMediaPlayer::NoMedia: break;
        }
    });
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &UasVideo::open);
    stale_.setInterval(1000);
    connect(&stale_, &QTimer::timeout, this, [this] {
        if (!wanted_ || !isLive(url_) || retry_.isActive()) {
            return;
        }
        if (lastFrame_.isValid() && lastFrame_.elapsed() > kStaleMs) {
            retryLater(QStringLiteral("No picture for %1 s.").arg(kStaleMs / 1000));
        } else if (!lastFrame_.isValid() && opened_.isValid() && opened_.elapsed() > kTimeoutMs + kRetryMs) {
            retryLater(QStringLiteral("No picture from %1.").arg(url_.toString()));
        }
    });
    connect(playButton_, &QPushButton::clicked, this, [this] {
        if (wanted_) {
            stop();
        } else if (!url_.isEmpty()) {
            play(url_.toString());
        }
    });
    connect(snapButton_, &QPushButton::clicked, this, [this] {
        const QString path = snapshot();
        if (notify) {
            notify(path.isEmpty() ? QStringLiteral("No picture to save yet") : QStringLiteral("Snapshot saved to %1").arg(path));
        }
    });
    view_->setStatus(QStringLiteral("No video. Enter the aircraft's video address in the UAS Tool, then Watch Video."));
    refreshButtons();
}

UasVideo::~UasVideo() {
    wanted_ = false;
    player_->stop();
}

void UasVideo::play(const QString& url, const QString& title, bool reticle) {
    const QUrl u = QUrl::fromUserInput(url.trimmed());
    if (!u.isValid() || u.isEmpty()) {
        view_->setStatus(QStringLiteral("That video address is not valid."));
        return;
    }
    if (u != url_ && !view_->frame().isNull()) {
        view_->clearFrame();
        emit pictureChanged(false);
    }
    url_ = u;
    title_ = title;
    view_->setReticle(reticle);
    wanted_ = true;
    urlLabel_->setText(u.toString());
    open();
}

void UasVideo::open() {
    if (!wanted_) {
        return;
    }
    retry_.stop();
    lastFrame_.invalidate();
    player_->stop();
    player_->setSource(QUrl());
    QPlaybackOptions options;
    if (isLive(url_)) {
        options.setPlaybackIntent(QPlaybackOptions::PlaybackIntent::LowLatencyStreaming);
        options.setNetworkTimeout(std::chrono::milliseconds(kTimeoutMs));
    }
    player_->setPlaybackOptions(options);
    player_->setSource(url_);
    opened_.start();
    view_->setStatus(QStringLiteral("Connecting to %1…").arg(url_.toString()));
    player_->play();
    stale_.start();
    refreshButtons();
}

void UasVideo::stop() {
    wanted_ = false;
    retry_.stop();
    stale_.stop();
    player_->stop();
    player_->setSource(QUrl());
    view_->setStatus(QStringLiteral("Stopped."));
    refreshButtons();
}

void UasVideo::retryLater(const QString& why) {
    if (!wanted_) {
        return;
    }
    player_->stop();
    if (!isLive(url_)) {
        wanted_ = false;
        view_->setStatus(why);
        refreshButtons();
        return;
    }
    view_->setStatus(QStringLiteral("%1 Trying again…").arg(why));
    retry_.start(kRetryMs);
}

void UasVideo::onFrame(const QVideoFrame& frame) {
    if (!frame.isValid() || !wanted_) {
        return;
    }
    const QImage image = frame.toImage();
    if (image.isNull()) {
        return;
    }
    const bool first = view_->frame().isNull();
    lastFrame_.start();
    view_->setFrame(image);
    view_->setStatus(QString());
    if (first) {
        emit pictureChanged(true);
        refreshButtons();
    }
}

QString UasVideo::snapshot() {
    const QImage image = view_->composed();
    if (image.isNull()) {
        return {};
    }
    QDir dir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    if (!dir.mkpath(QStringLiteral(SA_PRODUCT_NAME)) || !dir.cd(QStringLiteral(SA_PRODUCT_NAME))) {
        return {};
    }
    QString name = !title_.isEmpty() ? title_ : snapshotName ? snapshotName() : QString();
    if (name.isEmpty()) {
        name = QStringLiteral("UAS");
    }
    name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9 _.-]")), QStringLiteral("_"));
    const QString path = dir.filePath(
        QStringLiteral("%1 %2.png").arg(name, QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmmss"))));
    return image.save(path) ? path : QString();
}

void UasVideo::refreshButtons() {
    playButton_->setText(wanted_ ? QStringLiteral("Stop") : QStringLiteral("Play"));
    playButton_->setIcon(icons::icon(wanted_ ? QStringLiteral("pause_circle") : QStringLiteral("play_arrow")));
    playButton_->setEnabled(wanted_ || !url_.isEmpty());
    snapButton_->setEnabled(!view_->frame().isNull());
}

}
