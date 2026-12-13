/*
 * SDL3_mixer/SDL_mixer.h on Android: the part of the SDL3_mixer 3.x API the SDL3 audio engine of the restoration
 * uses (base/Audio/DkAudioEngine_SDL3), implemented in android/dk_mixer.cpp on an SDL3 audio stream.
 *
 * Decoders: WAV (SDL_LoadWAV_IO: PCM, IMA/MS ADPCM, float) and MP3 (minimp3; streamed from memory unless
 * predecoded). Tracks are mixed in 32 bit float stereo at the device's rate; each one converts its audio with an
 * SDL_AudioStream of its own, so sounds stay in memory in their own format.
 */
#ifndef DK_ANDROID_SDL_MIXER_H
#define DK_ANDROID_SDL_MIXER_H

#include <SDL3/SDL.h>

#define SDL_MIXER_MAJOR_VERSION 3
#define SDL_MIXER_MINOR_VERSION 0
#define SDL_MIXER_MICRO_VERSION 0

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MIX_Mixer MIX_Mixer;
typedef struct MIX_Audio MIX_Audio;
typedef struct MIX_Track MIX_Track;

typedef struct MIX_StereoGains
{
    float left;
    float right;
} MIX_StereoGains;

/* MIX_LoadAudioWithProperties */
#define MIX_PROP_AUDIO_LOAD_IOSTREAM_POINTER "SDL_mixer.audio.load.iostream"
#define MIX_PROP_AUDIO_LOAD_CLOSEIO_BOOLEAN "SDL_mixer.audio.load.closeio"
#define MIX_PROP_AUDIO_LOAD_PREDECODE_BOOLEAN "SDL_mixer.audio.load.predecode"
#define MIX_PROP_AUDIO_LOAD_PREFERRED_MIXER_POINTER "SDL_mixer.audio.load.preferred_mixer"
#define MIX_PROP_AUDIO_DECODER_STRING "SDL_mixer.audio.decoder"

bool MIX_Init(void);
void MIX_Quit(void);

int MIX_GetNumAudioDecoders(void);
const char *MIX_GetAudioDecoder(int index);

MIX_Mixer *MIX_CreateMixerDevice(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec);
void MIX_DestroyMixer(MIX_Mixer *mixer);
bool MIX_GetMixerFormat(MIX_Mixer *mixer, SDL_AudioSpec *spec);
bool MIX_SetMixerGain(MIX_Mixer *mixer, float gain);
/* Holds the mixer (its device stream's lock, which the mixing callback holds while it mixes): the calls made until
   MIX_UnlockMixer go in without waiting for a mix each. Recursive. */
void MIX_LockMixer(MIX_Mixer *mixer);
void MIX_UnlockMixer(MIX_Mixer *mixer);

MIX_Audio *MIX_LoadAudio_IO(MIX_Mixer *mixer, SDL_IOStream *io, bool predecode, bool closeio);
MIX_Audio *MIX_LoadAudioWithProperties(SDL_PropertiesID props);
MIX_Audio *MIX_LoadRawAudio(MIX_Mixer *mixer, const void *data, size_t datalen, const SDL_AudioSpec *spec);
void MIX_DestroyAudio(MIX_Audio *audio);
Sint64 MIX_GetAudioDuration(MIX_Audio *audio);
bool MIX_GetAudioFormat(MIX_Audio *audio, SDL_AudioSpec *spec);

MIX_Track *MIX_CreateTrack(MIX_Mixer *mixer);
void MIX_DestroyTrack(MIX_Track *track);
bool MIX_SetTrackAudio(MIX_Track *track, MIX_Audio *audio);
bool MIX_SetTrackLoops(MIX_Track *track, int num_loops);
bool MIX_PlayTrack(MIX_Track *track, SDL_PropertiesID options);
bool MIX_StopTrack(MIX_Track *track, Sint64 fade_out_frames);
bool MIX_PauseTrack(MIX_Track *track);
bool MIX_ResumeTrack(MIX_Track *track);
bool MIX_TrackPlaying(MIX_Track *track);
bool MIX_TrackPaused(MIX_Track *track);
bool MIX_SetTrackGain(MIX_Track *track, float gain);
bool MIX_SetTrackStereo(MIX_Track *track, const MIX_StereoGains *gains);

#ifdef __cplusplus
}
#endif

#endif /* DK_ANDROID_SDL_MIXER_H */
