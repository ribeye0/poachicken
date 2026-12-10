#include "common.h"
#include "inputpaths.h"
#include "quality.h"
#include "hardware.h"
#include "cpu_compat.h"
#include "batchpool.h"
#include "batchresume.h"
#include <deque>
#include <future>
#include <iostream>
#include <cstring>
#include <limits>
#include <vector>
#include "download.h"
#include "worker_error.h"
#include "subtitles.h"
#include <ggml-backend.h>
#include <whisper.h>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QDirIterator>
#include <QMimeDatabase>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QSet>
#include <QThread>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <memory>
#include <stdexcept>

[[noreturn]] static void fail(const QString &s) { throw std::runtime_error(s.toUtf8().constData()); }
static void event(QJsonObject obj) {
    const auto bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact) + '\n';
    fwrite(bytes.constData(), 1, bytes.size(), stdout);
    fflush(stdout);
}
static volatile std::sig_atomic_t interrupted = 0;
static void interrupt(int) { interrupted = 1; }
static QString cancelFile;
static bool cancelled() { return interrupted || (!cancelFile.isEmpty() && QFileInfo::exists(cancelFile)); }
static void checkCancel() { if (cancelled()) fail("已取消"); }

static QByteArray runTool(const QString &name, const QStringList &args, QString *probeFailure = nullptr,
                          const QString &stdinFile = {}, const QString &workingDir = {}) {
    QString exe = programPath(name);
    if (exe.isEmpty()) {
        if (name == "opencc") fail("輸出繁體需要 OpenCC，請安裝後再試。");
        throw WorkerError("找不到 %1，請安裝 FFmpeg。",{name});
    }
    QProcess process;
    if (!stdinFile.isEmpty()) process.setStandardInputFile(stdinFile);
    if (!workingDir.isEmpty()) process.setWorkingDirectory(workingDir);
    process.start(exe, args, QIODevice::ReadOnly);
    if (!process.waitForStarted()) throw WorkerError("無法啟動 %1",{name});
    while (!process.waitForFinished(200) && process.state() != QProcess::NotRunning) {
        if (cancelled()) {
            process.kill();
            process.waitForFinished();
            checkCancel();
        }
    }
    checkCancel();
    if (probeFailure && process.exitStatus() == QProcess::NormalExit && process.exitCode() != 0) {
        *probeFailure = QString::fromUtf8(process.readAllStandardError()).trimmed().right(1000);
        if (probeFailure->isEmpty()) *probeFailure = QStringLiteral("ffprobe (%1)").arg(process.exitCode());
        return {};
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        throw WorkerError("%1 處理失敗：%2",{name,QString::fromUtf8(process.readAllStandardError()).right(1000)});
    return process.readAllStandardOutput();
}

static QJsonArray tracks(const QString &input, QString *probeFailure = nullptr) {
    QStringList args{"-v","error","-select_streams","a","-show_entries",
        "stream=index,codec_name:stream_tags=language,title:stream_disposition=default","-of","json"};
    if (probeFailure) args << "-protocol_whitelist" << "file";
    args << input;
    auto data = runTool("ffprobe",args,probeFailure);
    auto streams = QJsonDocument::fromJson(data).object()["streams"].toArray();
    if (!probeFailure && streams.isEmpty()) fail("這個檔案沒有可讀取的音軌。");
    return streams;
}
static int selectTrack(const QJsonArray &streams, QString requested, bool batch) {
    QList<int> japanese;
    int preferred = streams.first().toObject()["index"].toInt();
    for (auto entry : streams) {
        auto s = entry.toObject();
        int index = s["index"].toInt();
        if (QString::number(index) == requested) return index;
        if (s["disposition"].toObject()["default"].toInt()) preferred = index;
        auto lang = s["tags"].toObject()["language"].toString().toLower();
        if (lang == "jpn" || lang == "ja") japanese.append(index);
    }
    if (!requested.isEmpty()) fail("指定的音軌不存在。");
    if (streams.size() == 1) return preferred;
    if (japanese.size() == 1) return japanese.first();
    if (batch) return japanese.isEmpty() || japanese.contains(preferred) ? preferred : japanese.first();
    event({{"event","tracks"},{"streams",streams}});
    fail("有多個可能的音軌，請選擇日語音軌（命令列可加 --track 編號）。");
}

struct MediaFile {
    QFileInfo info;
    QJsonArray audio;
};

static QList<QFileInfo> candidates(const QStringList &inputs, bool directory, int &skipped) {
    QList<QFileInfo> files;
    QMimeDatabase mime;
    auto consider = [&](const QFileInfo &file) {
        checkCancel();
        const auto type = mime.mimeTypeForFile(file,QMimeDatabase::MatchContent);
        if (type.inherits("text/plain") || type.name().startsWith("image/")) ++skipped;
        else files.append(file);
    };
    if (directory) {
        const auto &root = inputs.first();
        if (!QFileInfo(root).isReadable()) fail("無法讀取資料夾。");
        QDirIterator it(root,QDir::Files | QDir::Hidden | QDir::NoSymLinks,QDirIterator::Subdirectories);
        event({{"event","batch-scan"},{"found",0}});
        while (it.hasNext()) consider(QFileInfo(it.next()));
    } else {
        for (const auto &path : inputs) {
            if (QFileInfo(path).isDir()) fail("請選擇多個檔案或單一資料夾。");
            consider(QFileInfo(path));
        }
    }
    std::sort(files.begin(),files.end(),[](const QFileInfo &a,const QFileInfo &b) {
        return a.filePath() < b.filePath();
    });
    return files;
}

struct MediaProbe {
    QJsonArray streams;
    QString error;
};

static MediaProbe probeCandidate(const QString &path) {
    MediaProbe result;
    result.streams = tracks(path,&result.error);
    if (!result.error.isEmpty()) {
        QMimeDatabase db;
        auto media = [](const QMimeType &type) {
            return type.name().startsWith("audio/") || type.name().startsWith("video/") ||
                   type.inherits("application/ogg") || type.inherits("application/vnd.rn-realmedia") ||
                   type.inherits("application/mxf");
        };
        if (!media(db.mimeTypeForFile(path,QMimeDatabase::MatchExtension)) &&
            !media(db.mimeTypeForFile(path,QMimeDatabase::MatchContent)))
            result.error.clear();
    }
    return result;
}

static bool writableOutput(const QString &directory) {
    QTemporaryDir staging(QDir(directory).filePath(".poachicken-XXXXXX"));
    if (!staging.isValid()) return false;
    QFile file(staging.filePath("probe"));
    return file.open(QIODevice::WriteOnly) && file.write("x",1) == 1 && file.flush();
}

// At most two probes are in flight. Consume in path order so timing cannot change
// which same-named input gets the unnumbered subtitle in a shared output folder.
class BatchScanner {
public:
    QList<QFileInfo> files;
    QList<QPair<QFileInfo,QString>> errors;
    qsizetype finishedCount() const { return finished; }
    bool collect(QList<MediaFile> &ready, int &skipped, bool wait = false) {
        while (int(probes.size()) < 2 && started < files.size()) {
            auto path = files[started++].absoluteFilePath();
            probes.emplace_back(std::async(std::launch::async,[path]{ return probeCandidate(path); }));
        }
        if (!probes.empty() && (wait || probes.front().wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
            auto result = probes.front().get();
            probes.pop_front();
            const auto &file = files[finished++];
            if (!result.error.isEmpty()) errors.append({file,result.error});
            else if (result.streams.isEmpty()) ++skipped;
            else ready.append({file,result.streams});
        }
        return finished == files.size();
    }
private:
    qsizetype started = 0, finished = 0;
    std::deque<std::future<MediaProbe>> probes;
};

static qint64 availableRam() {
#ifdef Q_OS_WIN
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) return qint64(memory.ullAvailPhys);
#elif defined(Q_OS_LINUX)
    QFile meminfo("/proc/meminfo");
    if (meminfo.open(QIODevice::ReadOnly)) {
        for (const auto &line : meminfo.readAll().split('\n')) {
            if (line.startsWith("MemAvailable:")) {
                auto fields = line.simplified().split(' ');
                if (fields.size() >= 2) return fields[1].toLongLong() * 1024;
            }
        }
    }
#endif
    return -1;
}

static QList<Device> vulkanDevices() {
    QList<Device> devices;
    int index = 0;
    // Whisper counts all GPU and iGPU backends when assigning its device ordinal.
    for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
        auto d = ggml_backend_dev_get(i);
        auto type = ggml_backend_dev_type(d);
        if (type != GGML_BACKEND_DEVICE_TYPE_GPU && type != GGML_BACKEND_DEVICE_TYPE_IGPU) continue;
        const int ordinal = index++;
        QString backend = QString::fromUtf8(ggml_backend_dev_name(d));
        if (!backend.startsWith("Vulkan")) continue;
        ggml_backend_dev_props props{};
        ggml_backend_dev_get_props(d,&props);
        QString name = QString::fromUtf8(props.description);
        if (name.contains("llvmpipe",Qt::CaseInsensitive) || name.contains("SwiftShader",Qt::CaseInsensitive))
            continue;
        QString key = name;
        if (props.device_id && *props.device_id) key += " @ " + QString::fromUtf8(props.device_id);
        devices.append({ordinal,backend,name,props.memory_total ? qint64(props.memory_free) : -1,
                        type == GGML_BACKEND_DEVICE_TYPE_IGPU,key});
    }
    return devices;
}
struct BackendEvidence {
    QByteArray name;
    bool weights = false, selected = false, failed = false;
};
static void engineLog(ggml_log_level, const char *message, void *user) {
    fputs(message, stderr);
    auto &v = *static_cast<BackendEvidence *>(user);
    QByteArray line(message);
    if (v.name.isEmpty()) return;
    if (line.contains(v.name + " total size =")) v.weights = true;
    if (line.contains("whisper_backend_init_gpu: using " + v.name + " backend")) v.selected = true;
    if (line.contains("failed to initialize " + v.name + " backend")) v.failed = true;
}
struct ModelError : std::runtime_error { using std::runtime_error::runtime_error; };

