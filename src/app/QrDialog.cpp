#include "QrDialog.h"

#include <QClipboard>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QDir>
#include <QVBoxLayout>

#include "PanelKit.h"
#include "QrCode.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kSizePx = 260;

}  // namespace

void QrDialog::show(QWidget* parent, const QString& title, const QString& payload, const QString& caption) {
    auto* dialog = new QrDialog(parent, title, payload, caption);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

QrDialog::QrDialog(QWidget* parent, QString title, QString payload, const QString& caption)
    : QDialog(parent), payload_(std::move(payload)), title_(std::move(title)) {
    setWindowTitle(title_);
    setModal(true);
    code_ = qr::image(payload_, kSizePx);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(18, 16, 18, 14);
    column->setSpacing(10);

    auto* picture = new QLabel;
    picture->setAlignment(Qt::AlignCenter);
    if (code_.isNull()) {
        picture->setText(QStringLiteral("This code could not be drawn. The text below still works."));
        picture->setWordWrap(true);
    } else {
        picture->setPixmap(QPixmap::fromImage(code_));
    }
    column->addWidget(picture);

    auto* value = new QLabel(payload_);
    value->setAlignment(Qt::AlignCenter);
    value->setWordWrap(true);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    value->setFont(theme::mono(11, QFont::DemiBold));
    column->addWidget(value);

    if (!caption.isEmpty()) {
        auto* line = kit::hint(caption);
        line->setAlignment(Qt::AlignCenter);
        line->setWordWrap(true);
        column->addWidget(line);
    }

    status_ = kit::hint(QString());
    status_->setAlignment(Qt::AlignCenter);
    column->addWidget(status_);

    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    auto* copy = new QPushButton(QStringLiteral("Copy Text"));
    auto* save = new QPushButton(QStringLiteral("Save Image"));
    auto* close = new QPushButton(QStringLiteral("Close"));
    close->setProperty("role", "primary");
    for (QPushButton* b : {copy, save, close}) {
        b->setCursor(Qt::PointingHandCursor);
    }
    save->setEnabled(!code_.isNull());
    buttons->addWidget(copy);
    buttons->addWidget(save);
    buttons->addStretch(1);
    buttons->addWidget(close);
    column->addLayout(buttons);

    connect(copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(payload_);
        status_->setText(QStringLiteral("Copied."));
    });
    connect(save, &QPushButton::clicked, this, &QrDialog::savePng);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

void QrDialog::savePng() {
    QString name = title_;
    name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("-"));
    const QString where = QFileDialog::getSaveFileName(
        this, QStringLiteral("Save QR Code"),
        QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath(name + QStringLiteral(".png")),
        QStringLiteral("PNG image (*.png)"));
    if (where.isEmpty()) {
        return;
    }
    status_->setText(code_.save(where) ? QStringLiteral("Saved.") : QStringLiteral("That file could not be written."));
}

}  // namespace sa::app
