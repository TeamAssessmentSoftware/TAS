#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QWidget>

#include <functional>

class QLabel;
class QMediaPlayer;
class QPushButton;
class QVideoFrame;
class QVideoSink;

namespace sa::app {

class VideoView : public QWidget {
    Q_OBJECT

public:
    explicit VideoView(QWidget* parent = nullptr);

    void setFrame(const QImage& frame);
    void clearFrame();
    void setOverlay(const QStringList& topLeft, const QStringList& bottomLeft);
    void setStatus(const QString& text);
    void setReticle(bool on);
    bool reticle() const { return reticle_; }
    const QImage& frame() const { return frame_; }
    QImage composed() const;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void paint(QPainter& p, const QRect& area) const;

    QImage frame_;
    QStringList topLeft_;
    QStringList bottomLeft_;
    QString status_;
    bool reticle_ = true;
};

class UasVideo : public QWidget {
    Q_OBJECT

public:
    static constexpr int kRetryMs = 3000;
    static constexpr int kTimeoutMs = 8000;
    static constexpr int kStaleMs = 4000;

    explicit UasVideo(QWidget* parent = nullptr);
    ~UasVideo() override;

    void play(const QString& url, const QString& title = {}, bool reticle = true);
    void stop();
    bool playing() const { return wanted_; }
    bool hasPicture() const { return !view_->frame().isNull(); }
    QString url() const { return url_.toString(); }
    void setOverlay(const QStringList& topLeft, const QStringList& bottomLeft) { view_->setOverlay(topLeft, bottomLeft); }
    VideoView* view() const { return view_; }
    QString snapshot();

    std::function<QString()> snapshotName;
    std::function<void(const QString&)> notify;

signals:
    void pictureChanged(bool hasPicture);

private:
    void open();
    void onFrame(const QVideoFrame& frame);
    void retryLater(const QString& why);
    void refreshButtons();

    QMediaPlayer* player_ = nullptr;
    QVideoSink* sink_ = nullptr;
    VideoView* view_ = nullptr;
    QPushButton* playButton_ = nullptr;
    QPushButton* snapButton_ = nullptr;
    QLabel* urlLabel_ = nullptr;
    QUrl url_;
    QString title_;
    bool wanted_ = false;
    QTimer retry_;
    QTimer stale_;
    QElapsedTimer lastFrame_;
    QElapsedTimer opened_;
};

}
