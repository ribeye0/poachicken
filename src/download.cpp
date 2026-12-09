#include "download.h"
#include "worker_error.h"
#include "common.h"
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QTemporaryDir>
#include <QSaveFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>
#include <ggml.h>
#include <vector>
#include <cstring>
#include <filesystem>
#include <stdexcept>

struct Checkpoint {
    const char *hfRevision, *sourceHash, *f16Hash, *q8Hash, *layout;
    qint64 sourceBytes;
    ggml_type sourceType;
};
static const Checkpoint chinese{
    "0aa8d13123c38d22a5179eaae3446d3a0a70b6f7",
    "0abdde18518f3902913e4e2124145fb7d4635ebba88fd5c035b71819ec328ad0",
    "00fe516cd24ee3dc85ab7b2e723910209e8d5deef37ff0c43d55b0ac05802ea8",
    "05d5718bd555d8cd08986f0b6551bdb97a75a34e18c07e412127d2572aff9c9f",
    ":/models/ja-zh-layout.qz", 3219535528LL, GGML_TYPE_BF16
};
static const Checkpoint japanese{
    "b7a64eb1c680442342a8c05afa74b08a55fed4dd",
    "e477931ae79334d5aea1acf5fe0aea4f820047409eab1cb55ad409708b941d47",
    "82a3aa5d48848438eb1cfb45eef269c4d728215a746a7c000a114a929172b612",
    "283d97dfc26c4f74720df850dcfcab8a2b1226c557ed105351569073e01929ef",
    ":/models/ja-760-layout.qz", 1511262144LL, GGML_TYPE_F16
};
static bool verified(QFile &file, const QByteArray &digest, const std::function<bool()> &cancelled) {
    if (!file.open(QIODevice::ReadOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd()) {
        if (cancelled()) throw std::runtime_error("已取消");
        const auto block = file.read(1024*1024);
        if (block.isEmpty()) { file.close(); return false; }
        hash.addData(block);
    }
    file.close();
    return hash.result().toHex() == digest;
}
// Publish a private copy so moving the portable directory keeps imported models
// usable. The content digest keeps different files with the same name distinct.
QString importModel(const QString &source, const std::function<bool()> &cancelled) {
    const QFileInfo original(source);
    QFile input(original.canonicalFilePath());
    if (!original.isFile() || original.size() == 0 || !input.open(QIODevice::ReadOnly))
        throw std::runtime_error("無法讀取模型。");
    QDir models(modelDirectory());
    if (!models.mkpath(".")) throw std::runtime_error("無法建立模型資料夾。");
    const auto relative = QDir(models.canonicalPath()).relativeFilePath(original.canonicalFilePath());
    if (QDir::isRelativePath(relative) && !relative.startsWith("../")) return models.filePath(relative);

    const auto imports = models.filePath("imported");
    if (!QDir().mkpath(imports)) throw std::runtime_error("無法建立模型資料夾。");
    QTemporaryDir staging(QDir(imports).filePath(".import-XXXXXX"));
    if (!staging.isValid()) throw std::runtime_error("無法建立工作暫存目錄。");
    QFile staged(staging.filePath("model.bin"));
    if (!staged.open(QIODevice::WriteOnly)) throw std::runtime_error("無法寫入模型資料夾。");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!input.atEnd()) {
        if (cancelled()) throw std::runtime_error("已取消");
        const auto block = input.read(1024*1024);
        if (block.isEmpty() || staged.write(block) != block.size())
            throw std::runtime_error("模型暫存檔寫入失敗。");
        hash.addData(block);
    }
    if (!staged.flush()) throw std::runtime_error("模型暫存檔寫入失敗。");
    staged.close();
    const auto digest = hash.result().toHex();
    const QDir folder(QDir(imports).filePath(QString::fromLatin1(digest)));
    if (!folder.mkpath(".")) throw std::runtime_error("無法建立模型資料夾。");
    const auto target = folder.filePath(original.fileName());
    if (cancelled()) throw std::runtime_error("已取消");
    std::error_code ec;
    std::filesystem::rename(QFileInfo(staged).filesystemFilePath(),QFileInfo(target).filesystemFilePath(),ec);
    if (ec) {
        // A second process can be using the identical model on Windows.
        QFile existing(target);
        if (!verified(existing,digest,cancelled)) throw std::runtime_error("無法儲存已驗證的模型。");
    }
    return target;
}

