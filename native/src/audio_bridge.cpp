#define WIN32_LEAN_AND_MEAN
#include "audio_bridge.h"

#include <windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <speex/speex_preprocess.h>
#include <speex/speex_resampler.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace {

constexpr CLSID kMmDeviceEnumeratorClsid = {
    0xBCDE0395, 0xE52F, 0x467C, {0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E}
};
constexpr GUID kPcmSubtype = {
    0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};
constexpr GUID kIeeeFloatSubtype = {
    0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}
};

constexpr unsigned long kInternalRate = 48000;
constexpr size_t kDenoiseFrame = 480;
constexpr REFERENCE_TIME kFallbackEventBufferDurations[] = {
    100000, 200000, 500000, 1000000
};
constexpr unsigned long kLowLatencyPeriodMs = 5;
constexpr float kLimiterCeiling = 0.95f;
constexpr float kLimiterRelease = 0.08f;

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;
    T* get() const { return value_; }
    T** put() {
        reset();
        return &value_;
    }
    T* operator->() const { return value_; }
    explicit operator bool() const { return value_ != nullptr; }
    void reset() {
        if (value_) {
            value_->Release();
            value_ = nullptr;
        }
    }

private:
    T* value_ = nullptr;
};

struct AudioFormat {
    bool floatingPoint = false;
    unsigned int channels = 0;
    unsigned int rate = 0;
    unsigned int bits = 0;
    unsigned int bytesPerSample = 0;
    unsigned int blockAlign = 0;
};

HRESULT InitializeEventClient(IAudioClient* client,
                              DWORD streamFlags,
                              const WAVEFORMATEX* format) {
    ComPtr<IAudioClient3> client3;
    HRESULT result = client->QueryInterface(__uuidof(IAudioClient3),
                                            reinterpret_cast<void**>(client3.put()));
    if (SUCCEEDED(result)) {
        UINT32 defaultPeriod = 0;
        UINT32 fundamentalPeriod = 0;
        UINT32 minimumPeriod = 0;
        UINT32 maximumPeriod = 0;
        result = client3->GetSharedModeEnginePeriod(format, &defaultPeriod,
                                                   &fundamentalPeriod, &minimumPeriod,
                                                   &maximumPeriod);
        if (SUCCEEDED(result) && fundamentalPeriod > 0) {
            const UINT32 targetFrames = static_cast<UINT32>(
                (static_cast<UINT64>(format->nSamplesPerSec) * kLowLatencyPeriodMs +
                 999) / 1000);
            const UINT32 requestedFrames = std::max(minimumPeriod, targetFrames);
            const UINT32 alignedFrames = ((requestedFrames + fundamentalPeriod - 1) /
                                          fundamentalPeriod) * fundamentalPeriod;
            const UINT32 periodFrames = alignedFrames <= maximumPeriod ?
                alignedFrames : defaultPeriod;
            result = client3->InitializeSharedAudioStream(streamFlags, periodFrames,
                                                         format, nullptr);
            if (SUCCEEDED(result)) {
                return result;
            }
        }
    }

    for (const REFERENCE_TIME duration : kFallbackEventBufferDurations) {
        result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags,
                                    duration, 0, format, nullptr);
        if (SUCCEEDED(result)) {
            return result;
        }
    }
    return result;
}

bool DescribeFormat(const WAVEFORMATEX* format, AudioFormat* result) {
    if (!format || !result || format->nChannels == 0 || format->nSamplesPerSec == 0 ||
        format->nBlockAlign == 0 || (format->wBitsPerSample != 8 &&
        format->wBitsPerSample != 16 && format->wBitsPerSample != 24 &&
        format->wBitsPerSample != 32)) {
        return false;
    }

    WORD tag = format->wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE) {
        const auto* extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(format);
        if (IsEqualGUID(extensible->SubFormat, kIeeeFloatSubtype)) {
            tag = WAVE_FORMAT_IEEE_FLOAT;
        } else if (IsEqualGUID(extensible->SubFormat, kPcmSubtype)) {
            tag = WAVE_FORMAT_PCM;
        } else {
            return false;
        }
    }

    if (tag != WAVE_FORMAT_IEEE_FLOAT && tag != WAVE_FORMAT_PCM) {
        return false;
    }
    if (tag == WAVE_FORMAT_IEEE_FLOAT && format->wBitsPerSample != 32) {
        return false;
    }

    result->floatingPoint = tag == WAVE_FORMAT_IEEE_FLOAT;
    result->channels = format->nChannels;
    result->rate = format->nSamplesPerSec;
    result->bits = format->wBitsPerSample;
    result->bytesPerSample = format->wBitsPerSample / 8;
    result->blockAlign = format->nBlockAlign;
    return true;
}

