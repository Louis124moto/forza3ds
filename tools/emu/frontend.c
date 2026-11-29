// Minimal headless libretro frontend: runs a 3DSX in the Azahar core with the
// software renderer, feeds scripted input and writes screenshots (PPM).
//   frontend core.so game.3dsx script.txt workdir
// Set F3DS_OLD3DS=1 to emulate an Old 3DS instead of a New 3DS.
// Script commands, one per line:
//   run N              advance N video frames
//   hold BTN           keep a button down   (A B X Y L R START SELECT UP DOWN LEFT RIGHT)
//   release BTN
//   tap BTN N          press for 4 frames then run N more
//   stick X Y          circle pad, -1..1
//   cstick X Y         C-stick, -1..1
//   shot name.ppm      save the last frame
#include <dlfcn.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

static unsigned pixelFormat = RETRO_PIXEL_FORMAT_0RGB1555;
static uint8_t *frame;
static unsigned frameW, frameH;
static bool buttons[16];
static float analog[2][2];
static const char *workDir;
static long frames;
static int verbose;

static void logPrint(enum retro_log_level level, const char *fmt, ...) {
    if (level < RETRO_LOG_WARN && !verbose) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static bool environment(unsigned cmd, void *data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
            pixelFormat = *(const unsigned *)data;
            return true;
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *(const char **)data = workDir;
            return true;
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            ((struct retro_log_callback *)data)->log = logPrint;
            return true;
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            struct retro_variable *v = data;
            static const struct { const char *k, *v; } options[] = {
                {"citra_graphics_api", "Software"},
                {"citra_use_cpu_jit", "enabled"},
                {"citra_use_virtual_sd", "enabled"},
                {"citra_use_libretro_save_path", "enabled"},
                {"citra_layout_option", "default"},
                {"citra_resolution_factor", "1"},
                {"citra_is_new_3ds", "New 3DS"},
                {"citra_audio_emulation", "hle"},
            };
            for (size_t i = 0; i < sizeof options / sizeof *options; ++i)
                if (strcmp(v->key, options[i].k) == 0) {
                    v->value = options[i].v;
                    if (strcmp(v->key, "citra_is_new_3ds") == 0 && getenv("F3DS_OLD3DS"))
                        v->value = "Old 3DS";
                    return true;
                }
            v->value = NULL;
            return false;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *(bool *)data = false;
            return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *(bool *)data = true;
            return true;
        default:
            return false;
    }
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch) {
    if (!data || data == RETRO_HW_FRAME_BUFFER_VALID) return;
    if (w != frameW || h != frameH) {
        frame = realloc(frame, (size_t)w * h * 3);
        frameW = w;
        frameH = h;
    }
    for (unsigned y = 0; y < h; ++y) {
        const uint8_t *row = (const uint8_t *)data + y * pitch;
        for (unsigned x = 0; x < w; ++x) {
            uint8_t *out = frame + (y * w + x) * 3;
            if (pixelFormat == RETRO_PIXEL_FORMAT_XRGB8888) {
                uint32_t p = ((const uint32_t *)row)[x];
                out[0] = p >> 16;
                out[1] = p >> 8;
                out[2] = p;
            } else {
                uint16_t p = ((const uint16_t *)row)[x];
                out[0] = (p >> 11) << 3;
                out[1] = ((p >> 5) & 63) << 2;
                out[2] = (p & 31) << 3;
            }
        }
    }
}

static void audio(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audioBatch(const int16_t *d, size_t n) { (void)d; return n; }
static void inputPoll(void) {}
static int16_t inputState(unsigned port, unsigned device, unsigned index, unsigned id) {
    if (port) return 0;
    if (device == RETRO_DEVICE_JOYPAD) {
        if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
            int16_t m = 0;
            for (int i = 0; i < 16; ++i) m |= buttons[i] << i;
            return m;
        }
        return id < 16 ? buttons[id] : 0;
    }
    if (device == RETRO_DEVICE_ANALOG && index < 2 && id < 2) {
        float v = analog[index][id];
        if (id == 1) v = -v;
        return (int16_t)(v * 32767);
    }
    return 0;
}

