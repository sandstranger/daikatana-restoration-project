/*
 * dk_mixer.cpp -- android/include/SDL3_mixer/SDL_mixer.h: the SDL3_mixer calls of the SDL3 audio engine on a plain
 * SDL3 audio stream (no SDL3_mixer library in the app).
 *
 * One device stream in 32 bit float stereo at the device's rate; its callback mixes the playing tracks. A track
 * reads its audio (PCM in memory, or an MP3 decoded as it plays) into an SDL_AudioStream of its own that converts
 * it to the mixer's format, then its gain and stereo gains are applied, ramped across the mix from the last ones so
 * a moving source does not step (zipper noise) at every mix. The game thread changes tracks under the device
 * stream's lock, which the callback holds while it mixes; MIX_LockMixer holds it across many calls.
 *
 * A track that is silent (its gains 0 before and after a mix: a sound beyond its distance, a loop out of earshot,
 * music at volume 0) is not converted or mixed: its source only moves on by the time the mix covers, so it still
 * ends when it would and loops as many times.
 */
#define MINIMP3_IMPLEMENTATION
#define MINIMP3_NO_STDIO
#include "minimp3/minimp3_ex.h"

#include <SDL3_mixer/SDL_mixer.h>

#include <atomic>
#include <vector>

namespace {

enum class TrackState { Stopped, Playing, Paused };

constexpr int kChunkFrames = 4096;

} // namespace

struct MIX_Audio
{
    std::atomic<int> references{1};
    SDL_AudioSpec spec{};          // the format of pcm, or of what the MP3 decodes to (S16)
    std::vector<Uint8> pcm;        // predecoded audio
    std::vector<Uint8> mp3;        // an MP3 decoded as it plays
    Sint64 frames = -1;
};

struct MIX_Track
{
    MIX_Mixer *mixer = nullptr;
    MIX_Audio *audio = nullptr;
    SDL_AudioStream *converter = nullptr;
    TrackState state = TrackState::Stopped;
    int loops = 0;                 // more times to play after this one, -1 for ever
    float gain = 1.0f;
    float left = 1.0f;
    float right = 1.0f;
    size_t pcmPosition = 0;
    mp3dec_ex_t *mp3 = nullptr;
    bool sourceDone = false;
    float mixedLeft = 0.0f;        // the gains the last mix ended at
    float mixedRight = 0.0f;
    bool gainsFromStart = true;    // the first mix after MIX_PlayTrack starts at the track's gains (no fade in)
    bool silent = false;           // skipping: the converter is empty, the source moves on by time
    double skipFraction = 0.0;     // source frames carried over between silent mixes
};

struct MIX_Mixer
{
    SDL_AudioStream *stream = nullptr;
    SDL_AudioSpec spec{};
    float gain = 1.0f;
    std::vector<MIX_Track *> tracks;
    std::vector<float> mix;
    std::vector<float> trackBuffer;
    std::vector<mp3d_sample_t> decodeBuffer;
};

static void RetainAudio(MIX_Audio *audio)
{
    if (audio)
        audio->references.fetch_add(1);
}

static void ReleaseAudio(MIX_Audio *audio)
{
    if (audio && audio->references.fetch_sub(1) == 1)
        delete audio;
}

static void CloseTrackSource(MIX_Track *track)
{
    if (track->mp3)
    {
        mp3dec_ex_close(track->mp3);
        delete track->mp3;
        track->mp3 = nullptr;
    }
}

// a decoder for an MP3 audio (it reads the whole file once to index it, so not under the mixer's lock)
static mp3dec_ex_t *OpenMp3(MIX_Audio *audio)
{
    auto *mp3 = new mp3dec_ex_t;
    if (mp3dec_ex_open_buf(mp3, audio->mp3.data(), audio->mp3.size(), MP3D_SEEK_TO_SAMPLE) != 0)
    {
        delete mp3;
        return nullptr;
    }
    return mp3;
}

// back to the start of the audio; false when there is nothing to play
static bool RewindTrackSource(MIX_Track *track)
{
    track->pcmPosition = 0;
    if (!track->audio)
        return false;
    if (!track->audio->mp3.empty())
    {
        if (!track->mp3)
        {
            track->mp3 = OpenMp3(track->audio);
            if (!track->mp3)
                return false;
        }
        else if (mp3dec_ex_seek(track->mp3, 0) != 0)
        {
            return false;
        }
    }
    return true;
}

