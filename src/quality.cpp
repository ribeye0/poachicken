#include "quality.h"
#include "qualitywindows.h"
#include <algorithm>
#include <stdexcept>
#include <utility>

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

QString normalizedWording(const QString &text) {
    QString words = letters(text.normalized(QString::NormalizationForm_KC));
    for (const auto &[from, to] : {std::pair{"您", "你"}, {"前輩", "前辈"}, {"学长", "前辈"},
                                  {"怎麼", "怎么"}, {"為什麼", "为什么"}, {"为何", "为什么"},
                                  {"抱歉", "对不起"}, {"不好意思", "对不起"}, {"多谢", "谢谢"}})
        words.replace(QString::fromUtf8(from), QString::fromUtf8(to));
    return words;
}

double wordingSimilarity(const QString &a, const QString &b) {
    if (std::min(a.size(), b.size()) < 2) return 0;
    if (a == b) return 1;
    // Recognize reordered phrases only when both characters and adjacent pairs agree.
    if (a.size() == b.size() && a.size() >= 4 && std::is_permutation(a.begin(), a.end(), b.begin())) {
        qsizetype sharedPairs = 0;
        for (qsizetype i = 1; i < a.size(); ++i)
            if (b.contains(a.mid(i - 1, 2))) ++sharedPairs;
        if (2 * sharedPairs >= a.size() - 1) return 1;
    }
    return similarity(a, b);
}

QList<Cue> reviewAdjacentTranslations(const QList<Cue> &cues, const QList<SpeechSpan> &speech,
                                      whisper_context *ctx, whisper_full_params params, const float *samples,
                                      int count, const std::function<void()> &checkCancel) {
    QList<Cue> kept;
    qsizetype span = 0;
    for (qsizetype i = 0; i < cues.size(); ++i) {
        checkCancel();
        const Cue &cue = cues[i];
        kept.append(cue);
        while (span < speech.size() && speech[span].end <= cue.start) ++span;
        if (i + 1 == cues.size() || span == speech.size() || speech[span].begin < cue.end) continue;

        const Cue &next = cues[i + 1];
        if (next.start - cue.end > 2000) continue;
        auto nextSpeech = span;
        while (nextSpeech < speech.size() && speech[nextSpeech].end <= next.start) ++nextSpeech;
        if (nextSpeech == speech.size() || speech[nextSpeech].begin >= next.end) continue;
        const QString firstWords = normalizedWording(cue.text);
        const QString nextWords = normalizedWording(next.text);
        if (wordingSimilarity(firstWords, nextWords) < 0.82) continue;

        // Keep the two review clips disjoint so the later utterance cannot confirm the first.
        const int firstStart = int(std::max<qint64>(i ? cues[i - 1].end : 0, cue.start - 350));
        const int firstEnd = int(std::min<qint64>({next.start, speech[span].begin, cue.end + 350}));
        const int nextStart = int(std::max<qint64>(firstEnd, next.start - 350));
        const int nextEnd = int(std::min<qint64>({count / 16, next.end + 500,
                                                  i + 2 < cues.size() ? cues[i + 2].start : next.end + 500}));
        if (firstEnd - firstStart < 1100 || nextEnd - nextStart < 1100) continue;
        const auto firstRead = decode(ctx, params, samples, count, firstStart, firstEnd, checkCancel);
        if (std::any_of(firstRead.begin(), firstRead.end(), [&](const Line &line) {
            const QString words = normalizedWording(line.text);
            return wordingSimilarity(words, firstWords) >= 0.60 || wordingSimilarity(words, nextWords) >= 0.60;
        })) continue;
        const auto nextRead = decode(ctx, params, samples, count, nextStart, nextEnd, checkCancel);
        if (std::any_of(nextRead.begin(), nextRead.end(), [&](const Line &line) {
            return wordingSimilarity(normalizedWording(line.text), nextWords) >= 0.70;
        })) kept.removeLast();
    }
    return kept;
}
} // namespace

QList<Cue> translateQuality(whisper_context *ctx, whisper_full_params params, const float *samples,
                            int count, const QList<SpeechSpan> &speech, const std::function<void()> &checkCancel,
                            const std::function<void(int)> &progress) {
    // A translation's first timestamp may follow a long silence in any window.
    if (params.translate) params.max_initial_ts = 0.0f;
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
    if (params.translate) return reviewAdjacentTranslations(cues, speech, ctx, params, samples, count, checkCancel);
    return cues;
}
