#include "subtitles.h"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <stdexcept>

static QString timestamp(qint64 ms, QChar separator) {
    return QString("%1:%2:%3%4%5").arg(ms/3600000,2,10,QChar('0'))
        .arg(ms/60000%60,2,10,QChar('0')).arg(ms/1000%60,2,10,QChar('0'))
        .arg(separator).arg(ms%1000,3,10,QChar('0'));
}

static QByteArray serialize(const QList<Cue> &cues, const QString &format) {
    const bool web = format == "vtt";
    QByteArray data = web ? "WEBVTT\n\n" : "";
    for (qsizetype i = 0; i < cues.size(); ++i) {
        const auto &cue = cues[i];
        if (format == "lrc") {
            data += QString("[%1:%2.%3]%4\n").arg(cue.start/60000,2,10,QChar('0'))
                .arg(cue.start/1000%60,2,10,QChar('0')).arg(cue.start/10%100,2,10,QChar('0'))
                .arg(cue.text).toUtf8();
        } else {
            QChar separator = web ? '.' : ',';
            if (!web) data += QByteArray::number(i+1) + '\n';
            data += (timestamp(cue.start,separator) + " --> " + timestamp(cue.end,separator) + "\n").toUtf8();
            data += (web ? cue.text.toHtmlEscaped() : cue.text).toUtf8() + "\n\n";
        }
    }
    return data;
}

QStringList writeSubtitles(const QList<Cue> &cues, const QStringList &formats,
                           const QFileInfo &input, const SubtitleDestination &destination,
                           const std::function<void()> &checkCancel) {
    const QString &output = destination.explicitPath;
    const QFileInfo location = output.isEmpty() ? input : QFileInfo(output);
    QDir dir = destination.directory.isEmpty() ? location.absoluteDir() : QDir(destination.directory);
    QString stem = location.completeBaseName();
    if (output.isEmpty()) stem += destination.automaticSuffix;
    if (!output.isEmpty() && !subtitleFormats.contains(location.suffix().toLower()))
        stem = location.fileName();
    QTemporaryDir staging(dir.filePath(".poachicken-XXXXXX"));
    if (!staging.isValid()) throw std::runtime_error("無法在輸出資料夾建立暫存檔。");
    for (const auto &format : formats) {
        QFile f(staging.filePath(format));
        QByteArray data = serialize(cues,format);
        if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.flush())
            throw std::runtime_error("無法寫入字幕，請檢查資料夾權限和磁碟空間。");
    }

    for (int version = 1; ; ++version) {
        checkCancel();
        QString name = version == 1 ? stem : stem + QString(" (%1)").arg(version);
        QStringList destinations;
        bool occupied = false;
        for (const QString &format : formats) {
            QString dest = formats.size() == 1 && !output.isEmpty()
                ? location.absoluteFilePath() : dir.filePath(name + "." + format);
            destinations.append(dest);
            if (QFileInfo::exists(dest)) occupied = true;
        }
        if (!occupied) {
            qsizetype published = 0;
            while (published < formats.size() &&
                   QFile::rename(staging.filePath(formats[published]), destinations[published]))
                ++published;
            if (published == formats.size()) return destinations;
            // Another job can claim a name after the existence check. Undo our
            // partial group before retrying so every export shares one suffix.
            occupied = QFileInfo::exists(destinations[published]);
            while (published > 0) {
                --published;
                if (!QFile::rename(destinations[published],staging.filePath(formats[published])))
                    throw std::runtime_error("部分字幕已儲存，請檢查輸出資料夾。");
            }
        }
        if (!occupied || !output.isEmpty())
            throw std::runtime_error("無法儲存字幕，請檢查輸出路徑及同名檔案。");
    }
}