bool verifyModel(const QString &path, const QString &precision, SubtitleTask task,
                 const std::function<bool()> &cancelled) {
    const auto &checkpoint = task == SubtitleTask::Transcribe ? japanese : chinese;
    QFile file(path);
    return file.size() == modelBytes(precision,task) &&
           verified(file,precision == "q8" ? checkpoint.q8Hash : checkpoint.f16Hash,cancelled);
}

static void downloadFile(const QString &url, const QString &destination, const QString &partialPath, qint64 expectedBytes, const QByteArray &digest,
                         const std::function<bool()> &cancelled,
                         const std::function<void(qint64,qint64)> &progress, int firstByteTimeoutMs = 0) {
    QFile partial(partialPath);
    if (partial.size() > expectedBytes && !partial.remove()) throw std::runtime_error("無法重設下載暫存檔。");
    qint64 offset = partial.size();
    if (offset < expectedBytes) {
        if (!partial.open(QIODevice::ReadWrite)) throw WorkerError("無法寫入下載快取：%1",{QDir::toNativeSeparators(partialPath)});
        QNetworkAccessManager manager;
        QNetworkRequest request{QUrl(url)};
        request.setRawHeader("Accept-Encoding","identity");
        request.setTransferTimeout(60000);
        if (offset) request.setRawHeader("Range","bytes=" + QByteArray::number(offset) + "-");
        auto *reply = manager.get(request);
        reply->setReadBufferSize(1024*1024);
        QEventLoop loop;
        QTimer timer;
        QTimer firstByteTimer;
        if (firstByteTimeoutMs > 0) {
            firstByteTimer.setSingleShot(true);
            firstByteTimer.setTimerType(Qt::PreciseTimer);
            QObject::connect(&firstByteTimer,&QTimer::timeout,reply,&QNetworkReply::abort);
            firstByteTimer.start(firstByteTimeoutMs);
        }
        bool initialized = false, writeError = false, invalidResponse = false;
        auto read = [&] {
            int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status != 200 && status != 206) { reply->readAll(); return; }
            const auto block = reply->readAll();
            if (block.isEmpty()) return;
            if (!initialized) {
                // A redirect or headers alone do not mean the model has started arriving.
                firstByteTimer.stop();
                if (status == 200) { offset = 0; }
                else if (!reply->rawHeader("Content-Range").startsWith("bytes " + QByteArray::number(offset) + "-")) {
                    invalidResponse = true; reply->abort(); return;
                }
                if (!partial.resize(offset) || !partial.seek(offset)) { writeError = true; reply->abort(); return; }
                initialized = true;
            }
            if (partial.pos() + block.size() > expectedBytes) {
                invalidResponse = true; reply->abort(); return;
            }
            if (partial.write(block) != block.size()) {
                writeError = true; reply->abort();
            }
        };
        QObject::connect(reply,&QIODevice::readyRead,&loop,read);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);
        QObject::connect(&timer,&QTimer::timeout,&loop,[&] {
            progress(partial.size(),expectedBytes);
            if (cancelled()) reply->abort();
        });
        timer.start(250);
        loop.exec();
        read();
        bool flushed = partial.flush();
        partial.close();
        if (cancelled()) throw std::runtime_error("已取消");
        if (writeError || !flushed) throw std::runtime_error("模型暫存檔寫入失敗。");
        if (invalidResponse || reply->error() != QNetworkReply::NoError || partial.size() != expectedBytes)
            throw WorkerError("下載中斷，可按下載繼續。%1",{reply->errorString()});
    }
    progress(expectedBytes,expectedBytes);
    if (!verified(partial,digest,cancelled)) {
        if (!partial.remove()) throw std::runtime_error("無法重設下載暫存檔。");
        throw WorkerError("模型 SHA-256 驗證失敗，請重試。",{});
    }
    if (cancelled()) throw std::runtime_error("已取消");
    // Same-volume downloads can be published without a second copy.
    std::error_code ec;
    std::filesystem::rename(QFileInfo(partial).filesystemFilePath(),QFileInfo(destination).filesystemFilePath(),ec);
    if (!ec) return;
    if (ec != std::errc::cross_device_link) throw std::runtime_error("無法儲存已驗證的模型。");

    // XDG_CACHE_HOME can be on another volume. Stage beside the target to
    // keep the existing model and resumable partial intact until commit.
    QSaveFile output(destination);
    if (!partial.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        throw std::runtime_error("無法儲存已驗證的模型。");
    QCryptographicHash copied(QCryptographicHash::Sha256);
    while (!partial.atEnd()) {
        if (cancelled()) throw std::runtime_error("已取消");
        const auto block = partial.read(1024*1024);
        if (block.isEmpty() || output.write(block) != block.size())
            throw std::runtime_error("無法儲存已驗證的模型。");
        copied.addData(block);
    }
    if (copied.result().toHex() != digest) throw std::runtime_error("模型 SHA-256 驗證失敗，請重試。");
    if (cancelled()) throw std::runtime_error("已取消");
    if (!output.commit()) throw std::runtime_error("無法儲存已驗證的模型。");
    partial.close();
    partial.remove();
}

