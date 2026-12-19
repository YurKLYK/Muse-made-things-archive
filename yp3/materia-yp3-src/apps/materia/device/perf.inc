/* Included by the device entry point. The entire recorder is a build option. */
#ifdef MATERIA_PERF
#include "core_alloc.h"
#include <stdio.h>
#include <stdlib.h>

struct Counters {
    uint64_t us;
    uint32_t count;
    uint32_t peak;
};

static struct {
    struct Counters stage[MATERIA_METRIC_COUNT], draw, transfer;
    uint64_t play_us, bytes, play_bytes;
    uint32_t starved, ended, bands, full, playing_bands, deferred;
    uint32_t pcm_min, pcm_max, pcm_capacity;
    unsigned int stack_peak;
    size_t heap_min;
    uint32_t wall_start, last_sample;
    uint32_t cpu_start, idle_start, decoder_start;
    bool playing, active;
} metrics;

enum MateriaPerfMode materia_perf_mode = MATERIA_DAMAGE;
int materia_perf_hz = 2;
bool materia_perf_animation = true;
static unsigned int decoder_id = 0;

static uint32_t perf_us(void)
{
    return *(volatile uint32_t *)SL6801_COUNTER_LO;
}

uint32_t materia_perf_start(void)
{
    return metrics.active ? perf_us() | 1u : 0;
}

static void account(struct Counters *counter, uint32_t us)
{
    counter->us += us;
    if (us > counter->peak)
        counter->peak = us;
    ++counter->count;
}

void materia_perf_end(enum MateriaMetric metric, uint32_t start)
{
    if (start)
        account(&metrics.stage[metric], perf_us() - (start & ~1u));
}

void materia_perf_decoder(unsigned int thread_id)
{
    decoder_id = thread_id;
}

void materia_perf_starved(bool track_end)
{
    if (metrics.active) {
        if (track_end)
            ++metrics.ended;
        else
            ++metrics.starved;
    }
}

void materia_perf_read_config(void)
{
    char config[256];
    int fd = open("/.rockbox/materia-perf.cfg", O_RDONLY);
    if (fd < 0)
        return;
    int n = read(fd, config, sizeof(config) - 1);
    close(fd);
    if (n <= 0)
        return;
    config[n] = '\0';
    for (char *line = config; line && *line;) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        char *cr = strchr(line, '\r');
        if (cr)
            *cr = '\0';
        if (!strcmp(line, "mode=full")) materia_perf_mode = MATERIA_FULL;
        if (!strcmp(line, "mode=off")) materia_perf_mode = MATERIA_OFF;
        if (!strcmp(line, "mode=static")) materia_perf_mode = MATERIA_STATIC;
        if (!strcmp(line, "animation=0")) materia_perf_animation = false;
        if (!strncmp(line, "hz=", 3)) {
            int hz = atoi(line + 3);
            if (hz >= 1 && hz <= 25)
                materia_perf_hz = hz;
        }
        if (!strcmp(line, "record=1"))
            metrics.active = true;
        line = next;
    }
    if (metrics.active) {
        metrics.wall_start = metrics.last_sample = perf_us();
        metrics.cpu_start = yp3_thread_time_us(thread_self());
        metrics.idle_start = yp3_idle_us;
        metrics.decoder_start = yp3_thread_time_us(decoder_id);
        metrics.pcm_min = UINT32_MAX;
        metrics.heap_min = core_available();
    }
}

void materia_perf_sample(bool playing, unsigned int fill, unsigned int capacity)
{
    if (!metrics.active)
        return;
    uint32_t now = perf_us();
    if (metrics.playing)
        metrics.play_us += now - metrics.last_sample;
    metrics.last_sample = now;
    metrics.playing = playing;
    if (playing && capacity) {
        if (fill < metrics.pcm_min)
            metrics.pcm_min = fill;
        if (fill > metrics.pcm_max)
            metrics.pcm_max = fill;
        metrics.pcm_capacity = capacity;
    }
    static long next_sample;
    if (TIME_AFTER(current_tick, next_sample)) {
        next_sample = current_tick + HZ;
        size_t available = core_available();
        if (available < metrics.heap_min)
            metrics.heap_min = available;
        struct thread_debug_info info;
        thread_get_debug_info(thread_self(), &info);
        if (info.stack_usage > metrics.stack_peak)
            metrics.stack_peak = info.stack_usage;
    }
}

