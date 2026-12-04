#include "pch.h"
#include "Audio.h"

namespace zx
{
    Audio::~Audio()
    {
        Shutdown();
    }

    bool Audio::Initialize(uint32_t sampleRate)
    {
        Shutdown();

        HRESULT hr = XAudio2Create(m_xaudio.put(), 0, XAUDIO2_DEFAULT_PROCESSOR);
        if (FAILED(hr))
        {
            return false;
        }

        hr = m_xaudio->CreateMasteringVoice(&m_masterVoice);
        if (FAILED(hr))
        {
            Shutdown();
            return false;
        }

        WAVEFORMATEX wf{};
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = 2;
        wf.nSamplesPerSec = sampleRate;
        wf.wBitsPerSample = 16;
        wf.nBlockAlign = static_cast<WORD>(wf.nChannels * (wf.wBitsPerSample / 8));
        wf.nAvgBytesPerSec = wf.nSamplesPerSec * wf.nBlockAlign;
        wf.cbSize = 0;

        hr = m_xaudio->CreateSourceVoice(&m_sourceVoice, &wf);
        if (FAILED(hr))
        {
            Shutdown();
            return false;
        }

        for (auto& buf : m_buffers)
        {
            buf.reserve(4096);
        }
        m_nextBuffer = 0;

        hr = m_sourceVoice->Start(0);
        if (FAILED(hr))
        {
            Shutdown();
            return false;
        }

        return true;
    }

    void Audio::Shutdown()
    {
        if (m_sourceVoice)
        {
            m_sourceVoice->Stop(0);
            m_sourceVoice->FlushSourceBuffers();
            m_sourceVoice->DestroyVoice();
            m_sourceVoice = nullptr;
        }
        if (m_masterVoice)
        {
            m_masterVoice->DestroyVoice();
            m_masterVoice = nullptr;
        }
        m_xaudio = nullptr;
    }

    void Audio::SubmitSamples(const float* monoSamples, size_t sampleCount)
    {
        if (!m_sourceVoice || !monoSamples || sampleCount == 0)
        {
            return;
        }

        XAUDIO2_VOICE_STATE state{};
        m_sourceVoice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
        if (state.BuffersQueued >= kBufferCount)
        {
            // Keep latency bounded if audio clock runs slightly slower than emulation
            return;
        }

        auto& dst = m_buffers[m_nextBuffer];
        dst.resize(sampleCount * 2);

        for (size_t i = 0; i < sampleCount; ++i)
        {
            const float clamped = std::clamp(monoSamples[i], -1.0f, 1.0f);
            const auto pcm = static_cast<int16_t>(clamped * 32767.0f);
            dst[i * 2] = pcm;
            dst[i * 2 + 1] = pcm;
        }

        XAUDIO2_BUFFER xbuf{};
        xbuf.AudioBytes = static_cast<UINT32>(dst.size() * sizeof(int16_t));
        xbuf.pAudioData = reinterpret_cast<const BYTE*>(dst.data());

        if (SUCCEEDED(m_sourceVoice->SubmitSourceBuffer(&xbuf)))
        {
            m_nextBuffer = (m_nextBuffer + 1) % kBufferCount;
        }
    }
}
