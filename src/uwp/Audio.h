#pragma once

#include "pch.h"

namespace zx
{
    class Audio
    {
    public:
        Audio() = default;
        ~Audio();

        bool Initialize(uint32_t sampleRate = 48000);
        void Shutdown();

        // Submits mono float samples in [-1.0, 1.0] (converted to 16-bit stereo PCM).
        void SubmitSamples(const float* monoSamples, size_t sampleCount);

        bool IsInitialized() const noexcept { return m_sourceVoice != nullptr; }

    private:
        static constexpr size_t kBufferCount = 4;

        winrt::com_ptr<IXAudio2> m_xaudio;
        IXAudio2MasteringVoice* m_masterVoice = nullptr;
        IXAudio2SourceVoice* m_sourceVoice = nullptr;

        std::array<std::vector<int16_t>, kBufferCount> m_buffers;
        size_t m_nextBuffer = 0;
    };
}
