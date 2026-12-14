/**
 * Élő-teszt segédprogram (#118): 1 kHz-es szinuszt játszik az aqulify_sink-be, és jelzésre szünetel / folytatja,
 * ahogy egy valódi lejátszó a szünetnél: pw_stream_set_active(false) („corked” hangfolyam). A pw-play ilyet nem tud.
 *
 * Használat: aq_pause_player [mintavétel=48000]
 *   SIGUSR1: szünet, SIGUSR2: folytatás, SIGTERM / SIGINT: kilépés.
 * Csak a tests/live/ tesztjei használják (live_upsample_live.py, K14j); a kiadásba nem kerül.
 */
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

namespace {

constexpr double kPi = 3.14159265358979323846;

struct State {
    pw_main_loop* loop = nullptr;
    pw_stream* stream = nullptr;
    double phase = 0.0;
    uint32_t rate = 48000;
};

void onProcess(void* userdata) {
    auto* s = static_cast<State*>(userdata);
    pw_buffer* b = pw_stream_dequeue_buffer(s->stream);
    if (!b) return;
    spa_buffer* buf = b->buffer;
    auto* dst = static_cast<float*>(buf->datas[0].data);
    if (!dst) {
        pw_stream_queue_buffer(s->stream, b);
        return;
    }
    const uint32_t stride = sizeof(float) * 2;
    uint32_t n = buf->datas[0].maxsize / stride;
    if (b->requested && b->requested < n) n = static_cast<uint32_t>(b->requested);
    const double step = 2.0 * kPi * 1000.0 / static_cast<double>(s->rate);
    for (uint32_t i = 0; i < n; ++i) {
        s->phase += step;
        if (s->phase >= 2.0 * kPi) s->phase -= 2.0 * kPi;
        const float v = 0.3f * static_cast<float>(std::sin(s->phase));
        dst[i * 2] = v;
        dst[i * 2 + 1] = v;
    }
    buf->datas[0].chunk->offset = 0;
    buf->datas[0].chunk->stride = stride;
    buf->datas[0].chunk->size = n * stride;
    pw_stream_queue_buffer(s->stream, b);
}

void onPause(void* userdata, int) {
    auto* s = static_cast<State*>(userdata);
    pw_stream_set_active(s->stream, false);
    std::fprintf(stderr, "szünet\n");
}

void onResume(void* userdata, int) {
    auto* s = static_cast<State*>(userdata);
    pw_stream_set_active(s->stream, true);
    std::fprintf(stderr, "folytatás\n");
}

void onQuit(void* userdata, int) { pw_main_loop_quit(static_cast<State*>(userdata)->loop); }

}  // namespace

int main(int argc, char* argv[]) {
    State s;
    if (argc > 1) s.rate = static_cast<uint32_t>(std::strtoul(argv[1], nullptr, 10));
    if (s.rate < 8000 || s.rate > 768000) s.rate = 48000;
    pw_init(&argc, &argv);
    s.loop = pw_main_loop_new(nullptr);
    pw_loop* l = pw_main_loop_get_loop(s.loop);
    pw_loop_add_signal(l, SIGUSR1, onPause, &s);
    pw_loop_add_signal(l, SIGUSR2, onResume, &s);
    pw_loop_add_signal(l, SIGINT, onQuit, &s);
    pw_loop_add_signal(l, SIGTERM, onQuit, &s);

    static pw_stream_events events{};
    events.version = PW_VERSION_STREAM_EVENTS;
    events.process = onProcess;
    s.stream = pw_stream_new_simple(
        l, "aq-pause-player",
        pw_properties_new(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Playback",
                          PW_KEY_MEDIA_ROLE, "Music", PW_KEY_TARGET_OBJECT, "aqulify_sink",
                          PW_KEY_APP_NAME, "aq-pause-player", nullptr),
        &events, &s);

    uint8_t podBuf[1024];
    spa_pod_builder b = SPA_POD_BUILDER_INIT(podBuf, sizeof(podBuf));
    spa_audio_info_raw info{};
    info.format = SPA_AUDIO_FORMAT_F32;
    info.channels = 2;
    info.rate = s.rate;
    info.position[0] = SPA_AUDIO_CHANNEL_FL;
    info.position[1] = SPA_AUDIO_CHANNEL_FR;
    const spa_pod* params[1] = { spa_format_audio_raw_build(&b, SPA_PARAM_EnumFormat, &info) };
    pw_stream_connect(s.stream, PW_DIRECTION_OUTPUT, PW_ID_ANY,
                      static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_MAP_BUFFERS |
                                                   PW_STREAM_FLAG_RT_PROCESS),
                      params, 1);
    pw_main_loop_run(s.loop);
    pw_stream_destroy(s.stream);
    pw_main_loop_destroy(s.loop);
    pw_deinit();
    return 0;
}
