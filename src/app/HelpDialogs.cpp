#include "Icons.h"
#include "Product.h"
#include "HelpDialogs.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSet>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace sa::app {

namespace {

constexpr const char* kEndpoint = SA_API_URL "/v1/feedback";
constexpr const char* kSupport = "grangedevgroup@gmail.com";
constexpr int kMaxMessage = 5000;

QString errorText(const QString& code, int status) {
    if (status == 429) {
        return code == QLatin1String("daily_limit") ? QStringLiteral("You have sent a lot of reports today. Please try again tomorrow.")
                                                   : QStringLiteral("Too many requests just now. Please try again in a minute.");
    }
    if (code == QLatin1String("empty_message")) {
        return QStringLiteral("Please tell us what happened first.");
    }
    if (code == QLatin1String("message_too_long")) {
        return QStringLiteral("Please keep it under %1 characters.").arg(kMaxMessage);
    }
    if (code == QLatin1String("bad_email")) {
        return QStringLiteral("That email address does not look right.");
    }
    if (code == QLatin1String("diag_too_long")) {
        return QStringLiteral("The app details are too long; untick them and try again.");
    }
    if (status >= 400 && status < 500) {
        return QStringLiteral("That report was rejected. Please check the fields and try again.");
    }
    return QStringLiteral("Could not reach the server. Your message is still in the box; try again, or email %1.")
        .arg(QString::fromLatin1(kSupport));
}

QString plainText(QString text) {
    text.remove(QLatin1Char('&'));
    text.replace(QStringLiteral("…"), QString());
    return text.trimmed();
}

}

void showFeedbackDialog(QWidget* parent, QNetworkAccessManager* network, const QString& diagnostics) {
    auto* dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Send Feedback"));
    dialog->setMinimumWidth(460);
    auto* column = new QVBoxLayout(dialog);
    auto* intro = new QLabel(QStringLiteral("Tell us what went wrong or what would make it better. Reports go straight to the people who build it."));
    intro->setWordWrap(true);
    column->addWidget(intro);
    auto* form = new QFormLayout;
    column->addLayout(form);
    auto* category = new QComboBox;
    category->addItem(QStringLiteral("Something is broken"), QStringLiteral("bug"));
    category->addItem(QStringLiteral("I have a suggestion"), QStringLiteral("idea"));
    category->addItem(QStringLiteral("Something else"), QStringLiteral("other"));
    form->addRow(QStringLiteral("About"), category);
    auto* message = new QPlainTextEdit;
    message->setPlaceholderText(QStringLiteral("What happened, and what did you expect?"));
    message->setMinimumHeight(140);
    form->addRow(QStringLiteral("Message"), message);
    auto* email = new QLineEdit;
    email->setPlaceholderText(QStringLiteral("Optional, if you would like a reply"));
    form->addRow(QStringLiteral("Email"), email);
    auto* includeDiag = new QCheckBox(QStringLiteral("Include app details (version, system, graphics)"));
    includeDiag->setIcon(icons::icon(QStringLiteral("info")));
    includeDiag->setChecked(true);
    includeDiag->setToolTip(diagnostics);
    form->addRow(QString(), includeDiag);
    auto* status = new QLabel;
    status->setWordWrap(true);
    status->setProperty("role", "hint");
    column->addWidget(status);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton* send = buttons->addButton(QStringLiteral("Send"), QDialogButtonBox::AcceptRole);
    send->setDefault(true);
    column->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    QObject::connect(message, &QPlainTextEdit::textChanged, dialog, [message, status] {
        const qsizetype n = message->toPlainText().size();
        status->setText(n > kMaxMessage ? QStringLiteral("%1 / %2 characters").arg(n).arg(kMaxMessage) : QString());
    });
    QObject::connect(send, &QPushButton::clicked, dialog, [=] {
        const QString text = message->toPlainText().trimmed();
        if (text.isEmpty()) {
            status->setText(QStringLiteral("Please tell us what happened first."));
            return;
        }
        if (text.size() > kMaxMessage) {
            status->setText(QStringLiteral("Please keep it under %1 characters.").arg(kMaxMessage));
            return;
        }
        QJsonObject body{{QStringLiteral("category"), category->currentData().toString()},
                         {QStringLiteral("message"), text},
                         {QStringLiteral("platform"), QStringLiteral("desktop-windows")},
                         {QStringLiteral("appVersion"), QCoreApplication::applicationVersion()}};
        if (!email->text().trimmed().isEmpty()) {
            body.insert(QStringLiteral("email"), email->text().trimmed());
        }
        if (includeDiag->isChecked() && !diagnostics.isEmpty()) {
            body.insert(QStringLiteral("diag"), diagnostics);
        }
        QNetworkRequest request{QUrl(QString::fromLatin1(kEndpoint))};
        request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        send->setEnabled(false);
        status->setText(QStringLiteral("Sending…"));
        QNetworkReply* reply = network->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
        QPointer<QDialog> guard(dialog);
        QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
            reply->deleteLater();
            if (!guard) {
                return;
            }
            const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (code >= 200 && code < 300) {
                status->setText(QStringLiteral("Thanks, that reached us. If you left an email we will reply to it."));
                message->setEnabled(false);
                email->setEnabled(false);
                send->hide();
                buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Close"));
                return;
            }
            const QString error = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("error")).toString();
            status->setText(errorText(error, code));
            send->setEnabled(true);
        });
    });
    dialog->show();
}

