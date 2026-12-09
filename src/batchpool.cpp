#include "batchpool.h"
#include "storagepaths.h"
#include <algorithm>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QThread>
#include <memory>
#include <stdexcept>
#include <vector>

namespace {
struct Worker {
    QProcess process;
    QByteArray buffer;
    int job = -1;
    bool loading = false, retired = false;
};

struct Pool {
    QTemporaryDir scratch{workDirTemplate()};
    std::vector<std::unique_ptr<Worker>> workers;
    QString marker() const { return scratch.filePath("stop"); }
    void finish() {
        // EOF lets every worker release its engine. A "done" event only covers the file.
        for (auto &w : workers)
            if (!w->retired) w->process.closeWriteChannel();
        for (auto &w : workers) {
            if (w->retired) continue;
            auto &p = w->process;
            if ((p.state() != QProcess::NotRunning && !p.waitForFinished(15000)) ||
                p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
                throw std::runtime_error("批次工作程序意外結束。");
        }
    }
    ~Pool() {
        // Wake idle workers with EOF; active workers also observe this marker.
        if (!scratch.isValid()) return;
        QFile stop(marker());
        if (stop.open(QIODevice::WriteOnly))
            stop.close();
        for (auto &w : workers)
            w->process.closeWriteChannel();
        for (auto &w : workers) {
            if (w->process.state() != QProcess::NotRunning && !w->process.waitForFinished(15000)) {
                w->process.kill();
                w->process.waitForFinished();
            }
        }
    }
};
} // namespace

PoolResult runPool(QList<PoolJob> jobs, const QStringList &workerArgs, const QStringList &retryArgs, int count,
                   const std::function<bool()> &cancelled, const std::function<void(QJsonObject)> &notify,
                   const std::function<bool(QList<PoolJob> &)> &collect, int expected) {
    Pool pool;
    if (!pool.scratch.isValid())
        throw std::runtime_error("無法建立工作暫存目錄。");
    QList<int> pending;
    for (int i = 0; i < jobs.size(); ++i)
        pending.append(i);
    QSet<QString> occupied;
    PoolResult result;
    auto launch = [&](const QStringList &args) {
        auto w = std::make_unique<Worker>();
        w->process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        w->process.start(QCoreApplication::applicationFilePath(),
                         args + QStringList{"--pool-worker", "--cancel-file", pool.marker()});
        if (!w->process.waitForStarted())
            throw std::runtime_error("無法啟動批次工作程序。");
        pool.workers.push_back(std::move(w));
    };
    for (int i = 0; i < count; ++i) {
        if (cancelled())
            throw std::runtime_error("已取消");
        launch(workerArgs);
    }
    int live = count;
    bool singleRetry = false;
    const bool automaticGpu = workerArgs.contains("--adaptive-worker");
    bool scanned = !collect;
    auto total = [&] { return scanned ? int(jobs.size()) : expected; };
    auto poolEvent = [&] { notify({{"event", "batch-pool"}, {"workers", live}, {"total", total()}}); };
    poolEvent();
    QElapsedTimer stopping;
    while (!scanned || result.completed + result.failed < jobs.size()) {
        if (!stopping.isValid() && cancelled()) {
            stopping.start();
            QFile stop(pool.marker());
            if (!stop.open(QIODevice::WriteOnly))
                throw std::runtime_error("無法寫入取消訊號。");
            stop.close();
            for (auto &w : pool.workers)
                w->process.closeWriteChannel();
        }
        bool changed = false;
        if (!scanned && !stopping.isValid()) {
            const auto previous = jobs.size();
            scanned = collect(jobs);
            for (int i = previous; i < jobs.size(); ++i) pending.append(i);
            changed = previous != jobs.size();
            if (scanned) poolEvent();
        }
        for (auto &slot : pool.workers) {
            auto &w = *slot;
            if (w.retired)
                continue;
            if (stopping.isValid() && stopping.elapsed() > 15000 && w.process.state() != QProcess::NotRunning)
                w.process.kill();
            auto release = [&] {
                occupied.remove(jobs[w.job].outputKey);
                w.job = -1;
                w.loading = false;
            };
            if (w.process.state() != QProcess::NotRunning)
                w.process.waitForReadyRead(0);
            w.buffer += w.process.readAllStandardOutput();
            qsizetype end;
            while ((end = w.buffer.indexOf('\n')) >= 0) {
                auto obj = QJsonDocument::fromJson(w.buffer.left(end)).object();
                w.buffer.remove(0, end + 1);
                if (stopping.isValid() && obj["event"] != "done")
                    continue;
                if (w.job < 0 || obj.isEmpty())
                    throw std::runtime_error("批次工作程序回傳無效資料。");
                const auto type = obj.value("event").toString();
                obj["file"] = jobs[w.job].relative;
                obj["index"] = w.job + 1;
                obj["total"] = total();
                if (type == "model-error") {
                    if (singleRetry)
                        throw std::runtime_error(obj["message"].toString().toStdString());
                    w.loading = true; // Retry on a surviving worker after this process exits.
                    continue;
                }
                if (type == "loading")
                    w.loading = true;
                if (type == "running")
                    w.loading = automaticGpu && !singleRetry; // A driver can terminate the process during dispatch.
                notify(obj);
                if (type == "done" || type == "batch-file-error") {
                    if (type == "done")
                        ++result.completed;
                    else
                        ++result.failed;
                    release();
                }
                changed = true;
            }
            if (w.process.state() == QProcess::NotRunning || w.process.waitForFinished(0)) {
                if (w.process.bytesAvailable())
                    continue; // drain the final message before retirement
                if (w.job < 0 && !stopping.isValid() &&
                    (w.process.exitStatus() != QProcess::NormalExit || w.process.exitCode() != 0))
                    throw std::runtime_error("批次工作程序意外結束。");
                if (w.job >= 0) {
                    if (!stopping.isValid() && w.loading)
                        pending.prepend(w.job);
                    else if (!stopping.isValid()) {
                        notify({{"event", "batch-file-error"},
                                {"file", jobs[w.job].relative},
                                {"message", "批次工作程序意外結束。"}});
                        ++result.failed;
                    }
                    release();
                }
                w.retired = true;
                --live;
                if (live && !stopping.isValid())
                    poolEvent();
                continue;
            }
            if (w.job >= 0 || stopping.isValid())
                continue;
            // Preserve sorted input order for files competing for the same output stem.
            auto next = std::find_if(pending.begin(), pending.end(),
                                     [&](int i) { return !occupied.contains(jobs[i].outputKey); });
            if (next == pending.end())
                continue;
            int i = *next;
            pending.erase(next);
            const auto &job = jobs[i];
            w.job = i;
            occupied.insert(job.outputKey);
            notify(
                {{"event", "batch-file"}, {"file", job.relative}, {"index", i + 1}, {"total", total()}});
            const QJsonObject command{{"path", job.path}, {"streams", job.streams}, {"single", job.singleFile}};
            const auto line = QJsonDocument(command).toJson(QJsonDocument::Compact) + '\n';
            if (w.process.write(line) != line.size() || !w.process.waitForBytesWritten())
                throw std::runtime_error("無法傳送批次工作。");
            changed = true;
        }
        if (stopping.isValid() && !live)
            throw std::runtime_error("已取消");
        if (!live && !pending.isEmpty()) {
            if (singleRetry)
                throw std::runtime_error("批次工作程序意外結束。");
            singleRetry = true;
            if (automaticGpu) notify({{"event", "fallback"}, {"to", "CPU"}});
            launch(retryArgs);
            live = 1;
            poolEvent();
        }
        if (!changed)
            QThread::msleep(8);
    }
    if (stopping.isValid())
        throw std::runtime_error("已取消");
    pool.finish();
    return result;
}
