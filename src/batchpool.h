#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <functional>

struct PoolJob {
    QString path, relative, outputKey;
    QJsonArray streams;
    bool singleFile = false;
};

struct PoolResult {
    int completed = 0, failed = 0;
};

PoolResult runPool(QList<PoolJob> jobs, const QStringList &workerArgs, const QStringList &retryArgs, int count,
                   const std::function<bool()> &cancelled, const std::function<void(QJsonObject)> &notify,
                   const std::function<bool(QList<PoolJob> &)> &collect = {}, int expected = 0);
