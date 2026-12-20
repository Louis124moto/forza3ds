/* Buffers are refilled on a dedicated high-priority thread woken by the DSP
 * frame callback, so audio does not depend on the video frame rate. */
#include "engine_audio.h"
#include "speech.h"
#include "amb_birds_bin.h"
#include "amb_crickets_bin.h"
#include "amb_stream_bin.h"
#include "amb_waves_bin.h"
#include <3ds.h>
#include <string.h>

#define RATE 22050.0f
#define SAMPLES 368          /* about 16.7 ms */
#define BUFFERS 4
#define STACK_SIZE (8 * 1024)

static ndspWaveBuf s_wave[BUFFERS];
static s16 *s_pcm;
static F3DSSynth s_synth;
static F3DSSynthParams s_params;
static F3DSAmbienceParams s_around;
static F3DSAmbience s_amb;
static int16_t s_car[SAMPLES];
static F3DSSpeech s_speech;
static int s_words[SPEECH_UTTERANCE_MAX], s_wordCount;
static float s_voiceVolume;
static int16_t s_voice[SAMPLES];
static LightLock s_lock;
static LightEvent s_event;
static Thread s_thread;
static volatile bool s_quit;
static bool s_ready;

static void fill_free_buffers(void)
{
	for (int i = 0; i < BUFFERS; ++i) {
		if (s_wave[i].status != NDSP_WBUF_FREE && s_wave[i].status != NDSP_WBUF_DONE)
			continue;
		F3DSSynthParams p;
		F3DSAmbienceParams around;
		int words[SPEECH_UTTERANCE_MAX], wordCount;
		float voiceVolume;
		LightLock_Lock(&s_lock);
		p = s_params;
		around = s_around;
		wordCount = s_wordCount;
		memcpy(words, s_words, sizeof(words));
		voiceVolume = s_voiceVolume;
		s_wordCount = 0;
		s_params.impact = 0.0f; /* an impact is heard once */
		LightLock_Unlock(&s_lock);
		/* Live engine audio is always procedural. A sampled loop would bypass
		 * combustion, intake, exhaust and mechanical-part interactions. */
		p.bank = NULL;
		s16 *dst = s_pcm + i * SAMPLES * 2;
		synth_render(&s_synth, &p, s_car, SAMPLES, RATE);
		ambience_render(&s_amb, &around, s_car, dst, SAMPLES);
		if (wordCount > 0)
			speech_say(&s_speech, words, wordCount);
		if (speech_busy(&s_speech)) {
			memset(s_voice, 0, sizeof(s_voice));
			speech_render(&s_speech, s_voice, SAMPLES, RATE, voiceVolume);
			for (int k = 0; k < SAMPLES; ++k) {
				for (int ch = 0; ch < 2; ++ch) {
					const int mixed = dst[k * 2 + ch] + s_voice[k];
					dst[k * 2 + ch] = (s16)(mixed > 32767 ? 32767 : mixed < -32768 ? -32768 : mixed);
				}
			}
		}
		DSP_FlushDataCache(dst, SAMPLES * 2 * sizeof(s16));
		ndspChnWaveBufAdd(0, &s_wave[i]);
	}
}

static void audio_thread(void *arg)
{
	(void)arg;
	while (!s_quit) {
		fill_free_buffers();
		LightEvent_Wait(&s_event);
	}
}

static void on_dsp_frame(void *data)
{
	(void)data;
	LightEvent_Signal(&s_event);
}

bool engine_audio_init(void)
{
	if (R_FAILED(ndspInit()))
		return false;
	s_pcm = linearAlloc(sizeof(s16) * SAMPLES * 2 * BUFFERS);
	if (!s_pcm) {
		ndspExit();
		return false;
	}
	synth_init(&s_synth);
	speech_init(&s_speech);
	ambience_init(&s_amb);
	ambience_set_loop(&s_amb, F3DS_AMB_BIRDS, amb_birds_bin, (size_t)(amb_birds_bin_end - amb_birds_bin));
	ambience_set_loop(&s_amb, F3DS_AMB_CRICKETS, amb_crickets_bin,
		(size_t)(amb_crickets_bin_end - amb_crickets_bin));
	ambience_set_loop(&s_amb, F3DS_AMB_WAVES, amb_waves_bin, (size_t)(amb_waves_bin_end - amb_waves_bin));
	ambience_set_loop(&s_amb, F3DS_AMB_STREAM, amb_stream_bin, (size_t)(amb_stream_bin_end - amb_stream_bin));
	memset(&s_params, 0, sizeof(s_params));
	memset(&s_around, 0, sizeof(s_around));
	memset(s_wave, 0, sizeof(s_wave));
	for (int i = 0; i < BUFFERS; ++i) {
		s_wave[i].data_vaddr = s_pcm + i * SAMPLES * 2;
		s_wave[i].nsamples = SAMPLES;
	}
	ndspSetOutputMode(NDSP_OUTPUT_STEREO);
	ndspChnReset(0);
	ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
	ndspChnSetRate(0, RATE);
	ndspChnSetFormat(0, NDSP_FORMAT_STEREO_PCM16);
	float mix[12] = { 0.9f, 0.9f };
	ndspChnSetMix(0, mix);

	LightLock_Init(&s_lock);
	LightEvent_Init(&s_event, RESET_ONESHOT);
	s_quit = false;
	s32 priority = 0x30;
	svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
	s_thread = threadCreate(audio_thread, NULL, STACK_SIZE, priority - 1, -2, false);
	if (!s_thread) {
		linearFree(s_pcm);
		s_pcm = NULL;
		ndspExit();
		return false;
	}
	ndspSetCallback(on_dsp_frame, NULL);
	s_ready = true;
	return true;
}

void engine_audio_set(const F3DSSynthParams *p, const F3DSAmbienceParams *a)
{
	if (!s_ready)
		return;
	LightLock_Lock(&s_lock);
	const float pending = s_params.impact;
	s_params = *p;
	/* Do not let a caller accidentally switch the live game back to sampled
	 * loops: all installed parts must reach the procedural engine voice. */
	s_params.bank = NULL;
	s_around = *a;
	s_params.impact = fmaxf(p->impact, pending);
	LightLock_Unlock(&s_lock);
}

void engine_audio_speak(const int *words, int count, float volume)
{
	if (!s_ready || !words || count <= 0)
		return;
	if (count > SPEECH_UTTERANCE_MAX)
		count = SPEECH_UTTERANCE_MAX;
	LightLock_Lock(&s_lock);
	memcpy(s_words, words, sizeof(int) * (size_t)count);
	s_wordCount = count;
	s_voiceVolume = volume;
	LightLock_Unlock(&s_lock);
}

void engine_audio_pause(bool paused)
{
	if (s_ready)
		ndspChnSetPaused(0, paused);
}

void engine_audio_exit(void)
{
	if (!s_ready)
		return;
	ndspSetCallback(NULL, NULL);
	s_quit = true;
	LightEvent_Signal(&s_event);
	threadJoin(s_thread, U64_MAX);
	threadFree(s_thread);
	ndspChnWaveBufClear(0);
	ndspChnReset(0);
	linearFree(s_pcm);
	s_pcm = NULL;
	ndspExit();
	s_ready = false;
}
