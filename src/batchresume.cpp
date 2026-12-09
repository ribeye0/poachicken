#include "batchresume.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include "storagepaths.h"

QString receiptFilePath(const QString &path) {
    if (portableRoot().isEmpty() || path.isEmpty()) return path;
    const auto relative = toolDirectory().relativeFilePath(path);
    return relative == ".." || relative.startsWith("../") ? path : relative;
}

QJsonArray fileIdentity(const QFileInfo &file) {
    return {receiptFilePath(file.absoluteFilePath()), file.size(), file.lastModified().toMSecsSinceEpoch()};
}

static QString digest(const QString &path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file)) return {};
    return QString::fromLatin1(hash.result().toHex());
}

BatchReceipts::BatchReceipts(const QJsonArray &settings)
    : directory(batchDirectory()),
      settingsKey(QJsonDocument(settings).toJson(QJsonDocument::Compact)) {}

QString BatchReceipts::receiptPath(const QFileInfo &input) const {
    const auto key = settingsKey + QJsonDocument(fileIdentity(input)).toJson(QJsonDocument::Compact);
    const auto name = QCryptographicHash::hash(key,QCryptographicHash::Sha256).toHex();
    return QDir(directory).filePath(QString::fromLatin1(name) + ".json");
}

QStringList BatchReceipts::verifiedOutputs(const QString &receipt) const {
    QFile file(receipt);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const auto outputs = QJsonDocument::fromJson(file.readAll()).array();
    QStringList paths;
    for (const auto &value : outputs) {
        const auto entry = value.toObject();
        const auto expected = entry["sha256"].toString();
        const auto stored = entry["path"].toString();
        const auto path = portableRoot().isEmpty() ? stored : toolDirectory().absoluteFilePath(stored);
        if (expected.size() != 64 || digest(path) != expected) return {};
        paths.append(path);
    }
    return paths;
}

bool BatchReceipts::record(const QString &receipt, const QJsonArray &outputs) const {
    if (outputs.isEmpty() || !QDir().mkpath(directory)) return false;
    QJsonArray entries;
    for (const auto &value : outputs) {
        const QString path = value.toString();
        const QString hash = digest(path);
        if (hash.isEmpty()) return false;
        entries.append(QJsonObject{{"path",receiptFilePath(path)},{"sha256",hash}});
    }
    const auto data = QJsonDocument(entries).toJson(QJsonDocument::Compact);
    QSaveFile file(receipt);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit();
}
