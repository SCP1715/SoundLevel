#pragma once

#include <memory>
#include <string>

class AudioBridge {
public:
    AudioBridge();
    ~AudioBridge();

    AudioBridge(const AudioBridge&) = delete;
    AudioBridge& operator=(const AudioBridge&) = delete;

    bool Start(const std::wstring& captureDeviceId,
               const std::wstring& renderDeviceId,
               bool loopbackCapture);
    void Stop();
    void SetGainPercent(int percent);
    void SetNoiseSuppression(bool enabled);
    std::wstring Status() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