static void convertModel(const Checkpoint &checkpoint, QFile &source, const QString &target, const QString &precision,
                         const std::function<bool()> &cancelled) {
    QFile layout(QString::fromLatin1(checkpoint.layout));
    if (!layout.open(QIODevice::ReadOnly) || !source.open(QIODevice::ReadOnly))
        throw std::runtime_error("無法讀取模型轉換資料。");
    const auto recipe = QJsonDocument::fromJson(qUncompress(layout.readAll())).object();
    const auto embeddingRows = recipe["embeddingRows"].toArray();
    QByteArray prefix = QByteArray::fromBase64(recipe["prefix"].toString().toLatin1());
    if (prefix.size() < 48) throw std::runtime_error("無法讀取模型轉換資料。");
    bool quantize = precision == "q8";
    if (quantize) qToLittleEndian<qint32>(GGML_QNT_VERSION * GGML_QNT_VERSION_FACTOR + GGML_FTYPE_MOSTLY_Q8_0, prefix.data()+44);
    QSaveFile output(target);
    if (!output.open(QIODevice::WriteOnly)) throw std::runtime_error("無法寫入模型資料夾。");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    auto write = [&](const void *data, qsizetype size) {
        auto bytes = static_cast<const char *>(data);
        if (output.write(bytes,size) != size) throw std::runtime_error("模型暫存檔寫入失敗。");
        hash.addData(QByteArrayView(bytes,size));
    };
    auto writeInt = [&](qint32 n) { n = qToLittleEndian(n); write(&n,sizeof(n)); };
    write(prefix.constData(),prefix.size());
    // The Chinese checkpoint rounds BF16 through F16. The Japanese checkpoint
    // already stores F16 and needs its pruned embedding rows restored.
    for (const auto &entry : recipe["tensors"].toArray()) {
        const auto tensor = entry.toArray();
        auto name = tensor.at(0).toString().toLatin1();
        auto type = static_cast<ggml_type>(tensor.at(2).toInt());
        auto dims = tensor.at(3).toArray();
        if (quantize && type == GGML_TYPE_F16 && dims.size()==2) type=GGML_TYPE_Q8_0;
        writeInt(dims.size()); writeInt(name.size()); writeInt(type);
        int width = dims.first().toInt();
        qint64 rows = 1;
        for (qsizetype i=0; i<dims.size(); ++i) {
            writeInt(dims[i].toInt());
            if (i) rows *= dims[i].toInt();
        }
        write(name.constData(),name.size());
        if (!source.seek(tensor.at(1).toInteger())) throw std::runtime_error("無法讀取模型轉換資料。");
        const bool expand = name == "decoder.token_embedding.weight" && !embeddingRows.isEmpty();
        int denseRow = 0, compactRow = 0;
        while (rows > 0) {
            if (cancelled()) throw std::runtime_error("已取消");
            int chunk = int(std::min<qint64>(rows,std::max(1,1048576/width)));
            int n = chunk*width;
            int first = compactRow;
            if (expand) {
                while (compactRow < embeddingRows.size() && embeddingRows[compactRow].toInt() < denseRow + chunk)
                    ++compactRow;
            }
            const int sourceRows = expand ? compactRow - first : chunk;
            auto data = source.read(sourceRows*width*2);
            if (data.size()!=sourceRows*width*2) throw std::runtime_error("無法讀取模型轉換資料。");
            std::vector<float> fp(n);
            std::vector<ggml_fp16_t> half(n);
            if (expand) {
                for (int i=first; i<compactRow; ++i) {
                    int row = embeddingRows[i].toInt() - denseRow;
                    std::memcpy(half.data()+row*width,data.constData()+(i-first)*width*2,width*2);
                }
                denseRow += chunk;
            } else if (checkpoint.sourceType == GGML_TYPE_F16) {
                std::memcpy(half.data(),data.constData(),n*2);
            } else {
                ggml_bf16_to_fp32_row(reinterpret_cast<const ggml_bf16_t *>(data.constData()),fp.data(),n);
                ggml_fp32_to_fp16_row(fp.data(),half.data(),n);
            }
            if (type == GGML_TYPE_F16) write(half.data(),2*n);
            else {
                ggml_fp16_to_fp32_row(half.data(),fp.data(),n);
                if (type == GGML_TYPE_F32) write(fp.data(),4*n);
                else {
                    QByteArray packed;
                    packed.resize(ggml_row_size(type,width)*chunk);
                    ggml_quantize_chunk(type,fp.data(),packed.data(),0,chunk,width,nullptr);
                    write(packed.constData(),packed.size());
                }
            }
            rows -= chunk;
        }
    }
    if (hash.result().toHex()!=(quantize ? checkpoint.q8Hash : checkpoint.f16Hash)) throw std::runtime_error("模型 SHA-256 驗證失敗，請重試。");
    if (cancelled()) throw std::runtime_error("已取消");
    if (!output.commit()) throw std::runtime_error("無法儲存已驗證的模型。");
}

