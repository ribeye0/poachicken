// Offline FireRedVAD (FireRedTeam, Apache-2.0). See scripts/export_firered.py.
#include "firered.h"
#include <Eigen/Dense>
#include <memory>
#include <vector>
#ifdef POACHICKEN_VAD_VULKAN
#include "firered_vulkan.hpp"
#endif
#include <QFile>
#include <kaldi-native-fbank/csrc/online-feature.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace {
using Matrix = Eigen::Matrix<float, Eigen::Dynamic, Eigen::Dynamic, Eigen::RowMajor>;
using Row = Eigen::RowVectorXf;

template<class Tensor> void readTensor(QFile &f, Tensor &out) {
    const qint64 bytes = out.size() * sizeof(typename Tensor::Scalar);
    if (f.read(reinterpret_cast<char *>(out.data()), bytes) != bytes)
        throw std::runtime_error("FireRedVAD 模型資料不完整。");
}

struct Linear {
    Matrix weights;
    Row bias;
    void load(QFile &f, int in, int out, bool biased = true) {
        weights.resize(in, out);
        readTensor(f, weights);
        if (biased) {
            bias.resize(out);
            readTensor(f, bias);
        }
    }
    Matrix apply(const Matrix &x) const {
        Matrix result = x * weights;
        if (bias.size()) result.rowwise() += bias;
        return result;
    }
};

struct MemoryBlock {
    Linear hidden, projection;
    Matrix past{20,128}, future{20,128};
    Matrix apply(const Matrix &input, bool first) const {
        Matrix projected = projection.apply(hidden.apply(input).cwiseMax(0.0f));
        if (first) projected = projected.cwiseMax(0.0f);
        Matrix memory = projected;
        const int frames = int(projected.rows());
        for (int tap=0; tap<20; ++tap) {
            int back = 19-tap, ahead = tap+1;
            if (back < frames)
                memory.bottomRows(frames-back).array() +=
                    projected.topRows(frames-back).array().rowwise() * past.row(tap).array();
            if (ahead < frames)
                memory.topRows(frames-ahead).array() +=
                    projected.bottomRows(frames-ahead).array().rowwise() * future.row(tap).array();
        }
        if (!first) memory += input;
        return memory;
    }
};

