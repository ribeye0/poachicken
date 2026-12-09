#include "quality.h"
#include "qualitywindows.h"
#include <algorithm>
#include <stdexcept>

namespace {
struct Line : Cue {
    bool shortTail;
};

QList<Line> decode(whisper_context *ctx, whisper_full_params params, const float *samples,
                   int count, int begin, int end, const std::function<void()> &checkCancel) {
    checkCancel();
    const int start = begin*16;
    const int stop = int(std::min<qint64>(count,qint64(end)*16));
    const int status = whisper_full(ctx,params,samples+start,stop-start);
    checkCancel();
    if (status != 0) throw WhisperInferenceError("推論失敗，請查看引擎訊息。");
    const int retry = poachicken_short_tail_first(ctx);
    QList<Line> lines;
    for (int i=0; i<whisper_full_n_segments(ctx); ++i) {
        const qint64 a = begin+whisper_full_get_segment_t0(ctx,i)*10;
        const qint64 b = std::min<qint64>(stop/16,begin+whisper_full_get_segment_t1(ctx,i)*10);
        const QString text = QString::fromUtf8(whisper_full_get_segment_text(ctx,i)).simplified();
        if (a<b && !text.isEmpty()) lines.append({{a,b,text},retry>=0 && i>=retry});
    }
    return lines;
}

QString letters(const QString &text) {
    QString normalized;
    for (auto c : text) if (c.isLetterOrNumber()) normalized += c.toLower();
    return normalized;
}

// Compare character order to allow small changes of wording in a second translation.
double similarity(const QString &left, const QString &right) {
    const QString a = letters(left), b = letters(right);
    if (a.isEmpty() || b.isEmpty()) return 0;
    if (a == b) return 1;
    if (std::min(a.size(),b.size()) < 2) return 0;
    QList<int> row(b.size()+1,0);
    for (auto c : a) {
        int prev = 0;
        for (qsizetype j=1; j<=b.size(); ++j) {
            int old = row[j];
            row[j] = c==b[j-1] ? prev+1 : std::max(old,row[j-1]);
            prev = old;
        }
    }
    return 2.0*row.last()/(a.size()+b.size());
}

bool corroborate(const Line &line, QList<Line> &confirmation) {
    qsizetype best = -1;
    double bestScore = 0;
    for (qsizetype j=0; j<confirmation.size(); ++j) {
        const auto &other = confirmation[j];
        if (other.shortTail || other.end+750<line.start || line.end+750<other.start) continue;
        double score = similarity(line.text,other.text);
        if (score >= 0.65 && score > bestScore) {
            best = j;
            bestScore = score;
        }
    }
    if (best < 0) return false;
    confirmation.removeAt(best);
    return true;
}
} // namespace

QList<Cue> translateQuality(whisper_context *ctx, whisper_full_params params, const float *samples,
                            int count, const QList<SpeechSpan> &speech, const std::function<void()> &checkCancel,
                            const std::function<void(int)> &progress) {
    const int duration = count/16 + int(count%16!=0);
    const auto windows = quality::planWindows(speech,duration);
    params.progress_callback = nullptr; // Report file progress across primary and verification windows.
    QList<Cue> cues;
    for (const auto &w : windows) {
        QList<Line> owned;
        qint64 left = w.end, right = w.begin;
        for (const auto &line : decode(ctx,params,samples,count,w.begin,w.end,checkCancel)) {
            const qint64 mid = (line.start+line.end)/2;
            if (mid < w.begin+1000*w.overlapsPrevious || mid >= w.end-1000*w.overlapsNext) continue;
            owned.append(line);
            if (!w.hasSpeech || line.shortTail) {
                left = std::min(left,line.start);
                right = std::max(right,line.end);
            }
        }
        const int checkStart = std::clamp(int((left+right)/2)-15000,0,std::max(0,duration-30000));
        const int checkEnd = std::min(duration,checkStart+30000);
        const bool verify = right>left && (checkStart!=w.begin || checkEnd!=w.end);
        QList<Line> confirmation;
        if (verify) confirmation = decode(ctx,params,samples,count,checkStart,checkEnd,checkCancel);
        for (const auto &line : owned) {
            if (verify && (!w.hasSpeech || line.shortTail) && !corroborate(line,confirmation)) continue;
            const qint64 start = cues.isEmpty() ? line.start : std::max(cues.last().end,line.start);
            if (start < line.end) cues.append({start,line.end,line.text});
        }
        progress(int(qint64(w.end)*100/duration));
    }
    return cues;
}
