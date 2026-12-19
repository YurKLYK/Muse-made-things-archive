#ifndef MATERIA_PERF_H
#define MATERIA_PERF_H

#ifdef MATERIA_PERF
#include <stdbool.h>
#include <stdint.h>
enum MateriaMetric {
    MATERIA_DSP, MATERIA_FILE, MATERIA_CATALOG, MATERIA_ALLOC,
    MATERIA_GRADIENT, MATERIA_WINDOW, MATERIA_TEXT, MATERIA_SPRITE,
    MATERIA_METRIC_COUNT
};
enum MateriaPerfMode { MATERIA_DAMAGE, MATERIA_FULL, MATERIA_OFF, MATERIA_STATIC };
uint32_t materia_perf_start(void);
void materia_perf_end(enum MateriaMetric metric, uint32_t start);
void materia_perf_decoder(unsigned int thread_id);
void materia_perf_starved(bool track_end);
void materia_perf_read_config(void);
void materia_perf_sample(bool playing, unsigned int fill, unsigned int capacity);
void materia_perf_composed(uint32_t draw, bool full);
void materia_perf_lcd(uint32_t start, unsigned int rows);
void materia_perf_deferred(void);
void materia_perf_save(void);
extern enum MateriaPerfMode materia_perf_mode;
extern int materia_perf_hz;
extern bool materia_perf_animation;
#endif
#endif