// A silent track's source moves on by the source frames this mix covers, as playing it would have, looping as
// playing it would have. False when it ended.
static bool SkipTrackSource(MIX_Mixer *mixer, MIX_Track *track, int frames)
{
    MIX_Audio *audio = track->audio;
    if (!track->silent)
    {
        // the converter holds source it has not given out yet: the source is that much behind where it was read
        if (audio->mp3.empty())
        {
            const size_t frameSize = (size_t)SDL_AUDIO_FRAMESIZE(audio->spec);
            const int queued = SDL_GetAudioStreamQueued(track->converter);
            const size_t back = (queued > 0 && frameSize) ? (size_t)queued / frameSize * frameSize : 0;
            track->pcmPosition = back < track->pcmPosition ? track->pcmPosition - back : 0;
        }
        SDL_ClearAudioStream(track->converter);
        track->silent = true;
        track->sourceDone = false;  // (a track draining its converter's tail is back in its source)
        track->skipFraction = 0.0;
    }

    const double owed = (double)frames * (double)audio->spec.freq / (double)mixer->spec.freq + track->skipFraction;
    size_t advance = (size_t)owed;
    track->skipFraction = owed - (double)advance;

    if (audio->mp3.empty())
    {
        const size_t frameSize = (size_t)SDL_AUDIO_FRAMESIZE(audio->spec);
        const size_t total = frameSize ? audio->pcm.size() / frameSize : 0;
        size_t position = frameSize ? track->pcmPosition / frameSize + advance : 0;
        while (position >= total)
        {
            if (track->loops == 0 || total == 0)
                return false;
            if (track->loops > 0)
                track->loops--;
            position -= total;
        }
        track->pcmPosition = position * frameSize;
        return true;
    }

    // an MP3: decoded and dropped (no conversion)
    if (!track->mp3)
        return false;
    const size_t channels = (size_t)audio->spec.channels;
    mixer->decodeBuffer.resize((size_t)kChunkFrames * channels);
    bool rewound = false;
    while (advance > 0)
    {
        const size_t wanted = SDL_min(advance, (size_t)kChunkFrames) * channels;
        const size_t samples = mp3dec_ex_read(track->mp3, mixer->decodeBuffer.data(), wanted);
        if (samples == 0)
        {
            if (track->loops == 0 || rewound || !RewindTrackSource(track))
                return false;
            if (track->loops > 0)
                track->loops--;
            rewound = true;     // (an empty audio must not loop here for ever)
            continue;
        }
        rewound = false;
        advance -= SDL_min(advance, samples / channels);
    }
    return true;
}

// Puts the next piece of the audio into the track's converter. False at the end of the audio.
static bool FeedTrackSource(MIX_Mixer *mixer, MIX_Track *track)
{
    MIX_Audio *audio = track->audio;
    if (!audio->mp3.empty())
    {
        if (!track->mp3)
            return false;
        const int channels = audio->spec.channels;
        mixer->decodeBuffer.resize((size_t)kChunkFrames * (size_t)channels);
        const size_t samples = mp3dec_ex_read(track->mp3, mixer->decodeBuffer.data(), mixer->decodeBuffer.size());
        if (samples == 0)
            return false;
        SDL_PutAudioStreamData(track->converter, mixer->decodeBuffer.data(), (int)(samples * sizeof(mp3d_sample_t)));
        return true;
    }

    const size_t frameSize = (size_t)SDL_AUDIO_FRAMESIZE(audio->spec);
    if (frameSize == 0 || track->pcmPosition >= audio->pcm.size())
        return false;
    const size_t chunk = SDL_min(audio->pcm.size() - track->pcmPosition, (size_t)kChunkFrames * frameSize);
    SDL_PutAudioStreamData(track->converter, audio->pcm.data() + track->pcmPosition, (int)chunk);
    track->pcmPosition += chunk;
    return true;
}