void materia_perf_composed(uint32_t draw, bool full)
{
    account(&metrics.draw, draw);
    if (full)
        ++metrics.full;
}

void materia_perf_lcd(uint32_t start, unsigned int rows)
{
    if (!start)
        return;
    account(&metrics.transfer, perf_us() - (start & ~1u));
    uint32_t bytes = rows * YP3_LCD_WIDTH * sizeof(uint16_t);
    metrics.bytes += bytes;
    ++metrics.bands;
    if (metrics.playing) {
        metrics.play_bytes += bytes;
        ++metrics.playing_bands;
    }
}

void materia_perf_deferred(void)
{
    if (metrics.active)
        ++metrics.deferred;
}

void materia_perf_save(void)
{
    if (!metrics.active)
        return;
    uint32_t overall = perf_us() - metrics.wall_start;
    uint32_t ui = yp3_thread_time_us(thread_self()) - metrics.cpu_start;
    uint32_t decoder = yp3_thread_time_us(decoder_id) - metrics.decoder_start;
    uint32_t idle = yp3_idle_us - metrics.idle_start;
    int fd = open("/.rockbox/materia-perf.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    static const char *const names[] = {
        "dsp_pcm", "codec_buffer_access", "catalog_read", "core_alloc",
        "gradient", "window", "text_shadow", "sprite"
    };
    fdprintf(fd, "mode=%d hz=%d animation=%d\nwall_us=%lu playing_us=%llu\n",
             (int)materia_perf_mode, materia_perf_hz, materia_perf_animation,
             (unsigned long)overall, (unsigned long long)metrics.play_us);
    fdprintf(fd, "ui_scheduled_us=%lu codec_scheduled_us=%lu wfi_us=%lu\n",
             (unsigned long)ui, (unsigned long)decoder, (unsigned long)idle);
    fdprintf(fd, "bands=%lu full=%lu pixel_bytes=%llu playing_bands=%lu playing_bytes=%llu deferred=%lu\n",
             (unsigned long)metrics.bands, (unsigned long)metrics.full,
             (unsigned long long)metrics.bytes, (unsigned long)metrics.playing_bands,
             (unsigned long long)metrics.play_bytes, (unsigned long)metrics.deferred);
    fdprintf(fd, "pcm_min_committed_bytes=%ld pcm_max_committed_bytes=%lu pcm_capacity_last=%lu suspected_underruns=%lu empty_at_track_end=%lu\n",
             metrics.pcm_min == UINT32_MAX ? -1L : (long)metrics.pcm_min,
             (unsigned long)metrics.pcm_max, (unsigned long)metrics.pcm_capacity,
             (unsigned long)metrics.starved, (unsigned long)metrics.ended);
    fdprintf(fd, "heap_free_min=%lu main_stack_peak_pct=%u\n",
             (unsigned long)metrics.heap_min, metrics.stack_peak);
    fdprintf(fd, "draw_us=%llu draw_peak_us=%lu lcd_us=%llu lcd_peak_us=%lu\n",
             (unsigned long long)metrics.draw.us, (unsigned long)metrics.draw.peak,
             (unsigned long long)metrics.transfer.us, (unsigned long)metrics.transfer.peak);
    for (unsigned i = 0; i < MATERIA_METRIC_COUNT; ++i)
        fdprintf(fd, "%s count=%lu total_us=%llu peak_us=%lu\n", names[i],
                 (unsigned long)metrics.stage[i].count,
                 (unsigned long long)metrics.stage[i].us,
                 (unsigned long)metrics.stage[i].peak);
    close(fd);
}
#endif