static int buttonId(const char *n) {
    static const struct { const char *n; int id; } map[] = {
        {"A", RETRO_DEVICE_ID_JOYPAD_A}, {"B", RETRO_DEVICE_ID_JOYPAD_B},
        {"X", RETRO_DEVICE_ID_JOYPAD_X}, {"Y", RETRO_DEVICE_ID_JOYPAD_Y},
        {"L", RETRO_DEVICE_ID_JOYPAD_L}, {"R", RETRO_DEVICE_ID_JOYPAD_R},
        {"START", RETRO_DEVICE_ID_JOYPAD_START}, {"SELECT", RETRO_DEVICE_ID_JOYPAD_SELECT},
        {"UP", RETRO_DEVICE_ID_JOYPAD_UP}, {"DOWN", RETRO_DEVICE_ID_JOYPAD_DOWN},
        {"LEFT", RETRO_DEVICE_ID_JOYPAD_LEFT}, {"RIGHT", RETRO_DEVICE_ID_JOYPAD_RIGHT},
    };
    for (size_t i = 0; i < sizeof map / sizeof *map; ++i)
        if (strcmp(map[i].n, n) == 0) return map[i].id;
    fprintf(stderr, "unknown button %s\n", n);
    exit(2);
}

int main(int argc, char **argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: %s core game script workdir\n", argv[0]);
        return 2;
    }
    verbose = getenv("EMU_VERBOSE") != NULL;
    workDir = argv[4];
    void *core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!core) { fprintf(stderr, "%s\n", dlerror()); return 1; }
#define SYM(name) __typeof__(name) *p_##name = (__typeof__(name) *)dlsym(core, #name)
    SYM(retro_set_environment); SYM(retro_set_video_refresh); SYM(retro_set_audio_sample);
    SYM(retro_set_audio_sample_batch); SYM(retro_set_input_poll); SYM(retro_set_input_state);
    SYM(retro_init); SYM(retro_load_game); SYM(retro_run); SYM(retro_unload_game); SYM(retro_deinit);
    p_retro_set_environment(environment);
    p_retro_init();
    p_retro_set_video_refresh(video);
    p_retro_set_audio_sample(audio);
    p_retro_set_audio_sample_batch(audioBatch);
    p_retro_set_input_poll(inputPoll);
    p_retro_set_input_state(inputState);
    struct retro_game_info game = {.path = argv[2]};
    if (!p_retro_load_game(&game)) { fprintf(stderr, "load failed\n"); return 1; }
    FILE *s = fopen(argv[3], "r");
    if (!s) { perror(argv[3]); return 1; }
    char line[256], cmd[32], a[200];
    while (fgets(line, sizeof line, s)) {
        float x, y;
        int n = 0;
        if (sscanf(line, "%31s", cmd) != 1 || cmd[0] == '#') continue;
        if (!strcmp(cmd, "run") && sscanf(line, "%*s %d", &n) == 1) {
            for (int i = 0; i < n; ++i, ++frames) p_retro_run();
        } else if (!strcmp(cmd, "hold") && sscanf(line, "%*s %199s", a) == 1) {
            buttons[buttonId(a)] = true;
        } else if (!strcmp(cmd, "release") && sscanf(line, "%*s %199s", a) == 1) {
            buttons[buttonId(a)] = false;
        } else if (!strcmp(cmd, "tap") && sscanf(line, "%*s %199s %d", a, &n) == 2) {
            int id = buttonId(a);
            buttons[id] = true;
            for (int i = 0; i < 6; ++i, ++frames) p_retro_run();
            buttons[id] = false;
            for (int i = 0; i < n; ++i, ++frames) p_retro_run();
        } else if (!strcmp(cmd, "stick") && sscanf(line, "%*s %f %f", &x, &y) == 2) {
            analog[0][0] = x; analog[0][1] = y;
        } else if (!strcmp(cmd, "cstick") && sscanf(line, "%*s %f %f", &x, &y) == 2) {
            analog[1][0] = x; analog[1][1] = y;
        } else if (!strcmp(cmd, "shot") && sscanf(line, "%*s %199s", a) == 1) {
            FILE *o = fopen(a, "wb");
            if (o && frame) {
                fprintf(o, "P6\n%u %u\n255\n", frameW, frameH);
                fwrite(frame, 3, (size_t)frameW * frameH, o);
                fclose(o);
                fprintf(stderr, "shot %s at frame %ld\n", a, frames);
            }
        }
    }
    fclose(s);
    fflush(NULL);
    _Exit(0); // the core's static destructors are not needed here
}
