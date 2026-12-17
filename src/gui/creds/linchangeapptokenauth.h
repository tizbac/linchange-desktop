/*
 * SPDX-FileCopyrightText: 2026 Linchange contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef LINCHANGEAPPTOKENAUTH_H
#define LINCHANGEAPPTOKENAUTH_H

#include <QDeadlineTimer>
#include <QObject>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace OCC
{

/**
 * @brief The browser approval a Linchange account goes through to obtain an
 *        application password, mirroring MailCraft's flow.
 *
 * The account password and second factor are typed into Linchange's own page in
 * the system browser, never here. The client asks for a short approval, opens
 * the page it is given, and polls with its device code until the person has
 * allowed it; the answer is an application password named for this computer. A
 * compromised computer therefore never holds the account password.
 *
 * This is blocking-free: start() returns immediately and the result arrives
 * through finished()/failed().
 */
class LinchangeAppTokenAuth : public QObject
{
    Q_OBJECT
public:
    LinchangeAppTokenAuth(const QUrl &server, const QString &description, QObject *parent = nullptr);
    ~LinchangeAppTokenAuth() override;

    /** Begins the approval and opens the browser page. */
    void start();
    /** Stops polling; the approval may still be completed in the browser. */
    void cancel();

Q_SIGNALS:
    /** The approval page was opened; @p url is the verification address. */
    void browserOpened(const QUrl &url);
    /** A human-readable status line for the wizard. */
    void statusChanged(const QString &status);
    /** The approval completed; @p appPassword is the new application password. */
    void finished(const QString &user, const QString &appPassword);
    /** The approval could not be completed. */
    void failed(const QString &error);

private Q_SLOTS:
    void slotStartReply();
    void slotPollReply();

private:
    void schedulePoll();
    QString origin() const;

    QNetworkAccessManager *_nam;
    QUrl _server;
    QString _description;
    QString _deviceCode;
    QString _verificationUrl;
    QTimer *_pollTimer;
    QDeadlineTimer _deadline;
    int _intervalMs = 5000;
    bool _cancelled = false;
    bool _polling = false;
};

} // namespace OCC

#endif // LINCHANGEAPPTOKENAUTH_H