struct Engine {
    QString path;
    Device device;
    BackendEvidence evidence;
    QString vadDevice;
    FireRedVad vad;
    FireRedVadSettings vadSettings;
    SubtitleTask task;
    std::vector<whisper_token> prunedTokens;
    int threads = 1;
    bool cpuFallback = false;
    std::unique_ptr<whisper_context,decltype(&whisper_free)> ctx{nullptr,whisper_free};

    Engine(QString model,Device selected,SubtitleTask task) : path(std::move(model)), device(std::move(selected)),
                                            evidence{device.backend.toUtf8()}, task(task) {
        whisper_log_set(engineLog,&evidence);
    }
    ~Engine() {
        // Finish Vulkan cleanup while the runtime and its driver are still active.
        vad.releaseDevice();
        ctx.reset();
        whisper_log_set(nullptr,nullptr);
    }
    void load() {
        auto config = whisper_context_default_params();
        config.use_gpu = device.index >= 0;
        config.gpu_device = std::max(device.index,0);
        ctx.reset(whisper_init_from_file_with_params(path.toUtf8().constData(),config));
        if (!ctx) throw ModelError(device.index < 0 ? "模型載入失敗，請檢查模型檔和可用記憶體。"
                                                  : "模型載入失敗，請檢查模型檔和可用顯存。");
        if (task == SubtitleTask::Transcribe) {
            if (whisper_model_n_vocab(ctx.get()) != 51866 || whisper_token_eot(ctx.get()) != 50257)
                throw ModelError("日文原文模式需要 whisper-ja-760M 模型。");
            prunedTokens.clear();
            for (int id=0; id<whisper_token_eot(ctx.get()); ++id)
                if (std::strcmp(whisper_token_to_str(ctx.get(),id),"[YOGURT_PRUNED]")==0)
                    prunedTokens.push_back(id);
            if (prunedTokens.size() != 50257-8631)
                throw ModelError("日文模型的詞表與 whisper-ja-760M 不符。");
        }
        if (config.use_gpu && !(evidence.weights && evidence.selected && !evidence.failed))
            throw ModelError("推論引擎無法確認 Vulkan 權重與運算裝置，請檢查驅動或選擇 CPU。");
    }
    void switchToCpu() {
        checkCancel();
        event({{"event","fallback"},{"from",device.description},{"to","CPU"}});
        vad.releaseDevice();
        ctx.reset();
        device = Device{};
        evidence = {};
        vadDevice.clear();
    }
};