float ReadSample(const BYTE* sample, const AudioFormat& format) {
    if (format.floatingPoint) {
        float value = 0.0f;
        std::memcpy(&value, sample, sizeof(value));
        return std::isfinite(value) ? std::clamp(value, -1.0f, 1.0f) : 0.0f;
    }

    switch (format.bits) {
    case 8:
        return (static_cast<int>(sample[0]) - 128) / 128.0f;
    case 16: {
        int16_t value = 0;
        std::memcpy(&value, sample, sizeof(value));
        return value / 32768.0f;
    }
    case 24: {
        int32_t value = static_cast<int32_t>(sample[0]) |
                        (static_cast<int32_t>(sample[1]) << 8) |
                        (static_cast<int32_t>(sample[2]) << 16);
        if ((value & 0x800000) != 0) {
            value |= static_cast<int32_t>(0xff000000);
        }
        return value / 8388608.0f;
    }
    case 32: {
        int32_t value = 0;
        std::memcpy(&value, sample, sizeof(value));
        return static_cast<float>(static_cast<double>(value) / 2147483648.0);
    }
    default:
        return 0.0f;
    }
}

void WriteSample(BYTE* sample, const AudioFormat& format, float value) {
    value = std::clamp(value, -1.0f, 1.0f);
    if (format.floatingPoint) {
        std::memcpy(sample, &value, sizeof(value));
        return;
    }

    switch (format.bits) {
    case 8: {
        const int converted = static_cast<int>(std::lrint(value * 127.0f)) + 128;
        sample[0] = static_cast<BYTE>(std::clamp(converted, 0, 255));
        break;
    }
    case 16: {
        const int16_t converted = static_cast<int16_t>(
            std::clamp(std::lrint(value * 32767.0f), -32768l, 32767l));
        std::memcpy(sample, &converted, sizeof(converted));
        break;
    }
    case 24: {
        const int32_t converted = static_cast<int32_t>(
            std::clamp(std::llrint(value * 8388607.0), -8388608ll, 8388607ll));
        sample[0] = static_cast<BYTE>(converted & 0xff);
        sample[1] = static_cast<BYTE>((converted >> 8) & 0xff);
        sample[2] = static_cast<BYTE>((converted >> 16) & 0xff);
        break;
    }
    case 32: {
        const int32_t converted = static_cast<int32_t>(
            std::clamp(std::llrint(value * 2147483647.0), -2147483648ll, 2147483647ll));
        std::memcpy(sample, &converted, sizeof(converted));
        break;
    }
    default:
        break;
    }
}

std::vector<float> ToStereoFloat(const BYTE* data,
                                 UINT32 frames,
                                 const AudioFormat& format,
                                 DWORD flags) {
    std::vector<float> output(static_cast<size_t>(frames) * 2, 0.0f);
    if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data) {
        return output;
    }

    for (UINT32 frame = 0; frame < frames; ++frame) {
        const BYTE* frameData = data + static_cast<size_t>(frame) * format.blockAlign;
        const float left = ReadSample(frameData, format);
        const float right = format.channels > 1 ?
            ReadSample(frameData + format.bytesPerSample, format) : left;
        output[static_cast<size_t>(frame) * 2] = left;
        output[static_cast<size_t>(frame) * 2 + 1] = right;
    }
    return output;
}

void FromStereoFloat(const std::vector<float>& input,
                     UINT32 frames,
                     const AudioFormat& format,
                     BYTE* output) {
    std::memset(output, 0, static_cast<size_t>(frames) * format.blockAlign);
    for (UINT32 frame = 0; frame < frames; ++frame) {
        const float left = input[static_cast<size_t>(frame) * 2];
        const float right = input[static_cast<size_t>(frame) * 2 + 1];
        BYTE* frameData = output + static_cast<size_t>(frame) * format.blockAlign;
        if (format.channels == 1) {
            WriteSample(frameData, format, (left + right) * 0.5f);
        } else {
            WriteSample(frameData, format, left);
            WriteSample(frameData + format.bytesPerSample, format, right);
        }
    }
}

