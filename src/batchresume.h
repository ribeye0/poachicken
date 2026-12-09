#pragma once
#include <QFileInfo>
#include <QJsonArray>
#include <QStringList>

QString receiptFilePath(const QString &path);
QJsonArray fileIdentity(const QFileInfo &file);

// Receipts are per source and settings. Independent workers never rewrite a shared manifest.
class BatchReceipts {
public:
    explicit BatchReceipts(const QJsonArray &settings);
    QString receiptPath(const QFileInfo &input) const;
    QStringList verifiedOutputs(const QString &receipt) const;
    bool record(const QString &receipt, const QJsonArray &outputs) const;
private:
    QString directory;
    QByteArray settingsKey;
};
