#pragma once
#include "storagepaths.h"

inline const QString defaultDownloadSource = QStringLiteral("auto");
inline const QString defaultProcessingMode = QStringLiteral("quality");

enum class SubtitleTask { Translate, Transcribe };

inline qint64 modelBytes(const QString &precision, SubtitleTask task) {
    if (task == SubtitleTask::Transcribe) return precision == "f16" ? 1624904852LL : 874537652LL;
    return precision == "f16" ? 3094623708LL : 1656129708LL;
}
inline QString modelName(const QString &precision, SubtitleTask task) {
    if (task == SubtitleTask::Transcribe) return precision == "f16" ? "ja-760m-f16.bin" : "ja-760m-q8_0.bin";
    return precision == "f16" ? QStringLiteral("ja-zh-f16.bin") : QStringLiteral("ja-zh-q8_0.bin");
}
inline QString publishedModelId(SubtitleTask task) {
    return task == SubtitleTask::Transcribe ? "whisper-ja-760M" : "whisper-large-v2-translate-zh-v0.2-st";
}
inline QString publishedModelName(const QString &precision, SubtitleTask task) {
    return publishedModelId(task) + (precision == "f16" ? "-f16.bin" : "-q8_0.bin");
}
inline QString sourceWeightsPath(SubtitleTask task) {
    const QString name = task == SubtitleTask::Transcribe ? "ja-760-c20dcc9.safetensors" : "cc6f017-model.safetensors";
    return QDir(modelDirectory()).filePath(name);
}
inline QString modelPath(const QString &precision, SubtitleTask task, bool requireSize = true) {
    const QDir dir(modelDirectory());
    for (const auto &name : {modelName(precision,task),publishedModelName(precision,task)}) {
        const QFileInfo file(dir.filePath(name));
        if (file.isFile() && (!requireSize || (file.isReadable() && file.size() == modelBytes(precision,task))))
            return file.absoluteFilePath();
    }
    return {};
}
inline QString localModelCandidate(const QString &precision, SubtitleTask task) {
    const QString usable = modelPath(precision,task);
    return usable.isEmpty() ? modelPath(precision,task,false) : usable;
}
inline QString programPath(QString name) {
#ifdef Q_OS_WIN
    name += ".exe";
#endif
    const QString sibling = QCoreApplication::applicationDirPath() + "/" + name;
    if (QFileInfo(sibling).isExecutable()) return sibling;
    return portableRoot().isEmpty() ? QStandardPaths::findExecutable(name) : QString{};
}