float GainFromPercent(int percent) {
    if (percent <= 0) {
        return 0.0f;
    }

    const float decibels = (percent - 100) * 0.2f;
    return std::pow(10.0f, decibels / 20.0f);
}

std::wstring HResultText(HRESULT value) {
    wchar_t text[32]{};
    swprintf_s(text, L"0x%08lX", static_cast<unsigned long>(value));
    return text;
}

} // namespace

struct AudioBridge::Impl {
    HANDLE stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::thread worker;
    std::atomic<bool> running{false};
    std::atomic<int> gainPercent{100};
    std::atomic<bool> denoise{false};
    mutable std::mutex statusMutex;
    std::wstring statusText;
    std::wstring sourceId;
    std::wstring renderId;
    bool loopback = false;

    ~Impl() {
        Stop();
        if (stopEvent) {
            CloseHandle(stopEvent);
        }
    }

    void SetStatus(std::wstring value) {
        std::lock_guard<std::mutex> lock(statusMutex);
        statusText = std::move(value);
    }

    std::wstring GetStatus() const {
        std::lock_guard<std::mutex> lock(statusMutex);
        return statusText;
    }

    void Stop() {
        if (worker.joinable()) {
            running.store(false);
            SetEvent(stopEvent);
            worker.join();
        }
        if (stopEvent) {
            ResetEvent(stopEvent);
        }
    }

    bool Start(const std::wstring& captureId,
               const std::wstring& outputId,
               bool useLoopback) {
        Stop();
        if (!stopEvent || captureId.empty() || outputId.empty()) {
            SetStatus(L"Не выбрано аудиоустройство.");
            return false;
        }
        sourceId = captureId;
        renderId = outputId;
        loopback = useLoopback;
        running.store(true);
        SetStatus(L"Подключение аудиоустройств…");
        try {
            worker = std::thread([this] { Run(); });
        } catch (...) {
            running.store(false);
            SetStatus(L"Не удалось запустить аудиопоток.");
            return false;
        }
        return true;
    }

    void QueueOutput(const float* samples,
                     size_t frames,
                     SpeexResamplerState* resampler,
                     size_t queueLimitFrames,
                     std::deque<std::array<float, 2>>& outputQueue) {
        std::vector<float> converted;
        size_t produced = frames;
        const float* source = samples;
        if (resampler) {
            // Voicemeeter может работать с частотой до 192 кГц, то есть вчетверо
            // выше внутренней частоты обработки 48 кГц.
            converted.resize((frames * 5 + 128) * 2);
            spx_uint32_t inputFrames = static_cast<spx_uint32_t>(frames);
            spx_uint32_t outputFrames = static_cast<spx_uint32_t>(converted.size() / 2);
            const int error = speex_resampler_process_interleaved_float(
                resampler, samples, &inputFrames, converted.data(), &outputFrames);
            if (error != RESAMPLER_ERR_SUCCESS) {
                return;
            }
            source = converted.data();
            produced = outputFrames;
        }

        for (size_t frame = 0; frame < produced; ++frame) {
            outputQueue.push_back({source[frame * 2], source[frame * 2 + 1]});
        }
        while (outputQueue.size() > queueLimitFrames) {
            outputQueue.pop_front();
        }
    }

    void Run() {
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(comResult)) {
            SetStatus(L"Не удалось запустить COM для WASAPI: " + HResultText(comResult));
            running.store(false);
            return;
        }

        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDevice> captureDevice;
        ComPtr<IMMDevice> renderDevice;
        ComPtr<IAudioClient> captureClient;
        ComPtr<IAudioClient> renderClient;
        ComPtr<IAudioCaptureClient> capture;
        ComPtr<IAudioRenderClient> render;
        WAVEFORMATEX* captureMix = nullptr;
        WAVEFORMATEX* renderMix = nullptr;
        HANDLE captureEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE renderEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        SpeexResamplerState* inputResampler = nullptr;
        SpeexResamplerState* outputResampler = nullptr;
        SpeexPreprocessState* preprocess[2]{};

