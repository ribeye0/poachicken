#pragma once
#include "storagepaths.h"
#include <QFile>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QVBoxLayout>
#include <QVersionNumber>
#include <functional>

class UpdateControls : public QWidget {
  public:
    UpdateControls(std::function<void()> restart, QWidget *parent = nullptr)
        : QWidget(parent), closeForInstall(std::move(restart)) {
        auto *layout = new QHBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        message.setWordWrap(true);
        message.setTextFormat(Qt::PlainText);
        layout->addWidget(&message, 1);
        layout->addWidget(&button);
        connect(&button, &QPushButton::clicked, this, [this] {
            if (state == Ready)
                install();
            else if (state == Available)
                start(true);
            else
                start(false);
        });
        connect(&worker, &QProcess::readyReadStandardOutput, this, [this] { readEvents(); });
        connect(&worker, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart)
                fail(worker.errorString());
        });
        connect(&worker, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
            readEvents();
            if (state == Checking || state == Downloading)
                fail(worker.errorString());
            render();
        });
        if (!portableRoot().isEmpty()) {
            QFile ready(cache().filePath("ready.json"));
            if (ready.open(QIODevice::ReadOnly)) {
                auto m = QJsonDocument::fromJson(ready.read(8192)).object();
                version = m["version"].toString();
                auto sha = m["sha256"].toString();
                if (QVersionNumber::fromString(version) > QVersionNumber::fromString(current()) &&
                    sha.size() == 64 && !sha.contains('/') && !sha.contains('\\') &&
                    QFileInfo(cache().filePath(sha + ".package")).isFile())
                    state = Ready;
            }
            QFile failure(cache().filePath("failure.txt"));
            if (failure.open(QIODevice::ReadOnly)) {
                detail = QString::fromUtf8(failure.read(1024));
                failure.close();
                failure.remove();
                state = Error;
            }
        }
        render();
    }
    ~UpdateControls() override {
        worker.disconnect(this);
        if (worker.state() != QProcess::NotRunning) {
            worker.kill();
            worker.waitForFinished(3000);
        }
    }
    void setBusy(bool busy) {
        appBusy = busy;
        render();
    }
    void render() {
        const auto tr = [](const char *s) { return QCoreApplication::translate("Poachicken", s); };
        QString text, action = tr("檢查更新");
        switch (state) {
        case Idle:
            text = "Poachicken " + current();
            break;
        case Checking:
            text = tr("正在檢查更新…");
            break;
        case Current:
            text = tr("目前已是最新版（%1）").arg(current());
            break;
        case Available:
            text = tr("新版 %1 · %2 MB").arg(version).arg(size / 1000000);
            action = tr("下載更新");
            break;
        case Downloading:
            text = tr("下載更新中　%1 / %2 MB").arg(received / 1000000).arg(size / 1000000);
            break;
        case Ready:
            text = appBusy ? tr("更新已下載，工作結束後即可安裝。") : tr("新版 %1 已準備好。").arg(version);
            action = tr("安裝並重新啟動");
            break;
        case Error:
            text =
                tr("更新失敗：%1").arg(detail.contains("HTTP 404") ? tr("找不到可存取的正式版本。") : detail);
            break;
        }
        button.setText(action);
        button.setEnabled(worker.state() == QProcess::NotRunning && state != Checking &&
                          state != Downloading && !(state == Ready && appBusy));
        message.setText(text);
    }

  private:
    enum State { Idle, Checking, Available, Downloading, Ready, Current, Error };
    State state = Idle;
    QLabel message;
    QPushButton button;
    QProcess worker;
    QByteArray buffer;
    QString version, detail;
    qint64 size = 0, received = 0;
    bool appBusy = false;
    std::function<void()> closeForInstall;
    static QString current() { return QStringLiteral(POACHICKEN_VERSION); }
    static QDir cache() { return QDir(toolDirectory().filePath("cache/updates")); }
    static QString helperName() {
#ifdef Q_OS_WIN
        return QStringLiteral("poachicken-update.exe");
#else
        return QStringLiteral("poachicken-update");
#endif
    }
    static QString helper() { return QDir(QCoreApplication::applicationDirPath()).filePath(helperName()); }
    void fail(QString reason) {
        detail = std::move(reason);
        state = Error;
        render();
    }
    void start(bool download) {
        state = download ? Downloading : Checking;
        QStringList args{download ? "download" : "check", portableRoot()};
        if (download)
            args.append(version);
        received = 0;
        buffer.clear();
        render();
        worker.start(helper(), args);
    }
    void readEvents() {
        buffer += worker.readAllStandardOutput();
        qsizetype end;
        while ((end = buffer.indexOf('\n')) >= 0) {
            const auto obj = QJsonDocument::fromJson(buffer.left(end)).object();
            buffer.remove(0, end + 1);
            const auto event = obj["event"].toString();
            if (event == "current")
                state = Current;
            else if (event == "available") {
                state = Available;
                version = obj["version"].toString();
                size = obj["size"].toInteger();
            } else if (event == "progress") {
                received = obj["bytes"].toInteger();
                size = obj["size"].toInteger();
            } else if (event == "ready") {
                state = Ready;
                version = obj["version"].toString();
            } else if (event == "error")
                fail(obj["detail"].toString());
        }
        render();
    }
    void install() {
        if (appBusy || state != Ready)
            return;
        const QString copy = cache().filePath("install-" + helperName());
        // Windows keeps the running executable locked. Run the helper outside app/.
        if (QFileInfo::exists(copy) && !QFile::remove(copy)) {
            fail(QCoreApplication::translate("Poachicken", "無法準備更新助手。"));
            return;
        }
        if (!QFile::copy(helper(), copy) ||
            !QProcess::startDetached(copy, {"install", portableRoot()}, portableRoot())) {
            fail(QCoreApplication::translate("Poachicken", "無法啟動更新助手。"));
            return;
        }
        closeForInstall();
    }
};
