#include "perf.h"
#include "materia_device.h"
#include "dir.h"
#include "file.h"
#include "metadata.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "strlcpy.h"

#define CATALOG_PATH "/.rockbox/materia-catalog.tmp"
#define CACHE_SLOTS 8

static int catalog_fd = -1;
static uint16_t order[YP3_MAX_TRACKS];
static int duration[YP3_MAX_TRACKS];
static bool favorite[YP3_MAX_TRACKS];
static struct {
    int index;
    unsigned long used;
    Yp3Track track;
} cache[CACHE_SLOTS];
static unsigned long cache_clock;

static char scan_path[MAX_PATH];
static Yp3Track scan_track;

static void read_track(unsigned record, Yp3Track *track)
{
#ifdef MATERIA_PERF
    uint32_t timing = materia_perf_start();
#endif
    off_t start = record * sizeof(*track);
    if (lseek(catalog_fd, start, SEEK_SET) != start ||
        read(catalog_fd, track, sizeof(*track)) != sizeof(*track))
        memset(track, 0, sizeof(*track));
#ifdef MATERIA_PERF
    materia_perf_end(MATERIA_CATALOG, timing);
#endif
}

static void get_loop_sidecar(Yp3Track *track)
{
    char path[MAX_PATH + 8];
    char contents[257];
    snprintf(path, sizeof(path), "%s.bgmore", track->path);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return;
    int length = read(fd, contents, sizeof(contents) - 1);
    close(fd);
    if (length <= 0)
        return;
    contents[length] = '\0';
    for (char *line = contents; line && *line;) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        if (!strncmp(line, "loop_start_ms=", 14))
            track->loop_start_ms = atoi(line + 14);
        if (!strncmp(line, "loop_end_ms=", 12))
            track->loop_end_ms = atoi(line + 12);
        line = next;
    }
    if (track->loop_end_ms <= track->loop_start_ms ||
        (track->duration_ms > 0 && track->loop_end_ms > track->duration_ms)) {
        track->loop_start_ms = -1;
        track->loop_end_ms = -1;
    }
}

static bool read_metadata(Yp3Track *track)
{
    struct mp3entry info;
    const char *basename = strrchr(scan_path, '/') + 1;
    memset(track, 0, sizeof(*track));
    if (!probe_file_format(scan_path))
        return false;
    int fd = open(scan_path, O_RDONLY);
    if (fd < 0)
        return false;
    bool valid = get_metadata(&info, fd, scan_path);
    close(fd);
    if (!valid)
        return false;
    strlcpy(track->path, scan_path, sizeof(track->path));
    strlcpy(track->title, info.title ? info.title : basename, sizeof(track->title));
    if (info.artist)
        strlcpy(track->artist, info.artist, sizeof(track->artist));
    if (info.album)
        strlcpy(track->album, info.album, sizeof(track->album));
    track->duration_ms = info.length;
    track->loop_start_ms = track->loop_end_ms = -1;
    get_loop_sidecar(track);
    return true;
}

static void scan_directory(Yp3Player *player, unsigned length, unsigned depth)
{
    DIR *dir = opendir(scan_path);
    if (!dir)
        return;
    struct dirent *entry;
    while (player->track_count < YP3_MAX_TRACKS && (entry = readdir(dir))) {
        if (entry->d_name[0] == '.')
            continue;
        const struct dirinfo info = dir_get_info(dir, entry);
        int available = sizeof(scan_path) - length;
        int written = snprintf(scan_path + length, available, "/%s", entry->d_name);
        if (written < 0 || written >= available)
            continue;
        if (info.attribute & ATTR_DIRECTORY) {
            if (depth < 8)
                scan_directory(player, length + written, depth + 1);
            continue;
        }
        if (read_metadata(&scan_track) &&
            write(catalog_fd, &scan_track, sizeof(scan_track)) == sizeof(scan_track)) {
            int index = player->track_count++;
            order[index] = index;
            duration[index] = scan_track.duration_ms;
        }
    }
    scan_path[length] = '\0';
    closedir(dir);
}

/* The index is sorted without retaining 400 filename strings in SRAM. */
static int compare_order(const void *lhs, const void *rhs)
{
    Yp3Track left, right;
    read_track(*(const uint16_t *)lhs, &left);
    read_track(*(const uint16_t *)rhs, &right);
    return strcmp(left.path, right.path);
}

bool materia_catalog_open(Yp3Player *player)
{
    player->track_count = 0;
    player->current = -1;
    memset(favorite, 0, sizeof(favorite));
    for (int i = 0; i < CACHE_SLOTS; ++i)
        cache[i].index = -1;
    catalog_fd = open(CATALOG_PATH, O_RDWR | O_CREAT | O_TRUNC, 0666);
    if (catalog_fd < 0)
        return false;
    strlcpy(scan_path, "/", sizeof(scan_path));
    scan_directory(player, 0, 0);
    qsort(order, player->track_count, sizeof(order[0]), compare_order);
    player->current = player->track_count > 0 ? 0 : -1;
    return true;
}

void materia_catalog_close(void)
{
    if (catalog_fd >= 0) {
        close(catalog_fd);
        catalog_fd = -1;
    }
}

const Yp3Track *yp3_player_track(const Yp3Player *player, int index)
{
    if (index < 0 || index >= player->track_count)
        return NULL;
    int slot = 0;
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        if (cache[i].index == index) {
            cache[i].used = ++cache_clock;
            return &cache[i].track;
        }
        if (cache[i].index < 0 ||
            (cache[slot].index >= 0 && cache[i].used < cache[slot].used))
            slot = i;
    }
    read_track(order[index], &cache[slot].track);
    cache[slot].index = index;
    cache[slot].used = ++cache_clock;
    return &cache[slot].track;
}

bool yp3_player_is_favorite(const Yp3Player *player, int index)
{
    return index >= 0 && index < player->track_count && favorite[index];
}

void yp3_player_set_favorite(Yp3Player *player, int index, bool enabled)
{
    if (index >= 0 && index < player->track_count)
        favorite[index] = enabled;
}

size_t yp3_player_catalog_bytes(const Yp3Player *player)
{
    (void)player;
    return sizeof(order) + sizeof(duration) + sizeof(favorite) +
           sizeof(cache) + sizeof(scan_path) + sizeof(scan_track);
}

int yp3_player_track_duration(const Yp3Player *player, int index)
{
    return index >= 0 && index < player->track_count ? duration[order[index]] : 0;
}