QString downloadModel(const QString &precision, SubtitleTask task, const QString &provider,
                      const std::function<bool()> &cancelled, const std::function<void(const QString &)> &onSource,
                      const std::function<void(qint64,qint64)> &progress) {
    const auto &checkpoint = task == SubtitleTask::Transcribe ? japanese : chinese;
    QDir dir(modelDirectory());
    if (!dir.mkpath(".")) throw std::runtime_error("無法建立模型資料夾。");
    QLockFile lock(dir.filePath("prepare.lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError)
            throw std::runtime_error("另一個視窗正在下載模型。");
        throw WorkerError("無法寫入模型資料夾，請檢查權限：%1",{QDir::toNativeSeparators(dir.absolutePath())});
    }
    const QString found = localModelCandidate(precision,task);
    if (!found.isEmpty() && verifyModel(found,precision,task,cancelled)) return found;
    const QString target = !found.isEmpty() && QFileInfo(found).absoluteDir() == dir
                         ? found : dir.filePath(modelName(precision,task));
    QFile source(sourceWeightsPath(task));
    if (source.exists() && verified(source,checkpoint.sourceHash,cancelled)) {
        // Existing offline installations can reuse the original checkpoint.
        progress(checkpoint.sourceBytes,checkpoint.sourceBytes);
        auto *init = ggml_init({0,nullptr,false});
        ggml_free(init);
        convertModel(checkpoint,source,target,precision,cancelled);
        return target;
    }

    const QDir cache(downloadCacheDirectory());
    if (!cache.mkpath(".")) throw WorkerError("無法寫入下載快取：%1",{QDir::toNativeSeparators(cache.absolutePath())});
    const QString partialPath = cache.filePath(modelName(precision,task) + ".part");
    // Different data roots can share a cache. Serialize access to the partial as well.
    QLockFile cacheLock(partialPath + ".lock");
    cacheLock.setStaleLockTime(0);
    if (!cacheLock.tryLock()) {
        if (cacheLock.error() == QLockFile::LockFailedError) throw std::runtime_error("另一個視窗正在下載模型。");
        throw WorkerError("無法寫入下載快取：%1",{QDir::toNativeSeparators(cache.absolutePath())});
    }
    const QString id = publishedModelId(task);
    const QString repo = id + "-ggml";
    const QString filename = publishedModelName(precision,task);
    const QByteArray digest = precision == "q8" ? checkpoint.q8Hash : checkpoint.f16Hash;
    const qint64 size = modelBytes(precision,task);
    if (provider != "modelscope") {
        onSource("Hugging Face");
        try {
            downloadFile("https://huggingface.co/yzk9/" + repo + "/resolve/" + checkpoint.hfRevision + "/" + filename,
                         target,partialPath,size,digest,cancelled,progress,provider == "auto" ? 5000 : 0);
            return target;
        } catch (const WorkerError &) {
            if (provider != "auto") throw;
            if (cancelled()) throw std::runtime_error("已取消");
        }
    }
    onSource("ModelScope");
    downloadFile("https://modelscope.cn/models/ribeye/" + repo + "/resolve/master/" + filename,
                 target,partialPath,size,digest,cancelled,progress);
    return target;
}