// the device stream's callback: its lock is held, the game thread waits for it to change tracks
static void SDLCALL MixCallback(void *userdata, SDL_AudioStream *stream, int additional_amount, int total_amount)
{
    (void)total_amount;
    auto *mixer = (MIX_Mixer *)userdata;
    const int frameBytes = (int)(sizeof(float) * 2);
    const int frames = additional_amount / frameBytes;
    if (frames <= 0)
        return;

    const size_t samples = (size_t)frames * 2;
    mixer->mix.assign(samples, 0.0f);
    mixer->trackBuffer.resize(samples);
    const int wanted = frames * frameBytes;

    for (MIX_Track *track : mixer->tracks)
    {
        if (track->state != TrackState::Playing || !track->audio || !track->converter)
            continue;

        const float left = track->gain * track->left;
        const float right = track->gain * track->right;
        if (track->gainsFromStart)
        {
            track->mixedLeft = left;
            track->mixedRight = right;
            track->gainsFromStart = false;
        }
        if (left == 0.0f && right == 0.0f && track->mixedLeft == 0.0f && track->mixedRight == 0.0f)
        {
            // nothing of it to hear in this mix, before or after: it only keeps its time
            if (!SkipTrackSource(mixer, track, frames))
            {
                track->state = TrackState::Stopped;
                track->sourceDone = true;
            }
            continue;
        }
        track->silent = false;

        int rewindsWithoutData = 0;
        while (!track->sourceDone && SDL_GetAudioStreamAvailable(track->converter) < wanted)
        {
            if (FeedTrackSource(mixer, track))
            {
                rewindsWithoutData = 0;
                continue;
            }
            // the end of the audio: loop, or let the converter give out what it holds
            if (track->loops != 0 && rewindsWithoutData == 0 && RewindTrackSource(track))
            {
                if (track->loops > 0)
                    track->loops--;
                rewindsWithoutData++;
                continue;
            }
            SDL_FlushAudioStream(track->converter);
            track->sourceDone = true;
        }

        int got = SDL_GetAudioStreamData(track->converter, mixer->trackBuffer.data(), wanted);
        if (got < 0)
            got = 0;
        const size_t gotSamples = (size_t)(got / (int)sizeof(float));
        // from the gains the last mix ended at to the new ones, across the whole mix (a track that ends within it
        // just stops part way)
        const float stepLeft = (left - track->mixedLeft) / (float)frames;
        const float stepRight = (right - track->mixedRight) / (float)frames;
        float gainLeft = track->mixedLeft;
        float gainRight = track->mixedRight;
        float *out = mixer->mix.data();
        const float *in = mixer->trackBuffer.data();
        for (size_t i = 0; i + 1 < gotSamples; i += 2)
        {
            gainLeft += stepLeft;
            gainRight += stepRight;
            out[i] += in[i] * gainLeft;
            out[i + 1] += in[i + 1] * gainRight;
        }
        track->mixedLeft = left;
        track->mixedRight = right;

        if (got < wanted && track->sourceDone)
            track->state = TrackState::Stopped;
    }

    if (mixer->gain != 1.0f)
    {
        for (float &sample : mixer->mix)
            sample *= mixer->gain;
    }
    SDL_PutAudioStreamData(stream, mixer->mix.data(), wanted);
}

/* ---------------------------------------------------------------------------------------------------------------
 * Loading
 * ------------------------------------------------------------------------------------------------------------- */
static bool IsWave(const Uint8 *data, size_t size)
{
    return size >= 12 && SDL_memcmp(data, "RIFF", 4) == 0 && SDL_memcmp(data + 8, "WAVE", 4) == 0;
}

static MIX_Audio *LoadWave(const Uint8 *data, size_t size)
{
    SDL_IOStream *io = SDL_IOFromConstMem(data, size);
    if (!io)
        return nullptr;
    SDL_AudioSpec spec{};
    Uint8 *pcm = nullptr;
    Uint32 length = 0;
    if (!SDL_LoadWAV_IO(io, true, &spec, &pcm, &length))
        return nullptr;

    auto *audio = new MIX_Audio;
    audio->spec = spec;
    audio->pcm.assign(pcm, pcm + length);
    SDL_free(pcm);
    const int frameSize = SDL_AUDIO_FRAMESIZE(spec);
    audio->frames = frameSize > 0 ? (Sint64)(length / (Uint32)frameSize) : 0;
    return audio;
}

