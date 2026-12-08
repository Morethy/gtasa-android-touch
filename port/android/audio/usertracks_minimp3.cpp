// The user track player's MP3 decoder on Android, in place of PC's QuickTime and Windows Media decoders
// (port/linux/audio/usertracks_ffmpeg.cpp on the desktop). PC's own user track code
// (src/Game/Audio/AEUserRadioTrackManager.cpp) is compiled as it is on Android: it scans the player's
// "User Tracks" folder, keeps sa-ufiles.dat and sa-utrax.dat, and the User Track Player radio station
// plays what it finds. This file supplies CAudioFileQT for .mp3 (minimp3, public domain) and leaves
// .wma to Windows; .ogg and .wav use the game's own CAEVorbisDecoder and CAEWaveDecoder.
//
// minimp3 is third_party/minimp3 (CC0, https://github.com/lieff/minimp3).

#include "../../linux/platform/platform.h"

#include <windows.h>

#include "Audio/AEDataStream.h"
#include "Audio/AEStreamingDecoder.h"
#include "Audio/AudioFileQT.h"
#include "Audio/AEWMADecoder.h"

#define MINIMP3_IMPLEMENTATION
#include "../third_party/minimp3/minimp3_ex.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

namespace {

// PC's decoders refuse a track shorter than 7 seconds (AEWaveDecoder's MIN_STREAM_LENGTH_MS,
// AEVorbisDecoder's, AudioFileQT's and AEWMADecoder's 7000)
const long MIN_TRACK_LENGTH_MS = 7000;

}  // namespace

// One MP3 open in minimp3: 16-bit samples, kept in frames (a sample each channel), output as stereo.
// The song is memory-mapped by mp3dec_ex_open; seeking is exact (MP3D_SEEK_TO_SAMPLE).
struct tPortAudioFile
{
    mp3dec_ex_t decoder;
    bool opened;
    int sampleRate;
    int channels;
    long lengthMs;
    long baseMs;
    unsigned long long playedFrames;
    std::vector<mp3d_sample_t> buffer;

    tPortAudioFile()
    {
        memset(&decoder, 0, sizeof(decoder));
        opened = false;
        sampleRate = 44100;
        channels = 2;
        lengthMs = 0;
        baseMs = 0;
        playedFrames = 0;
    }

    ~tPortAudioFile()
    {
        if (opened)
            mp3dec_ex_close(&decoder);
    }

    bool Open(const char *path)
    {
        if (mp3dec_ex_open(&decoder, path, MP3D_SEEK_TO_SAMPLE) != 0)
            return false;
        opened = true;
        sampleRate = decoder.info.hz;
        channels = decoder.info.channels;
        if (sampleRate <= 0 || channels <= 0)
            return false;
        unsigned long long frames = decoder.samples / (unsigned)channels;
        lengthMs = (long)(frames * 1000 / (unsigned)sampleRate);
        return lengthMs > 0;
    }

    // 16-bit stereo at the track's own rate, as CAEWMADecoder gives it on PC. Returns bytes written.
    long Fill(void *out, unsigned long size)
    {
        if (!opened)
            return -1;
        unsigned long framesWanted = size / 4;  // 4 bytes a frame: 16-bit stereo
        unsigned long framesDone = 0;
        mp3d_sample_t *dst = (mp3d_sample_t *)out;

        while (framesDone < framesWanted) {
            unsigned long chunk = framesWanted - framesDone;
            if (chunk > 4096)
                chunk = 4096;
            buffer.resize(chunk * (unsigned)channels);
            size_t got = mp3dec_ex_read(&decoder, &buffer[0], chunk * (unsigned)channels);
            if (got == 0)
                break;
            unsigned long frames = (unsigned long)(got / (unsigned)channels);
            for (unsigned long frame = 0; frame < frames; frame++) {
                mp3d_sample_t left = buffer[frame * (unsigned)channels];
                // mono is heard on both sides; a track with more than two channels keeps the front pair
                mp3d_sample_t right = channels >= 2 ? buffer[frame * (unsigned)channels + 1] : left;
                dst[(framesDone + frame) * 2] = left;
                dst[(framesDone + frame) * 2 + 1] = right;
            }
            framesDone += frames;
            if (frames < chunk)
                break;
        }

        playedFrames += framesDone;
        return (long)(framesDone * 4);
    }