struct Model {
    Eigen::RowVectorXd means{80}, scale{80};
    std::array<MemoryBlock,8> blocks;
    Linear hidden, output;
    Model() {
        QFile f(":/models/firered-vad.bin");
        if (!f.open(QIODevice::ReadOnly)) throw std::runtime_error("無法載入 FireRedVAD 模型。");
        readTensor(f, means);
        readTensor(f, scale);
        for (size_t i=0; i<blocks.size(); ++i) {
            auto &block = blocks[i];
            block.hidden.load(f, i==0 ? 80 : 128, 256);
            block.projection.load(f, 256, 128, i==0);
            readTensor(f, block.past);
            readTensor(f, block.future);
        }
        hidden.load(f,128,256);
        output.load(f,256,1);
        if (!f.atEnd()) throw std::runtime_error("FireRedVAD 模型格式不符。");
    }
    Matrix features(const qint16 *samples, int frames) const {
        knf::FbankOptions opt;
        opt.frame_opts.dither = 0;
        opt.mel_opts.num_bins = 80;
        knf::OnlineFbank bank(opt);
        const int length = (frames-1)*160+400;
        std::vector<float> pcm(samples,samples+length);
        bank.AcceptWaveform(16000, pcm.data(), length);
        Matrix x(frames,80);
        for (int i=0; i<frames; ++i) {
            Eigen::Map<const Row> feat(bank.GetFrame(i),80);
            x.row(i) = ((feat.cast<double>()-means).array()*scale.array()).cast<float>();
        }
        return x;
    }
    Matrix predict(Matrix x) const {
        for (size_t i=0; i<blocks.size(); ++i) x = blocks[i].apply(x,i==0);
        return output.apply(hidden.apply(x).cwiseMax(0.0f));
    }
};
template<class Predict>
QList<SpeechSpan> segment(const qint16 *samples, int count, const FireRedVadSettings &settings,
                          const std::function<void()> &checkCancel, Predict predict) {
    const int frames = count<400 ? 0 : 1+(count-400)/160;
    QList<SpeechSpan> spans;
    std::array<double,5> recent{};
    int onset=-1, silence=-1;
    bool active=false;
    // Match the reference network's independent 300-second inference blocks.
    // Smaller tiles share the eight layers' complete left/right receptive field.
    for (int chunk=0; chunk<frames; chunk+=30000) {
        int end=std::min(frames,chunk+30000);
        for (int start=chunk; start<end; start+=2048) {
            checkCancel();
            int stop=std::min(end,start+2048);
            int left=std::max(chunk,start-8*19), right=std::min(end,stop+8*20);
            Matrix logits=predict(samples+left*160,right-left);
            for (int i=start; i<stop; ++i) {
                recent[i%5]=1.0/(1.0+std::exp(-double(logits(i-left,0))));
                double sum=0;
                for (double p:recent) sum+=p;
                bool speech=sum>=settings.threshold*std::min(i+1,5);
                if (!active) {
                    if (!speech) onset=-1;
                    else if (onset<0) onset=i;
                    else if (i-onset>=10) active=true;
                } else if (speech) {
                    silence=-1;
                } else if (silence<0) {
                    silence=i;
                } else if ((i-silence)*10>=settings.silenceMs) {
                    spans.append({std::max(0,onset-5)*10,i*10});
                    active=false;
                    onset=silence=-1;
                }
            }
        }
    }
    if (active) spans.append({std::max(0,onset-5)*10,std::min((count/16)+int(count%16!=0),frames*10+25)});
    // Smoothing backfills five frames; abutting spans are one decision interval.
    QList<SpeechSpan> merged;
    for (auto span:spans) {
        if (!merged.isEmpty() && span.begin<=merged.last().end) merged.last().end=span.end;
        else merged.append(span);
    }
    return merged;
}

} // namespace

FireRedVad::FireRedVad() = default;
FireRedVad::~FireRedVad() = default;

void FireRedVad::releaseDevice() {
#ifdef POACHICKEN_VAD_VULKAN
    gpu.reset();
    previousDevice.clear();
#endif
}

QList<SpeechSpan> FireRedVad::detectSpeech(const qint16 *samples, int count, const QString &device,
                              const FireRedVadSettings &settings, const std::function<void()> &checkCancel, QString &backend) {
    static const Model model;
    backend = "CPU FP32";
#ifdef POACHICKEN_VAD_VULKAN
    try {
        if (previousDevice != device) {
            gpu.reset();
            previousDevice = device;
            if (!device.isEmpty()) {
                auto candidate = std::make_unique<firered_vk::Device>();
                candidate->open(device);
                candidate->prepare(model);
                gpu = std::move(candidate);
            }
        }
        if (gpu && count>=400) {
            auto spans=segment(samples,count,settings,checkCancel,[&](const qint16 *pcm, int frames) {
                const auto x=model.features(pcm,frames);
                Matrix result(frames,1);
                gpu->predict(x.data(),frames,result.data());
                if(!result.allFinite())throw firered_vk::Error("nonfinite VAD logits");
                return result;
            });
            backend="Vulkan FP16";
            return spans;
        }
    } catch(const firered_vk::Error &e) {
        qWarning("FireRedVAD on %s: %s; using CPU FP32",qPrintable(device),e.what());
        gpu.reset();
        checkCancel();
    }
#else
    Q_UNUSED(device);
#endif
    return segment(samples,count,settings,checkCancel,[](const qint16 *pcm,int frames) {
        return model.predict(model.features(pcm,frames));
    });
}