        auto cleanup = [&] {
            running.store(false);
            if (captureClient) {
                captureClient->Stop();
            }
            if (renderClient) {
                renderClient->Stop();
            }
            if (captureMix) {
                CoTaskMemFree(captureMix);
            }
            if (renderMix) {
                CoTaskMemFree(renderMix);
            }
            if (captureEvent) {
                CloseHandle(captureEvent);
            }
            if (renderEvent) {
                CloseHandle(renderEvent);
            }
            if (inputResampler) {
                speex_resampler_destroy(inputResampler);
            }
            if (outputResampler) {
                speex_resampler_destroy(outputResampler);
            }
            for (auto*& state : preprocess) {
                if (state) {
                    speex_preprocess_state_destroy(state);
                }
            }
            CoUninitialize();
        };

        if (!stopEvent || !captureEvent || !renderEvent) {
            SetStatus(L"Не удалось создать события аудиопотока.");
            cleanup();
            return;
        }

        HRESULT result = CoCreateInstance(kMmDeviceEnumeratorClsid, nullptr,
                                          CLSCTX_ALL, IID_PPV_ARGS(enumerator.put()));
        if (FAILED(result)) {
            SetStatus(L"Не удалось перечислить аудиоустройства: " + HResultText(result));
            cleanup();
            return;
        }
        result = enumerator->GetDevice(sourceId.c_str(), captureDevice.put());
        if (SUCCEEDED(result)) {
            result = enumerator->GetDevice(renderId.c_str(), renderDevice.put());
        }
        if (SUCCEEDED(result)) {
            result = captureDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL,
                                              nullptr, reinterpret_cast<void**>(captureClient.put()));
        }
        if (SUCCEEDED(result)) {
            result = renderDevice->Activate(__uuidof(IAudioClient), CLSCTX_ALL,
                                             nullptr, reinterpret_cast<void**>(renderClient.put()));
        }
        if (SUCCEEDED(result)) {
            result = captureClient->GetMixFormat(&captureMix);
        }
        if (SUCCEEDED(result)) {
            result = renderClient->GetMixFormat(&renderMix);
        }
        if (FAILED(result)) {
            SetStatus(L"Не удалось открыть выбранное устройство: " + HResultText(result));
            cleanup();
            return;
        }

        AudioFormat captureFormat;
        AudioFormat renderFormat;
        if (!DescribeFormat(captureMix, &captureFormat) ||
            !DescribeFormat(renderMix, &renderFormat)) {
            SetStatus(L"Формат устройства не поддерживается.");
            cleanup();
            return;
        }

        DWORD captureFlags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (loopback) {
            captureFlags |= AUDCLNT_STREAMFLAGS_LOOPBACK;
        }
        result = InitializeEventClient(captureClient.get(), captureFlags, captureMix);
        if (SUCCEEDED(result)) {
            result = InitializeEventClient(renderClient.get(),
                                           AUDCLNT_STREAMFLAGS_EVENTCALLBACK,
                                           renderMix);
        }
        if (SUCCEEDED(result)) {
            result = captureClient->SetEventHandle(captureEvent);
        }
        if (SUCCEEDED(result)) {
            result = renderClient->SetEventHandle(renderEvent);
        }
        if (SUCCEEDED(result)) {
            result = captureClient->GetService(IID_PPV_ARGS(capture.put()));
        }
        if (SUCCEEDED(result)) {
            result = renderClient->GetService(IID_PPV_ARGS(render.put()));
        }
        if (FAILED(result)) {
            SetStatus(L"Не удалось запустить WASAPI-поток: " + HResultText(result));
            cleanup();
            return;
        }

        if (captureFormat.rate != kInternalRate) {
            int error = RESAMPLER_ERR_SUCCESS;
            inputResampler = speex_resampler_init(2, captureFormat.rate,
                                                   kInternalRate, 5, &error);
            if (!inputResampler || error != RESAMPLER_ERR_SUCCESS) {
                SetStatus(L"Не удалось настроить преобразование частоты микрофона.");
                cleanup();
                return;
            }
        }
        if (renderFormat.rate != kInternalRate) {
            int error = RESAMPLER_ERR_SUCCESS;
            outputResampler = speex_resampler_init(2, kInternalRate,
                                                    renderFormat.rate, 5, &error);
            if (!outputResampler || error != RESAMPLER_ERR_SUCCESS) {
                SetStatus(L"Не удалось настроить преобразование частоты выхода.");
                cleanup();
                return;
            }
        }
        for (auto& state : preprocess) {
            state = speex_preprocess_state_init(static_cast<int>(kDenoiseFrame),
                                                static_cast<int>(kInternalRate));
            if (!state) {
                SetStatus(L"Не удалось запустить шумоподавление SpeexDSP.");
                cleanup();
                return;
            }
            int suppression = -20;
            speex_preprocess_ctl(state, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS,
                                 &suppression);
        }

        result = captureClient->Start();
        if (SUCCEEDED(result)) {
            result = renderClient->Start();
        }
        if (FAILED(result)) {
            SetStatus(L"Не удалось начать передачу звука: " + HResultText(result));
            cleanup();
            return;
        }

        SetStatus(L"Поток работает.");
        std::vector<float> pending;
        pending.reserve(kDenoiseFrame * 8);
        std::deque<std::array<float, 2>> outputQueue;
        const size_t queueLimitFrames = std::max<size_t>(renderFormat.rate / 50, 1);
        UINT32 captureBufferFrames = 0;
        UINT32 renderBufferFrames = 0;
        const HRESULT captureBufferResult = captureClient->GetBufferSize(&captureBufferFrames);
        const HRESULT renderBufferResult = renderClient->GetBufferSize(&renderBufferFrames);
        float limiterGain = 1.0f;

        std::wstring workingStatus = L"Поток работает.";
        if (SUCCEEDED(captureBufferResult) && SUCCEEDED(renderBufferResult) &&
            captureFormat.rate > 0 && renderFormat.rate > 0) {
            const auto bufferDurationMs = [](UINT32 frames, unsigned int rate) {
                return static_cast<unsigned int>(
                    (static_cast<UINT64>(frames) * 1000 + rate - 1) / rate);
            };
            workingStatus = L"Поток работает (буферы WASAPI: " +
                std::to_wstring(bufferDurationMs(captureBufferFrames,
                                                 captureFormat.rate)) + L"/" +
                std::to_wstring(bufferDurationMs(renderBufferFrames,
                                                 renderFormat.rate)) + L" мс).";
        }
        SetStatus(workingStatus);

        while (running.load()) {
            HANDLE events[] = {stopEvent, captureEvent, renderEvent};
            const DWORD wait = WaitForMultipleObjects(3, events, FALSE, 1000);
            if (wait == WAIT_OBJECT_0 || !running.load()) {
                break;
            }
            if (wait == WAIT_FAILED) {
                SetStatus(L"Ошибка ожидания аудиопотока.");
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1) {
                UINT32 packetFrames = 0;
                while (SUCCEEDED(capture->GetNextPacketSize(&packetFrames)) &&
                       packetFrames > 0) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    result = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                    if (FAILED(result)) {
                        break;
                    }

                    std::vector<float> stereo =
                        ToStereoFloat(data, frames, captureFormat, flags);
                    capture->ReleaseBuffer(frames);

                    std::vector<float> internal;
                    const float* samples = stereo.data();
                    size_t sampleFrames = frames;
                    if (inputResampler) {
                        internal.resize((static_cast<size_t>(frames) * kInternalRate /
                                         captureFormat.rate + 128) * 2);
                        spx_uint32_t inputFrames = frames;
                        spx_uint32_t outputFrames =
                            static_cast<spx_uint32_t>(internal.size() / 2);
                        const int error = speex_resampler_process_interleaved_float(
                            inputResampler, stereo.data(), &inputFrames,
                            internal.data(), &outputFrames);
                        if (error != RESAMPLER_ERR_SUCCESS) {
                            continue;
                        }
                        samples = internal.data();
                        sampleFrames = outputFrames;
                    }

                    pending.insert(pending.end(), samples, samples + sampleFrames * 2);
                    size_t offset = 0;
                    while (pending.size() - offset >= kDenoiseFrame * 2) {
                        std::array<int16_t, kDenoiseFrame> channel[2]{};
                        const bool denoiseNow = denoise.load();
                        for (size_t frame = 0; frame < kDenoiseFrame; ++frame) {
                            for (size_t ch = 0; ch < 2; ++ch) {
                                const float value = pending[offset + frame * 2 + ch];
                                channel[ch][frame] = static_cast<int16_t>(
                                    std::clamp(std::lrint(value * 32767.0f), -32768l, 32767l));
                            }
                        }
                        if (denoiseNow) {
                            for (size_t ch = 0; ch < 2; ++ch) {
                                speex_preprocess_run(preprocess[ch], channel[ch].data());
                            }
                        }

                        std::array<float, kDenoiseFrame * 2> processed{};
                        const float gain = GainFromPercent(gainPercent.load());
                        float peak = 0.0f;
                        for (const auto& samples : channel) {
                            for (size_t frame = 0; frame < kDenoiseFrame; ++frame) {
                                peak = std::max(peak,
                                    std::abs(samples[frame] / 32768.0f * gain));
                            }
                        }
                        const float targetLimiterGain = peak > kLimiterCeiling ?
                            kLimiterCeiling / peak : 1.0f;
                        if (targetLimiterGain < limiterGain) {
                            limiterGain = targetLimiterGain;
                        } else {
                            limiterGain += (targetLimiterGain - limiterGain) *
                                           kLimiterRelease;
                        }
                        for (size_t frame = 0; frame < kDenoiseFrame; ++frame) {
                            for (size_t ch = 0; ch < 2; ++ch) {
                                processed[frame * 2 + ch] =
                                    std::clamp(channel[ch][frame] / 32768.0f *
                                                   gain * limiterGain,
                                               -kLimiterCeiling, kLimiterCeiling);
                            }
                        }
                        QueueOutput(processed.data(), kDenoiseFrame, outputResampler,
                                    queueLimitFrames, outputQueue);
                        offset += kDenoiseFrame * 2;
                    }
                    if (offset > 0) {
                        pending.erase(pending.begin(), pending.begin() +
                                      static_cast<std::ptrdiff_t>(offset));
                    }
                }
            }

            if (wait == WAIT_OBJECT_0 + 2 && running.load()) {
                UINT32 padding = 0;
                result = renderClient->GetCurrentPadding(&padding);
                if (FAILED(result) || padding > renderBufferFrames) {
                    continue;
                }
                const UINT32 framesAvailable = renderBufferFrames - padding;
                if (framesAvailable == 0) {
                    continue;
                }

                BYTE* data = nullptr;
                result = render->GetBuffer(framesAvailable, &data);
                if (FAILED(result)) {
                    continue;
                }
                std::vector<float> mix(static_cast<size_t>(framesAvailable) * 2, 0.0f);
                for (UINT32 frame = 0; frame < framesAvailable && !outputQueue.empty(); ++frame) {
                    mix[static_cast<size_t>(frame) * 2] = outputQueue.front()[0];
                    mix[static_cast<size_t>(frame) * 2 + 1] = outputQueue.front()[1];
                    outputQueue.pop_front();
                }
                FromStereoFloat(mix, framesAvailable, renderFormat, data);
                render->ReleaseBuffer(framesAvailable, 0);
            }
        }

        cleanup();
        if (GetStatus().rfind(L"Поток работает", 0) == 0) {
            SetStatus(L"Поток остановлен.");
        }
    }
};

AudioBridge::AudioBridge() : impl_(std::make_unique<Impl>()) {}
AudioBridge::~AudioBridge() = default;

bool AudioBridge::Start(const std::wstring& captureDeviceId,
                        const std::wstring& renderDeviceId,
                        bool loopbackCapture) {
    return impl_->Start(captureDeviceId, renderDeviceId, loopbackCapture);
}

void AudioBridge::Stop() {
    impl_->Stop();
}

void AudioBridge::SetGainPercent(int percent) {
    impl_->gainPercent.store(std::clamp(percent, 0, 200));
}

void AudioBridge::SetNoiseSuppression(bool enabled) {
    impl_->denoise.store(enabled);
}

std::wstring AudioBridge::Status() const {
    return impl_->GetStatus();
}