    long PlayTimeMs() const
    {
        return baseMs + (long)(playedFrames * 1000 / (unsigned)sampleRate);
    }

    void Seek(unsigned long ms)
    {
        if (!opened)
            return;
        unsigned long long position = (unsigned long long)ms * (unsigned)sampleRate / 1000 * (unsigned)channels;
        mp3dec_ex_seek(&decoder, position);
        baseMs = (long)ms;
        playedFrames = 0;
    }
};

// ---- QuickTime's (AudioFileQT.cpp) ----

bool loadQuickTime()
{
    return true;  // minimp3 is linked in
}

void unloadQuickTime()
{
}

CAudioFileQT::CAudioFileQT(char *pPath, int TrackID) : CAEStreamingDecoder(NULL)
{
    m_pPath = pPath;
    m_pFile = NULL;
    m_bInitialised = false;
    m_nTrackID = TrackID;
    m_nLengthMs = 0;
    m_nSampleRate = 44100;
    m_fSamplesPerMs = 44.1f;
}

CAudioFileQT::~CAudioFileQT()
{
    // CreateDecoder's new[] copy of the path, which PC deletes with delete
    delete[] m_pPath;
    delete m_pFile;
}

bool CAudioFileQT::Initialise()
{
    m_pFile = new tPortAudioFile;
    // the scan writes the paths with backslashes and the drive-less form CFileMgr uses
    std::string path = ResolvePath(m_pPath);
    if (!m_pFile->Open(path.c_str())) {
        delete m_pFile;
        m_pFile = NULL;
        return false;
    }
    m_nSampleRate = m_pFile->sampleRate;
    m_fSamplesPerMs = m_pFile->sampleRate / 1000.0f;
    m_nLengthMs = m_pFile->lengthMs;
    m_bInitialised = m_nLengthMs >= MIN_TRACK_LENGTH_MS;
    return m_bInitialised;
}

long CAudioFileQT::FillBuffer(void *pBuffer, unsigned long size)
{
    if (!m_bInitialised)
        return -1;
    return m_pFile->Fill(pBuffer, size);
}

long CAudioFileQT::GetSampleRate()
{
    return m_bInitialised ? m_nSampleRate : -1;
}

void CAudioFileQT::SetCursor(unsigned long ms)
{
    if (m_bInitialised)
        m_pFile->Seek(ms);
}

long CAudioFileQT::GetStreamLengthMs()
{
    return m_bInitialised ? m_nLengthMs : -1;
}

long CAudioFileQT::GetStreamPlayTimeMs()
{
    return m_bInitialised ? m_pFile->PlayTimeMs() : -1;
}

int CAudioFileQT::GetStreamID()
{
    return m_nTrackID;
}

// ---- Windows Media's (AEWMADecoder.cpp) ----
// .wma/.wmv only; the User Track Player's scan still lists them, but they don't play (no Windows Media on
// Android), and CreateDecoder skips them because loadWmvcore is false.

bool loadWmvcore()
{
    return false;
}

void unloadWmvcore()
{
}

CAEWMADecoder::CAEWMADecoder(CAEDataStream *dataStream) : CAEStreamingDecoder(dataStream)
{
    m_bInitialised = false;
    m_pFile = NULL;
}

CAEWMADecoder::~CAEWMADecoder()
{
    delete m_pFile;
}

bool CAEWMADecoder::Initialise()
{
    return false;
}

long CAEWMADecoder::FillBuffer(void *, unsigned long)
{
    return 0;
}

long CAEWMADecoder::GetSampleRate()
{
    return -1;
}

long CAEWMADecoder::GetStreamLengthMs()
{
    return -1;
}

long CAEWMADecoder::GetStreamPlayTimeMs()
{
    return -1;
}

void CAEWMADecoder::SetCursor(unsigned long)
{
}

int CAEWMADecoder::GetStreamID()
{
    return m_pStream ? m_pStream->m_ID : -1;
}
