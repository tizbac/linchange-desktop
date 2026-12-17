/*
 * SPDX-FileCopyrightText: 2026 Linchange contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "linchangeapptokenauth.h"

#include <QDesktopServices>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

namespace OCC
{

namespace
{
// How long the approval may take when the server doesn't say.
constexpr qint64 defaultTtlMs = 10 * 60 * 1000;
// Longest the client waits between polls, whatever the server asks for.
constexpr int maxIntervalMs = 15 * 1000;
constexpr int defaultIntervalMs = 5000;
} // ns

LinchangeAppTokenAuth::LinchangeAppTokenAuth(const QUrl &server, const QString &description, QObject *parent)
    : QObject(parent)
    , _nam(new QNetworkAccessManager(this))
    , _server(server)
    , _description(description)
    , _pollTimer(new QTimer(this))
{
    _pollTimer->setSingleShot(true);
    connect(_pollTimer, &QTimer::timeout, this, &LinchangeAppTokenAuth::slotPollReply);
}

LinchangeAppTokenAuth::~LinchangeAppTokenAuth() = default;

QString LinchangeAppTokenAuth::origin() const
{
    // The origin of the server address, without a trailing slash. A path on the
    // address is kept because the API paths are appended to it.
    QString path = _server.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    QString host = _server.host();
    if (host.contains(QLatin1Char(':'))) {
        host = QLatin1Char('[') + host + QLatin1Char(']');
    }
    QString port;
    const int schemeDefault = _server.scheme() == QLatin1String("https") ? 443 : 80;
    if (_server.port() != 0 && _server.port() != schemeDefault) {
        port = QLatin1Char(':') + QString::number(_server.port());
    }
    return _server.scheme() + QLatin1String("://") + host + port + path;
}

void LinchangeAppTokenAuth::start()
{
    if (!_deviceCode.isEmpty() || _polling) {
        return;
    }
    Q_EMIT statusChanged(tr("Requesting an application password…"));
    QNetworkRequest request{QUrl(origin() + QLatin1String("/api/v1/auth/app-token"))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QLatin1String("application/json"));
    request.setRawHeader("Accept", "application/json");
    QJsonObject body;
    body.insert(QLatin1String("description"), _description);
    auto *pending = _nam->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(pending, &QNetworkReply::finished, this, &LinchangeAppTokenAuth::slotStartReply);
}

void LinchangeAppTokenAuth::cancel()
{
    _cancelled = true;
    _pollTimer->stop();
}

void LinchangeAppTokenAuth::slotStartReply()
{
    auto *reply = qobject_cast<QNetworkReply *>(sender());
    if (!reply) {
        return;
    }
    reply->deleteLater();
    if (_cancelled) {
        Q_EMIT failed(tr("The application-password request was cancelled."));
        return;
    }
    if (reply->error() != QNetworkReply::NoError) {
        Q_EMIT failed(tr("The Linchange server could not be reached to start an application-password approval."));
        return;
    }
    const auto doc = QJsonDocument::fromJson(reply->readAll());
    if (!doc.isObject()) {
        Q_EMIT failed(tr("The Linchange server's approval answer is incomplete."));
        return;
    }
    const QJsonObject json = doc.object();
    _deviceCode = json.value(QLatin1String("device_code")).toString();
    const QString userCode = json.value(QLatin1String("user_code")).toString();
    _verificationUrl = json.value(QLatin1String("verification_url")).toString();
    const qint64 expiresMs = json.value(QLatin1String("expires_in")).toVariant().toLongLong() * 1000;
    _intervalMs = qBound(1000, static_cast<int>(json.value(QLatin1String("interval")).toVariant().toLongLong() * 1000), maxIntervalMs);
    if (_deviceCode.isEmpty() || userCode.isEmpty() || _verificationUrl.isEmpty()) {
        Q_EMIT failed(tr("The Linchange server's approval answer is incomplete."));
        return;
    }
    // The approval page is served by the very server this client is talking to,
    // but the address in the answer is the server's configured public address,
    // which may differ from the address typed here (a local Docker server
    // reached as 127.0.0.1 while configured as localhost or https). Keep the
    // server's own path and query — the approval page and its code — and put
    // them on the origin the client reached, so the page is always reachable.
    const QUrl returned(_verificationUrl);
    QString path = returned.path();
    if (path.isEmpty()) {
        path = QLatin1String("/");
    }
    const QString query = returned.query(QUrl::FullyEncoded);
    QUrl page = _server;
    page.setPath(path);
    page.setQuery(query);
    if (page.scheme() != QLatin1String("http") && page.scheme() != QLatin1String("https")) {
        Q_EMIT failed(tr("The Linchange server's approval page is not a web address."));
        return;
    }
    _deadline = QDeadlineTimer(expiresMs > 0 ? qMin(expiresMs, static_cast<qint64>(30) * 60 * 1000) : defaultTtlMs);
    Q_EMIT browserOpened(page);
    QDesktopServices::openUrl(page);
    Q_EMIT statusChanged(tr("Approve the request in the browser, then wait here…"));
    schedulePoll();
}

void LinchangeAppTokenAuth::schedulePoll()
{
    if (_cancelled) {
        return;
    }
    _pollTimer->start(_intervalMs);
}

void LinchangeAppTokenAuth::slotPollReply()
{
    if (_cancelled) {
        Q_EMIT failed(tr("The application-password request was cancelled."));
        return;
    }
    if (_deadline.hasExpired()) {
        Q_EMIT failed(tr("The application-password request timed out. Start it again."));
        return;
    }
    _polling = true;
    QNetworkRequest request{QUrl(origin() + QLatin1String("/api/v1/auth/app-token/token"))};
    request.setHeader(QNetworkRequest::ContentTypeHeader, QLatin1String("application/json"));
    request.setRawHeader("Accept", "application/json");
    QJsonObject body;
    body.insert(QLatin1String("device_code"), _deviceCode);
    auto *reply = _nam->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        _polling = false;
        reply->deleteLater();
        if (_cancelled) {
            Q_EMIT failed(tr("The application-password request was cancelled."));
            return;
        }
        const auto doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonObject json = doc.isObject() ? doc.object() : QJsonObject{};
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 200) {
            const QString token = json.value(QLatin1String("token")).toString();
            const QString user = json.value(QLatin1String("username")).toString();
            if (token.isEmpty()) {
                Q_EMIT failed(tr("The Linchange server's answer has no application password."));
                return;
            }
            Q_EMIT finished(user, token);
            return;
        }
        if (status == 400) {
            const QString why = json.value(QLatin1String("error")).toString();
            if (why == QLatin1String("authorization_pending")) {
                schedulePoll();
                return;
            }
            if (why == QLatin1String("access_denied")) {
                Q_EMIT failed(tr("The request was denied in the browser."));
                return;
            }
            if (why == QLatin1String("expired_token")) {
                Q_EMIT failed(tr("The application-password request expired. Start it again."));
                return;
            }
            Q_EMIT failed(tr("The Linchange server would not complete the application-password approval."));
            return;
        }
        Q_EMIT failed(tr("The Linchange server answered %1 to the approval.").arg(status));
    });
}

} // namespace OCC
