#pragma once
// Procedural spatial audio synthesizer using raylib's built-in raudio (zero external audio files).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "raylib.h"

namespace audio_fx {

class SpatialAudio {
public:
    void setEnabled(bool on) {
        if (on == enabled_) return;
        enabled_ = on;
        if (on && !initDone_) {
            InitAudioDevice();
            if (IsAudioDeviceReady()) {
                SetAudioStreamBufferSizeDefault(1024);
                stream_ = LoadAudioStream(22050, 16, 1);
                PlayAudioStream(stream_);
                buf_.resize(1024, 0);
                initDone_ = true;
            }
        } else if (initDone_) {
            if (on) ResumeAudioStream(stream_);
            else PauseAudioStream(stream_);
        }
    }

    void triggerPing(float freqHz = 880.0f) {
        if (!enabled_ || !initDone_) return;
        pingFreq_ = freqHz;
        pingEnv_ = 0.25f;
    }

    void update(float windGain, float rainGain, float orbitGain, float geigerGain) {
        if (!enabled_ || !initDone_) return;
        while (IsAudioStreamProcessed(stream_)) {
            const int n = (int)buf_.size();
            for (int i = 0; i < n; ++i) {
                rng_ = rng_ * 1664525u + 1013904223u;
                const float white = ((float)(rng_ & 0xFFFF) / 32768.0f) - 1.0f;
                lp_ = lp_ * 0.92f + white * 0.08f; // soft wind/rain low-pass
                lp2_ = lp2_ * 0.72f + white * 0.28f;

                float sample = lp_ * windGain * 0.14f + lp2_ * rainGain * 0.08f;

                if (orbitGain > 0.01f) {
                    orbitPhase_ += 2.0f * (float)PI * 62.0f / 22050.0f;
                    if (orbitPhase_ > 2.0f * (float)PI) orbitPhase_ -= 2.0f * (float)PI;
                    sample += std::sin(orbitPhase_) * orbitGain * 0.04f;
                }

                if (geigerGain > 0.01f && (rng_ % 1100u) < (unsigned)(geigerGain * 8.0f)) {
                    sample += 0.12f * geigerGain;
                }

                if (pingEnv_ > 0.001f) {
                    pingPhase_ += 2.0f * (float)PI * pingFreq_ / 22050.0f;
                    if (pingPhase_ > 2.0f * (float)PI) pingPhase_ -= 2.0f * (float)PI;
                    sample += std::sin(pingPhase_) * pingEnv_;
                    pingEnv_ *= 0.9985f;
                }

                buf_[i] = (int16_t)std::clamp(sample * 32767.0f, -32767.0f, 32767.0f);
            }
            UpdateAudioStream(stream_, buf_.data(), n);
        }
    }

    void shutdown() {
        if (!initDone_) return;
        StopAudioStream(stream_);
        UnloadAudioStream(stream_);
        CloseAudioDevice();
        initDone_ = false;
    }

private:
    bool enabled_ = false, initDone_ = false;
    AudioStream stream_{};
    std::vector<int16_t> buf_;
    uint32_t rng_ = 0x12345678u;
    float lp_ = 0.0f, lp2_ = 0.0f;
    float orbitPhase_ = 0.0f, pingPhase_ = 0.0f, pingFreq_ = 880.0f, pingEnv_ = 0.0f;
};

}  // namespace audio_fx
