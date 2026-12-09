#pragma once

#include <QFileInfo>
#include <QStringList>
#include <functional>

struct Cue {
    qint64 start, end; // milliseconds from the start of the media
    QString text;
};

// The first format is the default for both the GUI and the CLI.
inline const QStringList subtitleFormats{"vtt", "srt", "lrc"};

struct SubtitleDestination {
    QString explicitPath; // Exact filename for one format, or common stem for multiple formats.
    QString directory;    // Overrides the media directory for automatic filenames.
    QString automaticSuffix;
};

QStringList writeSubtitles(const QList<Cue> &cues, const QStringList &formats,
                           const QFileInfo &input, const SubtitleDestination &destination,
                           const std::function<void()> &checkCancel);