static MIX_Audio *LoadMp3(std::vector<Uint8> &&data, bool predecode)
{
    mp3dec_ex_t decoder;
    if (mp3dec_ex_open_buf(&decoder, data.data(), data.size(), MP3D_SEEK_TO_SAMPLE) != 0 ||
        decoder.info.hz <= 0 || decoder.info.channels <= 0)
    {
        SDL_SetError("not an MP3 file");
        return nullptr;
    }

    auto *audio = new MIX_Audio;
    audio->spec.format = SDL_AUDIO_S16;
    audio->spec.channels = decoder.info.channels;
    audio->spec.freq = decoder.info.hz;
    audio->frames = decoder.samples ? (Sint64)(decoder.samples / (uint64_t)decoder.info.channels) : -1;

    if (predecode)
    {
        std::vector<mp3d_sample_t> samples;
        if (decoder.samples)
            samples.reserve((size_t)decoder.samples);
        std::vector<mp3d_sample_t> chunk((size_t)kChunkFrames * (size_t)decoder.info.channels);
        size_t read;
        while ((read = mp3dec_ex_read(&decoder, chunk.data(), chunk.size())) > 0)
            samples.insert(samples.end(), chunk.begin(), chunk.begin() + (ptrdiff_t)read);
        const Uint8 *bytes = (const Uint8 *)samples.data();
        audio->pcm.assign(bytes, bytes + samples.size() * sizeof(mp3d_sample_t));
        audio->frames = (Sint64)(samples.size() / (size_t)decoder.info.channels);
    }
    else
    {
        audio->mp3 = std::move(data);
    }
    mp3dec_ex_close(&decoder);
    return audio;
}

extern "C" {

bool MIX_Init(void)
{
    return true;
}

void MIX_Quit(void)
{
}

int MIX_GetNumAudioDecoders(void)
{
    return 2;
}

const char *MIX_GetAudioDecoder(int index)
{
    switch (index)
    {
    case 0:
        return "WAV";
    case 1:
        return "DRMP3";     // the engine's name for an MP3 decoder it may ask for; minimp3 here
    default:
        return nullptr;
    }
}

MIX_Audio *MIX_LoadAudio_IO(MIX_Mixer *mixer, SDL_IOStream *io, bool predecode, bool closeio)
{
    (void)mixer;
    if (!io)
    {
        SDL_SetError("MIX_LoadAudio_IO: no stream");
        return nullptr;
    }
    size_t size = 0;
    void *bytes = SDL_LoadFile_IO(io, &size, closeio);
    if (!bytes)
        return nullptr;

    MIX_Audio *audio;
    if (IsWave((const Uint8 *)bytes, size))
    {
        audio = LoadWave((const Uint8 *)bytes, size);
        SDL_free(bytes);
    }
    else
    {
        std::vector<Uint8> data((const Uint8 *)bytes, (const Uint8 *)bytes + size);
        SDL_free(bytes);
        audio = LoadMp3(std::move(data), predecode);
    }
    return audio;
}

MIX_Audio *MIX_LoadAudioWithProperties(SDL_PropertiesID props)
{
    auto *io = (SDL_IOStream *)SDL_GetPointerProperty(props, MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER, nullptr);
    const bool closeio = SDL_GetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN, false);
    const bool predecode = SDL_GetBooleanProperty(props, MIX_PROP_AUDIO_LOAD_PREDECODE_BOOLEAN, true);
    auto *mixer = (MIX_Mixer *)SDL_GetPointerProperty(props, MIX_PROP_AUDIO_LOAD_PREFERRED_MIXER_POINTER, nullptr);
    return MIX_LoadAudio_IO(mixer, io, predecode, closeio);
}

MIX_Audio *MIX_LoadRawAudio(MIX_Mixer *mixer, const void *data, size_t datalen, const SDL_AudioSpec *spec)
{
    (void)mixer;
    if (!data || !spec || SDL_AUDIO_FRAMESIZE(*spec) <= 0)
    {
        SDL_SetError("MIX_LoadRawAudio: invalid parameters");
        return nullptr;
    }
    auto *audio = new MIX_Audio;
    audio->spec = *spec;
    audio->pcm.assign((const Uint8 *)data, (const Uint8 *)data + datalen);
    audio->frames = (Sint64)(datalen / (size_t)SDL_AUDIO_FRAMESIZE(*spec));
    return audio;
}

void MIX_DestroyAudio(MIX_Audio *audio)
{
    // tracks keep their own reference until they let go of it
    ReleaseAudio(audio);
}

Sint64 MIX_GetAudioDuration(MIX_Audio *audio)
{
    return audio ? audio->frames : -1;
}

bool MIX_GetAudioFormat(MIX_Audio *audio, SDL_AudioSpec *spec)
{
    if (!audio || !spec)
        return false;
    *spec = audio->spec;
    return true;
}