static void transcribeOnce(const QFileInfo &input, int track, Engine &engine, const QStringList &formats,
                       const SubtitleDestination &destination, bool traditional, bool batch, bool quality) {
    const auto &device = engine.device;
    QElapsedTimer total;
    total.start();
    event({{"event","decode"},{"device",device.description},{"track",track}});
    QTemporaryDir work(workDirTemplate());
    if (!work.isValid()) fail("無法建立暫存目錄。");
    QFile raw(work.filePath("audio.f32"));
    QStringList args{"-v","error","-nostdin"};
    if (batch) args << "-protocol_whitelist" << "file";
    args.append({"-i",input.absoluteFilePath(),"-copyts","-start_at_zero"});
    const QStringList audioArgs{"-map",QString("0:%1").arg(track),"-af",
        "aresample=16000:async=1:first_pts=0","-ac","1","-ar","16000"};
    args << audioArgs << "-c:a" << "pcm_f32le" << "-f" << "f32le" << raw.fileName();
    QFile vadPcm(work.filePath("vad.s16"));
    if (quality) args << audioArgs << "-c:a" << "pcm_s16le" << "-f" << "s16le" << vadPcm.fileName();
    runTool("ffmpeg",args);
    if (!raw.open(QIODevice::ReadOnly) || raw.size() < 4 || raw.size()/4 > INT_MAX) fail("音軌為空或超出單檔長度上限。");
    const auto samples = reinterpret_cast<const float *>(raw.map(0,raw.size()));
    if (!samples) fail("無法讀取音軌暫存檔。");
    const int count = int(raw.size()/4);
    if (std::none_of(samples,samples+count,[](float s) { return std::abs(s) > 1e-6f; }))
        fail("音軌是靜音，沒有可產生字幕的語音。");
    const qint64 duration = qint64(count)*1000/16000;
    QElapsedTimer timer;
    timer.start();
    if (!engine.ctx) {
        event({{"event","loading"},{"device",device.description},{"duration_ms",duration}});
        engine.load();
    }
    const auto loadMs = timer.restart();
    checkCancel();
    event({{"event","running"},{"task",engine.task==SubtitleTask::Transcribe ? "transcribe" : "translate"},{"mode",quality ? "quality" : "speed"},{"device",device.description},{"backend",device.index >= 0 ? device.backend : "CPU"},{"duration_ms",duration},{"threads",engine.threads}});
    auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
    params.no_context = true; // Each file starts with a fresh prompt history.
    params.language = "ja";
    params.translate = engine.task == SubtitleTask::Translate;
    if (!params.translate) {
        params.logits_filter_callback_user_data = &engine.prunedTokens;
        params.logits_filter_callback = [](whisper_context *,whisper_state *,const whisper_token_data *,int,
                                           float *logits,void *user) {
            for (auto id : *static_cast<const std::vector<whisper_token> *>(user))
                logits[id] = -std::numeric_limits<float>::infinity();
        };
    }
    params.temperature_inc = 0;
    params.greedy.best_of = 1;
    params.n_threads = engine.threads;
    params.print_progress = params.print_realtime = params.print_timestamps = false;
    params.progress_callback = [](whisper_context *,whisper_state *,int pct,void *) {
        event({{"event","progress"},{"percent",pct}});
    };
    params.abort_callback = [](void *) { return cancelled(); };
    QList<Cue> cues;
    poachicken_set_overlap(engine.ctx.get(),quality ? 0 : 200);
    if (quality) {
        if (!vadPcm.open(QIODevice::ReadOnly) || vadPcm.size()!=qint64(count)*2)
            fail("FireRedVAD 音軌長度不符。");
        auto pcm=vadPcm.map(0,vadPcm.size());
        if (!pcm) fail("無法讀取音軌暫存檔。");
        QString vadBackend;
        const auto speech=engine.vad.detectSpeech(reinterpret_cast<const qint16 *>(pcm),count,engine.vadDevice,engine.vadSettings,checkCancel,vadBackend);
        event({{"event","vad"},{"backend",vadBackend},{"segments",speech.size()},
               {"threshold",engine.vadSettings.threshold},{"silence_ms",engine.vadSettings.silenceMs}});
        vadPcm.unmap(pcm);
        vadPcm.close();
        vadPcm.remove();
        cues = translateQuality(engine.ctx.get(),params,samples,count,speech,checkCancel,[](int pct) {
            event({{"event","progress"},{"percent",pct}});
        });
    } else {
        int status = whisper_full(engine.ctx.get(),params,samples,count);
        checkCancel();
        if (status != 0) throw WhisperInferenceError("推論失敗，請查看引擎訊息。");
        qint64 previous = 0;
        for (int i = 0; i < whisper_full_n_segments(engine.ctx.get()); ++i) {
            QString text = QString::fromUtf8(whisper_full_get_segment_text(engine.ctx.get(),i)).simplified();
            qint64 start = std::max<qint64>(previous,whisper_full_get_segment_t0(engine.ctx.get(),i)*10);
            qint64 stop = std::min<qint64>(duration,whisper_full_get_segment_t1(engine.ctx.get(),i)*10);
            if (text.isEmpty() || stop <= start) continue;
            cues.append({start,stop,text});
            previous = stop;
        }
    }
    const auto inferenceMs = timer.elapsed();
    if (cues.isEmpty()) fail("沒有辨識到可產生字幕的語音。");
    if (traditional && engine.task == SubtitleTask::Translate) {
        QFile original(work.filePath("segments.txt"));
        if (!original.open(QIODevice::WriteOnly)) fail("無法寫入字幕暫存檔。");
        for (const Cue &cue : cues) {
            const auto line = cue.text.toUtf8() + '\n';
            if (original.write(line) != line.size()) fail("無法寫入字幕暫存檔。");
        }
        if (!original.flush()) fail("無法寫入字幕暫存檔。");
        original.close();
        const QDir dictionaries(QCoreApplication::applicationDirPath() + "/share/opencc");
        const QString workingDir = dictionaries.exists("s2tw.json") ? dictionaries.path() : QString{};
        auto converted = QString::fromUtf8(runTool("opencc",{"-c","s2tw.json"},nullptr,original.fileName(),workingDir)).split('\n');
        if (!converted.isEmpty() && converted.last().isEmpty()) converted.removeLast();
        if (converted.size() != cues.size()) fail("繁體字形轉換失敗。");
        for (qsizetype i = 0; i < cues.size(); ++i) cues[i].text = converted[i].trimmed();
    }
    const auto files = writeSubtitles(cues,formats,input,destination,checkCancel);
    event({{"event","done"},{"output",files.first()},{"outputs",QJsonArray::fromStringList(files)},{"cues",cues.size()},
           {"load_ms",loadMs},{"inference_ms",inferenceMs},{"total_ms",total.elapsed()}});
}