void showShortcutsDialog(QWidget* parent, const QList<QAction*>& actions) {
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("Keyboard Shortcuts"));
    dialog.resize(520, 560);
    auto* column = new QVBoxLayout(&dialog);
    auto* filter = new QLineEdit;
    filter->setPlaceholderText(QStringLiteral("Filter"));
    filter->setClearButtonEnabled(true);
    column->addWidget(filter);
    auto* list = new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setAlternatingRowColors(true);
    list->setHeaderLabels({QStringLiteral("Command"), QStringLiteral("Shortcut")});
    list->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list->header()->setStretchLastSection(false);
    QSet<QString> seen;
    std::vector<std::pair<QString, QString>> rows;
    for (QAction* a : actions) {
        if (a == nullptr || a->shortcut().isEmpty()) {
            continue;
        }
        const QString name = plainText(a->text());
        const QString keys = a->shortcut().toString(QKeySequence::NativeText);
        if (name.isEmpty() || seen.contains(name + keys)) {
            continue;
        }
        seen.insert(name + keys);
        rows.emplace_back(name, keys);
    }
    for (const auto& [name, keys] : std::initializer_list<std::pair<const char*, const char*>>{
             {"Move the map", "Arrows"}, {"Move the map a little", "Ctrl+Arrows"}, {"Turn and tilt the map", "Shift+Arrows"},
             {"Zoom the map", "Page Up, Page Down"}, {"North up, straight down", "Home"},
             {"Click the middle of the map", "Space"}, {"Right-click the middle of the map", "Menu, Shift+F10"}}) {
        rows.emplace_back(QString::fromLatin1(name), QString::fromLatin1(keys));
    }
    std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return QString::compare(a.first, b.first, Qt::CaseInsensitive) < 0; });
    for (const auto& [name, keys] : rows) {
        list->addTopLevelItem(new QTreeWidgetItem({name, keys}));
    }
    column->addWidget(list, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    column->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    QObject::connect(filter, &QLineEdit::textChanged, &dialog, [list](const QString& text) {
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = list->topLevelItem(i);
            item->setHidden(!text.isEmpty() && !item->text(0).contains(text, Qt::CaseInsensitive) &&
                            !item->text(1).contains(text, Qt::CaseInsensitive));
        }
    });
    dialog.exec();
}

}