/* ---------------------------------------------------------------------------------------------------------------
 * The mixer
 * ------------------------------------------------------------------------------------------------------------- */

// The sound stops while the activity is in the background and goes on when it is back (an SDL event watch: run
// on the java side's thread when the events happen; pausing the device stream is safe from there).
static bool SDLCALL MixerLifecycleWatch(void *userdata, SDL_Event *event)
{
    auto *mixer = (MIX_Mixer *)userdata;
    switch (event->type)
    {
    case SDL_EVENT_WILL_ENTER_BACKGROUND:
        SDL_PauseAudioStreamDevice(mixer->stream);
        break;
    case SDL_EVENT_DID_ENTER_FOREGROUND:
        SDL_ResumeAudioStreamDevice(mixer->stream);
        break;
    default:
        break;
    }
    return true;
}

MIX_Mixer *MIX_CreateMixerDevice(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec)
{
    auto *mixer = new MIX_Mixer;
    SDL_AudioSpec deviceSpec{};
    int frames = 0;
    int freq = spec ? spec->freq : 0;
#ifdef __ANDROID__
    /* Android mixes at 48 kHz: what SDL reports for the default device (44100) made AAudio drop the low latency
       path for a resampled one (the log: "perfMode changed from 12 to 10"). The game's sounds (11/22/44 kHz) are
       converted by the mixer's audio stream anyway. */
    if (freq <= 0)
        freq = 48000;
#endif
    if (freq <= 0 && SDL_GetAudioDeviceFormat(devid, &deviceSpec, &frames))
        freq = deviceSpec.freq;
    mixer->spec.format = SDL_AUDIO_F32;
    mixer->spec.channels = 2;
    mixer->spec.freq = freq > 0 ? freq : 48000;

    mixer->stream = SDL_OpenAudioDeviceStream(devid, &mixer->spec, MixCallback, mixer);
    if (!mixer->stream)
    {
        delete mixer;
        return nullptr;
    }
    SDL_ResumeAudioStreamDevice(mixer->stream);
    SDL_AddEventWatch(MixerLifecycleWatch, mixer);
    return mixer;
}

static void FreeTrack(MIX_Track *track)
{
    CloseTrackSource(track);
    if (track->converter)
        SDL_DestroyAudioStream(track->converter);
    ReleaseAudio(track->audio);
    delete track;
}

void MIX_DestroyMixer(MIX_Mixer *mixer)
{
    if (!mixer)
        return;
    SDL_RemoveEventWatch(MixerLifecycleWatch, mixer);
    // no callback runs after this
    SDL_DestroyAudioStream(mixer->stream);
    for (MIX_Track *track : mixer->tracks)
        FreeTrack(track);
    delete mixer;
}

bool MIX_GetMixerFormat(MIX_Mixer *mixer, SDL_AudioSpec *spec)
{
    if (!mixer || !spec)
        return false;
    *spec = mixer->spec;
    return true;
}

bool MIX_SetMixerGain(MIX_Mixer *mixer, float gain)
{
    if (!mixer)
        return false;
    SDL_LockAudioStream(mixer->stream);
    mixer->gain = SDL_max(gain, 0.0f);
    SDL_UnlockAudioStream(mixer->stream);
    return true;
}

void MIX_LockMixer(MIX_Mixer *mixer)
{
    if (mixer)
        SDL_LockAudioStream(mixer->stream);
}

void MIX_UnlockMixer(MIX_Mixer *mixer)
{
    if (mixer)
        SDL_UnlockAudioStream(mixer->stream);
}

/* ---------------------------------------------------------------------------------------------------------------
 * Tracks
 * ------------------------------------------------------------------------------------------------------------- */
MIX_Track *MIX_CreateTrack(MIX_Mixer *mixer)
{
    if (!mixer)
    {
        SDL_SetError("MIX_CreateTrack: no mixer");
        return nullptr;
    }
    auto *track = new MIX_Track;
    track->mixer = mixer;
    SDL_LockAudioStream(mixer->stream);
    mixer->tracks.push_back(track);
    SDL_UnlockAudioStream(mixer->stream);
    return track;
}