// Model and inference failures occur before any subtitle is written. Restart the
// complete file so earlier windows from an interrupted GPU run are discarded.
static void transcribe(const QFileInfo &input, int track, Engine &engine, const QStringList &formats,
                       const SubtitleDestination &destination, bool traditional, bool batch, bool quality) {
    auto run = [&]{ transcribeOnce(input,track,engine,formats,destination,traditional,batch,quality); };
    try {
        run();
        return;
    } catch (const ModelError &) {
        if (!engine.cpuFallback || engine.device.index < 0) throw;
    } catch (const WhisperInferenceError &) {
        if (!engine.cpuFallback || engine.device.index < 0) throw;
    }
    engine.switchToCpu();
    run();
}

static QJsonObject errorEvent(const std::exception &e) {
    QJsonObject problem{{"event","error"},{"message",QString::fromUtf8(e.what())}};
    if (auto detail = dynamic_cast<const WorkerError *>(&e)) {
        problem["source"] = detail->source;
        problem["args"] = QJsonArray::fromStringList(detail->arguments);
    }
    return problem;
}

static int execute(QCommandLineParser &p) {
    cancelFile = p.value("cancel-file");
    const QString taskName = p.value("task").toLower();
    if (taskName!="translate" && taskName!="transcribe") fail("--task 須為 translate 或 transcribe。");
    const SubtitleTask task = taskName=="transcribe" ? SubtitleTask::Transcribe : SubtitleTask::Translate;
    const QString mode = p.value("mode").toLower();
    if (mode != "quality" && mode != "speed") fail("處理模式須為 quality 或 speed。");
    const bool quality = mode == "quality";
    const QString precision=p.value("precision").toLower();
    if (precision!="q8" && precision!="f16") fail("模型精度須為 Q8 或 F16。");
    const QString provider=p.value("download-source").toLower();
    if (provider!="auto" && provider!="modelscope" && provider!="huggingface")
        fail("--download-source 須為 auto、modelscope 或 huggingface。");
    if (p.isSet("import-model")) {
        const auto path = importModel(p.value("import-model"),cancelled);
        event({{"event","model-imported"},{"model",path}});
        return 0;
    }
    if (p.isSet("verify-model")) {
        const auto path = localModelCandidate(precision,task);
        if (path.isEmpty()) { event({{"event","model-missing"}}); return 1; }
        if (!verifyModel(path,precision,task,cancelled)) {
            event({{"event","model-invalid"},{"model",path}});
            return 1;
        }
        event({{"event","model-ready"},{"model",path}});
        return 0;
    }
    if (p.isSet("download-model")) {
        QString path = downloadModel(precision,task,provider,cancelled,[](const QString &source) {
            event({{"event","download-source"},{"source",source}});
        },[](qint64 done,qint64 size) {
            event({{"event","download"},{"bytes",done},{"size",size}});
        });
        event({{"event","model-ready"},{"model",path}});
        return 0;
    }
    const int cores = std::clamp(QThread::idealThreadCount(),1,GGML_MAX_N_THREADS);
    const qint64 ram = availableRam();
    if (p.isSet("devices")) {
        QJsonArray entries;
        for (const auto &d : vulkanDevices())
            entries.append(QJsonObject{{"index",d.index},{"name",d.description},{"key",d.key},
                {"integrated",d.integrated},{"free_bytes",d.freeBytes}});
        event({{"event","devices"},{"devices",entries},{"logical_threads",cores},{"available_ram",ram}});
        return 0;
    }
    const bool worker = p.isSet("pool-worker");
    QStringList paths = p.positionalArguments();
    if (p.isSet("input-list")) {
        QFile list(p.value("input-list"));
        if (!paths.isEmpty() || !list.open(QIODevice::ReadOnly)) fail("無法讀取所選檔案清單。");
        const auto doc = QJsonDocument::fromJson(list.readAll());
        if (!doc.isArray()) fail("無法讀取所選檔案清單。");
        for (const auto value : doc.array()) {
            if (!value.isString() || value.toString().isEmpty()) fail("無法讀取所選檔案清單。");
            paths.append(value.toString());
        }
    }
    paths = uniqueMediaPaths(paths);
    if (!worker && paths.isEmpty()) fail("請選擇影音檔或資料夾。");
    const QFileInfo input(paths.value(0));
    const bool directory = paths.size() == 1 && input.isDir();
    const bool batch = directory || paths.size() > 1;
    const QDir displayRoot(directory ? input.absoluteFilePath() : input.absolutePath());
    if (!worker && !batch && !input.isFile()) throw WorkerError("找不到影音檔：%1",{QDir::toNativeSeparators(input.absoluteFilePath())});
    QStringList formats;
    for (const QString &arg : p.values("format")) {
        for (const QString &value : arg.split(',')) {
            QString format = value.trimmed().toLower();
            if (!subtitleFormats.contains(format)) fail("輸出格式須為 VTT、SRT 或 LRC。");
            if (!formats.contains(format)) formats.append(format);
        }
    }
    SubtitleDestination destination{p.value("output"),p.value("output-dir"),task==SubtitleTask::Transcribe ? ".ja" : ""};
    if (p.isSet("output-dir")) {
        if (p.isSet("output")) fail("--output 和 --output-dir 只能擇一。");
        if (destination.directory.isEmpty()) fail("請指定字幕儲存資料夾。");
        destination.directory = QDir(destination.directory).absolutePath();
    }
    const QString extension = QFileInfo(destination.explicitPath).suffix().toLower();
    if (formats.isEmpty()) formats << (subtitleFormats.contains(extension) ? extension : subtitleFormats.first());
    if (formats.size() == 1 && subtitleFormats.contains(extension) && extension != formats.first())
        fail("輸出檔案的副檔名與選取的格式不同。");
    QString model = p.value("model");
    if (model.isEmpty()) model = modelPath(precision,task);
    QList<MediaFile> files;
    BatchScanner scanner;
    int skipped = 0, reused = 0;
    bool scanned = false;
    auto sortedFormats = formats;
    sortedFormats.sort();
    FireRedVadSettings vadSettings;
    bool valid = false;
    vadSettings.threshold = p.value("vad-threshold").toDouble(&valid);
    if (!valid || !(vadSettings.threshold >= 0 && vadSettings.threshold <= 1))
        fail("--vad-threshold 須為 0 到 1 之間的數值。");
    vadSettings.silenceMs = p.value("vad-silence-ms").toInt(&valid);
    if (!valid || vadSettings.silenceMs < FireRedVadSettings::minSilenceMs || vadSettings.silenceMs > FireRedVadSettings::maxSilenceMs)
        fail("--vad-silence-ms 須為 10 到 2000 之間的整數。");
    // Regenerate quality translations with unrestricted initial timestamps.
    const int outputRevision = quality && task == SubtitleTask::Translate ? 4 : 1;
    QJsonArray receiptSettings{outputRevision,taskName,mode,fileIdentity(QFileInfo(model)),p.value("track"),
                            p.isSet("traditional"),p.isSet("vad-cpu") ? "cpu" : p.value("vad"),
                            receiptFilePath(destination.directory),QJsonArray::fromStringList(sortedFormats)};
    // Receipts without VAD fields always represent the original 0.40 / 350 ms settings.
    if (quality && (vadSettings.threshold != 0.40 || vadSettings.silenceMs != 350)) {
        receiptSettings.append(vadSettings.threshold);
        receiptSettings.append(vadSettings.silenceMs);
    }
    BatchReceipts receipts(receiptSettings);
    QHash<QString,QString> receiptPaths;
    int readFailures = 0;
    auto reportProbeErrors = [&] {
        for (const auto &[file,reason] : std::as_const(scanner.errors)) {
            event({{"event","batch-file-error"},{"phase","probe"},
                   {"file",displayRoot.relativeFilePath(file.absoluteFilePath())},
                   {"source","無法讀取影音檔：%1"},{"args",QJsonArray{reason}},
                   {"message",QString("無法讀取影音檔：%1").arg(reason)}});
            ++readFailures;
        }
        scanner.errors.clear();
    };
    auto summary = [&](int completed,int failed) {
        failed += readFailures;
        QJsonObject msg{{"event","batch-done"},{"completed",completed},{"failed",failed},
                        {"skipped",skipped},{"total",completed+failed+reused}};
        if (reused) msg["reused"] = reused;
        event(msg);
    };
    if (batch) {
        if (!destination.explicitPath.isEmpty()) fail("批次處理請省略 --output，或用 --output-dir 指定字幕資料夾。");
        const auto all = candidates(paths,directory,skipped);
        QStringList priorOutputs;
        for (const auto &file : all) {
            checkCancel();
            const auto receipt = receipts.receiptPath(file);
            receiptPaths.insert(file.absoluteFilePath(),receipt);
            const auto paths = p.isSet("redo") ? QStringList{} : receipts.verifiedOutputs(receipt);
            if (paths.isEmpty()) scanner.files.append(file);
            else { ++reused; priorOutputs.append(paths); }
        }
        auto findFirstAudio = [&] {
            while (files.isEmpty() && !scanned) {
                checkCancel();
                scanned = scanner.collect(files,skipped,true);
            }
        };
        findFirstAudio();
        if (reused && !files.isEmpty() && p.isSet("batch-decision")) {
            event({{"event","batch-review"},{"reused",reused},{"pending",scanner.files.size()-scanner.finishedCount()+files.size()}});
            QFile answer(p.value("batch-decision"));
            while (!answer.open(QIODevice::ReadOnly)) { checkCancel(); QThread::msleep(50); }
            const auto action = answer.readAll();
            if (action == "redo") {
                reused = 0;
                skipped -= scanner.finishedCount() - files.size() - scanner.errors.size();
                scanner = BatchScanner{};
                scanner.files = all;
                files.clear();
                scanned = false;
                findFirstAudio();
            }
            else if (action != "resume") fail("已取消");
        }
        if (reused) event({{"event","batch-resume"},{"reused",reused},{"outputs",QJsonArray::fromStringList(priorOutputs)}});
        reportProbeErrors();
        if (files.isEmpty()) { summary(0,0); return readFailures ? 1 : 0; }
    } else if (!worker) {
        files.append({input,tracks(input.absoluteFilePath())});
    }
    if (!worker) {
        QString blocked;
        if (!destination.directory.isEmpty()) {
            if (!QDir().mkpath(destination.directory) || !writableOutput(destination.directory))
                blocked = destination.directory;
        } else if (!batch) {
            const auto folder = destination.explicitPath.isEmpty() ? input.absolutePath() :
                                QFileInfo(destination.explicitPath).absolutePath();
            if (!writableOutput(folder)) blocked = folder;
        } else {
            QSet<QString> folders, unwritable;
            for (const auto &file : std::as_const(scanner.files)) folders.insert(file.absolutePath());
            for (const auto &folder : std::as_const(folders)) {
                checkCancel();
                if (!writableOutput(folder)) unwritable.insert(folder);
            }
            // A read-only folder containing only artwork or other non-media needs no output.
            // Keep streaming discovery on the normal path, but resolve uncertain destinations
            // before starting any worker, so the user can switch the whole batch safely.
            if (!unwritable.isEmpty()) {
                while (!scanned) {
                    checkCancel();
                    scanned = scanner.collect(files,skipped,true);
                }
                reportProbeErrors();
                for (const auto &file : std::as_const(files)) {
                    if (unwritable.contains(file.info.absolutePath())) { blocked = file.info.absolutePath(); break; }
                }
            }
        }
        if (!blocked.isEmpty()) {
            auto error = errorEvent(WorkerError("無法建立或寫入字幕資料夾：%1",{QDir::toNativeSeparators(blocked)}));
            error["code"] = "output-unwritable";
            error["directory"] = blocked;
            event(error);
            return 1;
        }
    }
    if (!QFileInfo(model).isFile()) fail("找不到所選模型，可先用 --download-model 準備，或用 --model 指定檔案。");
    const qint64 modelBytes = QFileInfo(model).size();
    const bool pinned = p.isSet("device") || p.isSet("device-key");
    const bool automatic = !pinned && !p.isSet("cpu");
    if ((pinned && p.isSet("cpu")) || (p.isSet("device") && p.isSet("device-key")))
        fail("請只選擇一個推論裝置。");
    Device device;
    if (!p.isSet("cpu")) {
        const auto devices = vulkanDevices();
        if (automatic) device = hardware::automaticDevice(devices,modelBytes,ram);
        else {
            for (const auto &d : devices) {
                if (p.isSet("device-key") ? d.key == p.value("device-key") : QString::number(d.index) == p.value("device")) {
                    if (device.index >= 0) fail("裝置名稱重複，請用 --device 指定編號。");
                    device = d;
                }
            }
            if (device.index < 0) fail("找不到指定的 Vulkan 顯卡，請重新偵測裝置。");
        }
    }
    auto limit = [&](const char *option, int maximum) {
        if (!p.isSet(option)) return 0;
        bool valid = false;
        int value = p.value(option).toInt(&valid);
        if (!valid || value < 1 || value > maximum)
            throw WorkerError("--%1 的範圍是 1 到 %2。",{option,QString::number(maximum)});
        return value;
    };
    int jobsLimit = limit("jobs",hardware::maxWorkers);
    int threadsLimit = limit("threads",GGML_MAX_N_THREADS);
    QString vad = p.value("vad").toLower();
    if (p.isSet("vad-cpu")) {
        if (p.isSet("vad") && vad != "cpu") fail("FireRedVAD 設定衝突。");
        vad = "cpu";
    }
    if (vad != "auto" && vad != "cpu" && vad != "vulkan") fail("FireRedVAD 後端須為 auto、cpu 或 vulkan。");
    const auto plan = hardware::plan(device,modelBytes,ram,cores,batch ? int(scanner.files.size()) : 1,jobsLimit,threadsLimit);
    if (!worker)
        event({{"event","hardware"},{"device",device.description},{"threads",plan.threads},{"workers",plan.workers}});
    bool supervised = batch;
#ifdef Q_OS_WIN
    // Some Windows Vulkan drivers terminate the process instead of returning an error.
    // Keep the dispatcher alive so it can retry the unfinished input on CPU.
    supervised |= !worker && automatic && device.index >= 0;
#endif
    if (supervised) {
        QList<PoolJob> jobs;
        auto appendJob = [&](QList<PoolJob> &target, const MediaFile &f) {
            QDir out=destination.directory.isEmpty() ? f.info.absoluteDir() : QDir(destination.directory);
            target.append({f.info.absoluteFilePath(),displayRoot.relativeFilePath(f.info.absoluteFilePath()),
                out.absoluteFilePath(f.info.completeBaseName()).normalized(QString::NormalizationForm_C).toCaseFolded(),f.audio,!batch});
        };
        for (const auto &f : files) appendJob(jobs,f);
        auto collect = [&](QList<PoolJob> &target) {
            QList<MediaFile> ready;
            scanned = scanner.collect(ready,skipped);
            reportProbeErrors();
            for (const auto &f : ready) appendJob(target,f);
            return scanned;
        };
        QStringList args{"--task",taskName,"--mode",mode,"--model",model,"--format",formats.join(','),"--threads",QString::number(plan.threads),"--vad",vad,
                         "--vad-threshold",p.value("vad-threshold"),"--vad-silence-ms",p.value("vad-silence-ms")};
        if (!batch) args << "--track" << QString::number(selectTrack(files.first().audio,p.value("track"),false));
        else if (p.isSet("track")) args << "--track" << p.value("track");
        if (!destination.explicitPath.isEmpty()) args << "--output" << destination.explicitPath;
        if (p.isSet("traditional")) args << "--traditional";
        if (!destination.directory.isEmpty()) args << "--output-dir" << destination.directory;
        const auto cpuArgs = args + QStringList{"--cpu"};
        if (device.index >= 0) {
            args << "--device" << QString::number(device.index);
            if (automatic) args << "--adaptive-worker";
        }
        else args = cpuArgs;
        auto report = [&](QJsonObject obj) {
            if (batch && obj["event"] == "done") {
                const auto path = QDir::cleanPath(displayRoot.absoluteFilePath(obj["file"].toString()));
                if (!receipts.record(receiptPaths.value(path),obj["outputs"].toArray()))
                    event({{"event","receipt-warning"},{"file",obj["file"]}});
            }
            if (!batch) {
                const auto type = obj["event"].toString();
                if (type=="batch-pool" || type=="batch-file") return;
                if (type=="batch-file-error") obj["event"]="error";
                obj.remove("file"); obj.remove("index"); obj.remove("total");
            }
            event(obj);
        };
        std::function<bool(QList<PoolJob> &)> poll;
        if (batch && !scanned) poll = collect;
        auto result=runPool(jobs,args,automatic ? cpuArgs : args,plan.workers,cancelled,report,poll,scanner.files.size());
        if (batch) summary(result.completed,result.failed);
        return (result.failed || readFailures) ? 1 : 0;
    }
    Engine engine(model,device,task);
    engine.vadSettings = vadSettings;
    engine.threads = plan.threads;
    engine.cpuFallback = automatic;
    if (device.index >= 0 && (vad=="vulkan" || (vad=="auto" && !device.integrated)))
        engine.vadDevice = device.description;
    if (worker) {
        std::string line;
        while (std::getline(std::cin,line)) {
            checkCancel();
            auto task=QJsonDocument::fromJson(QByteArray::fromStdString(line)).object();
            auto audio=task["streams"].toArray();
            if (audio.isEmpty()) fail("批次工作程序回傳無效資料。");
            try {
                const bool batchFile = !task["single"].toBool();
                int track=selectTrack(audio,p.value("track"),batchFile);
                transcribe(QFileInfo(task["path"].toString()),track,engine,formats,destination,p.isSet("traditional"),batchFile,quality);
            } catch (const WhisperInferenceError &e) {
                if (cancelled()) return 130;
                if (p.isSet("adaptive-worker")) {
                    event({{"event","model-error"},{"message",QString::fromUtf8(e.what())}});
                    return 1;
                }
                event({{"event","batch-file-error"},{"message",QString::fromUtf8(e.what())}});
            } catch (const ModelError &e) {
                event({{"event","model-error"},{"message",QString::fromUtf8(e.what())}});
                return 1;
            } catch (const std::exception &e) {
                if (cancelled()) return 130;
                auto problem=errorEvent(e);
                problem["event"]="batch-file-error";
                event(problem);
            }
        }
        return 0;
    }
    const auto &file = files.first();
    int track = selectTrack(file.audio,p.value("track"),false);
    transcribe(file.info,track,engine,formats,destination,p.isSet("traditional"),false,quality);
    return 0;
}

