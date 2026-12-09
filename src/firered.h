#pragma once
#include <QList>
#include <QString>
#include <functional>

struct SpeechSpan {
    int begin, end; // milliseconds on the original audio timeline
};

QList<SpeechSpan> detectSpeech(const qint16 *samples, int count, const QString &device,
                             const std::function<void()> &checkCancel, QString &backend);