void MIX_DestroyTrack(MIX_Track *track)
{
    if (!track)
        return;
    MIX_Mixer *mixer = track->mixer;
    SDL_LockAudioStream(mixer->stream);
    for (size_t i = 0; i < mixer->tracks.size(); i++)
    {
        if (mixer->tracks[i] == track)
        {
            mixer->tracks.erase(mixer->tracks.begin() + (ptrdiff_t)i);
            break;
        }
    }
    SDL_UnlockAudioStream(mixer->stream);
    FreeTrack(track);
}

bool MIX_SetTrackAudio(MIX_Track *track, MIX_Audio *audio)
{
    if (!track)
        return false;
    SDL_AudioStream *converter = nullptr;
    if (audio)
    {
        converter = SDL_CreateAudioStream(&audio->spec, &track->mixer->spec);
        if (!converter)
            return false;
        RetainAudio(audio);
    }

    SDL_LockAudioStream(track->mixer->stream);
    SDL_AudioStream *oldConverter = track->converter;
    MIX_Audio *oldAudio = track->audio;
    mp3dec_ex_t *oldMp3 = track->mp3;
    track->mp3 = nullptr;
    track->converter = converter;
    track->audio = audio;
    track->state = TrackState::Stopped;
    track->sourceDone = false;
    track->pcmPosition = 0;
    track->silent = false;
    SDL_UnlockAudioStream(track->mixer->stream);

    if (oldMp3)
    {
        mp3dec_ex_close(oldMp3);
        delete oldMp3;
    }

    if (oldConverter)
        SDL_DestroyAudioStream(oldConverter);
    ReleaseAudio(oldAudio);
    return true;
}

bool MIX_SetTrackLoops(MIX_Track *track, int num_loops)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    track->loops = num_loops < 0 ? -1 : num_loops;
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

bool MIX_PlayTrack(MIX_Track *track, SDL_PropertiesID options)
{
    (void)options;
    if (!track || !track->audio)
    {
        SDL_SetError("MIX_PlayTrack: no audio on the track");
        return false;
    }
    // an MP3's first decoder is made before the lock: making it reads the whole file (only the game thread sets a
    // track's audio and decoder, so nothing else makes one meanwhile)
    mp3dec_ex_t *opened = nullptr;
    if (!track->audio->mp3.empty() && !track->mp3)
        opened = OpenMp3(track->audio);

    SDL_LockAudioStream(track->mixer->stream);
    if (opened && !track->mp3)
    {
        track->mp3 = opened;
        opened = nullptr;
    }
    SDL_ClearAudioStream(track->converter);
    const bool ok = RewindTrackSource(track);
    track->sourceDone = !ok;
    track->state = ok ? TrackState::Playing : TrackState::Stopped;
    track->gainsFromStart = true;
    track->silent = false;
    track->skipFraction = 0.0;
    SDL_UnlockAudioStream(track->mixer->stream);
    if (opened)
    {
        mp3dec_ex_close(opened);
        delete opened;
    }
    if (!ok)
        SDL_SetError("MIX_PlayTrack: the audio can't be decoded");
    return ok;
}

bool MIX_StopTrack(MIX_Track *track, Sint64 fade_out_frames)
{
    (void)fade_out_frames;
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    track->state = TrackState::Stopped;
    if (track->converter)
        SDL_ClearAudioStream(track->converter);
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

bool MIX_PauseTrack(MIX_Track *track)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    if (track->state == TrackState::Playing)
        track->state = TrackState::Paused;
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

bool MIX_ResumeTrack(MIX_Track *track)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    if (track->state == TrackState::Paused)
        track->state = TrackState::Playing;
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

bool MIX_TrackPlaying(MIX_Track *track)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    const bool playing = track->state == TrackState::Playing;
    SDL_UnlockAudioStream(track->mixer->stream);
    return playing;
}

bool MIX_TrackPaused(MIX_Track *track)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    const bool paused = track->state == TrackState::Paused;
    SDL_UnlockAudioStream(track->mixer->stream);
    return paused;
}

bool MIX_SetTrackGain(MIX_Track *track, float gain)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    track->gain = SDL_max(gain, 0.0f);
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

bool MIX_SetTrackStereo(MIX_Track *track, const MIX_StereoGains *gains)
{
    if (!track)
        return false;
    SDL_LockAudioStream(track->mixer->stream);
    track->left = gains ? gains->left : 1.0f;
    track->right = gains ? gains->right : 1.0f;
    SDL_UnlockAudioStream(track->mixer->stream);
    return true;
}

} // extern "C"