int main(int argc, char **argv) {
    StartupArguments startup(argc,argv);
    const auto blocked = preparePortableStorage();
    QCoreApplication app(argc,argv);
    app.setApplicationName("poachicken");
    if (!blocked.isEmpty()) {
        event(errorEvent(WorkerError("無法寫入免安裝資料夾：%1。請將整個程式移到可寫入的位置。",{blocked})));
        return 1;
    }
    const auto arguments = startup.afterQt(argc,argv);
    if (!supportsCpuBackend()) {
        const QString companion = programPath("poachicken-cli-cpu");
        if (!companion.isEmpty() && QFileInfo(companion).canonicalFilePath()!=QFileInfo(app.applicationFilePath()).canonicalFilePath()) {
            QProcess child;
            child.setProcessChannelMode(QProcess::ForwardedChannels);
            child.setInputChannelMode(QProcess::ForwardedInputChannel);
            child.start(companion,arguments.mid(1));
            if (child.waitForStarted() && child.waitForFinished(-1) && child.exitStatus()==QProcess::NormalExit)
                return child.exitCode();
        }
        event({{"event","error"},{"message","此 CPU 需要相容版 poachicken-cli-cpu。"}});
        return 1;
    }
    QCommandLineParser p;
    p.setApplicationDescription("白斬雞 Poachicken · 日語影音翻譯與轉錄");
    p.addHelpOption();
    p.addPositionalArgument("media","一個或多個影音檔，或一個資料夾（含子資料夾）","[media ...]");
    QCommandLineOption selection("input-list","所選檔案的 JSON 清單","path");
    selection.setFlags(QCommandLineOption::HiddenFromHelp);
    p.addOption(selection);
    p.addOptions({{"traditional","用 OpenCC 輸出繁體字型"},{"download-model","下載並準備選取的模型"},{"devices","列出 Vulkan 裝置及可用資源"},{"cpu","明確選用 CPU"},{"device","Vulkan 顯卡編號","id"},
        {"track","音軌的 stream index","index"},{"model","GGML 模型","bin"},{"format","輸出格式，可複選（預設 vtt，例如 vtt,srt,lrc）","formats"},{"output","單一輸出的檔案路徑，或多格式的共同檔名","path"},
        {"output-dir","集中儲存字幕的資料夾（自動建立）","directory"},{"cancel-file","取消工作訊號檔","path"}});
    p.addOption({"task","translate 產生中文字幕，transcribe 使用 whisper-ja-760M 產生日文原文","task","translate"});
    p.addOption({"mode","處理模式：quality（品質優先，預設）或 speed（速度優先）","mode",defaultProcessingMode});
    p.addOption({"vad-cpu","品質模式使用 CPU FP32 執行 FireRedVAD"});
    p.addOption({"download-source","模型下載來源：auto（預設，Hugging Face 優先）、huggingface 或 modelscope（大陸可直連）","source",defaultDownloadSource});
    p.addOption({"import-model","匯入 GGML 模型到模型資料夾","bin"});
    p.addOption({"verify-model","依 SHA-256 驗證選取的官方模型"});
    p.addOption({"precision","模型精度 Q8 或 F16","precision","q8"});
    p.addOption({"redo","批次重新處理所有檔案（預設沿用相同設定的已完成字幕）"});
    QCommandLineOption decision("batch-decision","批次續跑選擇檔","path");
    decision.setFlags(QCommandLineOption::HiddenFromHelp);
    p.addOption(decision);
    p.addOption({"jobs","批次程序數上限（1–4，預設自動）","count"});
    p.addOption({"threads","每個程序的 CPU 執行緒（預設自動）","count"});
    p.addOption({"vad","FireRedVAD 後端：auto、cpu 或 vulkan","backend","auto"});
    p.addOption({"device-key","使用 --devices 列出的裝置識別碼","key"});
    p.addOption({"vad-threshold","FireRedVAD 語音門檻（0–1）","value",QString::number(FireRedVadSettings::defaultThreshold)});
    p.addOption({"vad-silence-ms","FireRedVAD 分段靜音時長（10–2000 毫秒）","ms",QString::number(FireRedVadSettings::defaultSilenceMs)});
    QCommandLineOption poolWorker("pool-worker");
    poolWorker.setFlags(QCommandLineOption::HiddenFromHelp);
    p.addOption(poolWorker);
    QCommandLineOption adaptiveWorker("adaptive-worker");
    adaptiveWorker.setFlags(QCommandLineOption::HiddenFromHelp);
    p.addOption(adaptiveWorker);
    p.process(arguments);
    std::signal(SIGINT,interrupt);
    std::signal(SIGTERM,interrupt);
    try { return execute(p); }
    catch (const std::exception &e) { event(errorEvent(e)); return cancelled() ? 130 : 1; }
}
