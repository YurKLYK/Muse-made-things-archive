#include "../include/yp3ff7.h"

#ifndef MATERIA_DEVICE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _MSC_VER
#ifndef S_ISREG
#define S_ISREG(m) (((m) & _S_IFMT) == _S_IFREG)
#endif
#ifndef S_ISDIR
#define S_ISDIR(m) (((m) & _S_IFMT) == _S_IFDIR)
#endif
#endif

#ifdef _WIN32
#include <io.h>
#else
#include <dirent.h>
#endif

static void copy_text(char *dst, size_t dst_size, const char *src)
{
    size_t i;
    if (!dst_size)
        return;
    if (!src)
        src = "";
    for (i = 0; i + 1 < dst_size && src[i]; i++)
        dst[i] = src[i];
    dst[i] = '\0';
}

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    const char *back = strrchr(path, '\\');
    const char *p = path;
    if (slash && slash + 1 > p) p = slash + 1;
    if (back && back + 1 > p) p = back + 1;
    return p;
}

static bool has_audio_extension(const char *path)
{
    static const char *exts[] = {
        ".mp3", ".wav", ".flac", ".ogg", ".oga", ".opus",
        ".m4a", ".aac", ".wma", ".aiff", ".aif", NULL
    };
    const char *dot = strrchr(path, '.');
    int i;
    if (!dot)
        return false;
    for (i = 0; exts[i]; i++) {
        const char *a = dot;
        const char *b = exts[i];
        bool same = true;
        while (*a && *b) {
            if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
                same = false;
                break;
            }
            a++;
            b++;
        }
        if (same && *a == *b)
            return true;
    }
    return false;
}

static uint32_t read_u32le(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t read_u32be(const unsigned char *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void append_utf8(char *dst, size_t dst_size, size_t *used, uint32_t cp)
{
    char tmp[4];
    int n = 0, i;
    if (cp < 0x80) {
        tmp[n++] = (char)cp;
    } else if (cp < 0x800) {
        tmp[n++] = (char)(0xc0 | (cp >> 6));
        tmp[n++] = (char)(0x80 | (cp & 0x3f));
    } else if (cp < 0x10000) {
        tmp[n++] = (char)(0xe0 | (cp >> 12));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        tmp[n++] = (char)(0x80 | (cp & 0x3f));
    } else {
        tmp[n++] = (char)(0xf0 | (cp >> 18));
        tmp[n++] = (char)(0x80 | ((cp >> 12) & 0x3f));
        tmp[n++] = (char)(0x80 | ((cp >> 6) & 0x3f));
        tmp[n++] = (char)(0x80 | (cp & 0x3f));
    }
    for (i = 0; i < n && *used + 1 < dst_size; i++)
        dst[(*used)++] = tmp[i];
    if (dst_size)
        dst[*used] = '\0';
}

static void decode_id3_text(char *dst, size_t dst_size,
                            const unsigned char *data, size_t len)
{
    size_t used = 0, i;
    if (!dst_size)
        return;
    dst[0] = '\0';
    if (len == 0)
        return;
    if (data[0] == 3 || data[0] == 0) {
        /* UTF-8, or Latin-1 treated as ASCII for this prototype. */
        for (i = 1; i < len && data[i] && used + 1 < dst_size; i++)
            dst[used++] = (char)data[i];
        dst[used] = '\0';
    } else if (data[0] == 1 || data[0] == 2) {
        bool little = data[0] == 1;
        i = 1;
        if (len >= 3 && data[1] == 0xff && data[2] == 0xfe) {
            little = true;
            i = 3;
        } else if (len >= 3 && data[1] == 0xfe && data[2] == 0xff) {
            little = false;
            i = 3;
        }
        for (; i + 1 < len; i += 2) {
            uint32_t cp = little ? (uint32_t)(data[i] | (data[i + 1] << 8))
                                 : (uint32_t)((data[i] << 8) | data[i + 1]);
            if (cp == 0)
                break;
            append_utf8(dst, dst_size, &used, cp);
        }
    }
}

static int parse_mp3_metadata(Yp3Track *track, FILE *f, long file_size)
{
    unsigned char header[10];
    long pos;
    int version, tag_size;
    if (fseek(f, 0, SEEK_SET) != 0 || fread(header, 1, 10, f) != 10)
        return -1;
    if (memcmp(header, "ID3", 3) != 0)
        return -1;
    version = header[3];
    tag_size = ((header[6] & 0x7f) << 21) | ((header[7] & 0x7f) << 14) |
               ((header[8] & 0x7f) << 7) | (header[9] & 0x7f);
    pos = 10;
    while (pos + 10 <= 10L + tag_size && pos + 10 <= file_size) {
        unsigned char fh[10];
        uint32_t frame_size;
        if (fseek(f, pos, SEEK_SET) != 0 || fread(fh, 1, 10, f) != 10)
            break;
        if (fh[0] == 0)
            break;
        if (version >= 4) {
            frame_size = ((fh[4] & 0x7f) << 21) | ((fh[5] & 0x7f) << 14) |
                         ((fh[6] & 0x7f) << 7) | (fh[7] & 0x7f);
        } else {
            frame_size = read_u32be(fh + 4);
        }
        if (frame_size == 0 || frame_size > 1024 * 1024)
            break;
        if (memcmp(fh, "TIT2", 4) == 0 || memcmp(fh, "TPE1", 4) == 0 ||
            memcmp(fh, "TALB", 4) == 0) {
            unsigned char *buf = (unsigned char *)malloc(frame_size);
            if (buf && fread(buf, 1, frame_size, f) == frame_size) {
                if (memcmp(fh, "TIT2", 4) == 0)
                    decode_id3_text(track->title, sizeof(track->title), buf, frame_size);
                else if (memcmp(fh, "TPE1", 4) == 0)
                    decode_id3_text(track->artist, sizeof(track->artist), buf, frame_size);
                else
                    decode_id3_text(track->album, sizeof(track->album), buf, frame_size);
            }
            free(buf);
        }
        pos += 10 + (long)frame_size;
    }
    return 0;
}

static int estimate_mp3_duration_ms(FILE *f, long file_size)
{
    static const int bitrates_v1_l3[] = {
        0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0
    };
    unsigned char buf[8192];
    size_t got, i;
    if (fseek(f, 0, SEEK_SET) != 0)
        return 0;
    got = fread(buf, 1, sizeof(buf), f);
    for (i = 0; i + 4 < got; i++) {
        if (buf[i] == 0xff && (buf[i + 1] & 0xe0) == 0xe0) {
            int bitrate_index = (buf[i + 2] >> 4) & 15;
            int kbps = bitrates_v1_l3[bitrate_index];
            if (kbps > 0)
                return (int)((file_size * 8LL) / kbps);
        }
    }
    return 0;
}

int yp3_parse_wav_duration_ms(const char *path)
{
    FILE *f = fopen(path, "rb");
    unsigned char header[12];
    uint32_t byte_rate = 0;
    int duration = 0;
    if (!f)
        return 0;
    if (fread(header, 1, 12, f) == 12 && memcmp(header, "RIFF", 4) == 0 &&
        memcmp(header + 8, "WAVE", 4) == 0) {
        for (;;) {
            unsigned char chunk[8];
            uint32_t size;
            long data_pos;
            if (fread(chunk, 1, 8, f) != 8)
                break;
            size = read_u32le(chunk + 4);
            data_pos = ftell(f);
            if (memcmp(chunk, "fmt ", 4) == 0 && size >= 12) {
                unsigned char fmt[16];
                size_t want = size < sizeof(fmt) ? size : sizeof(fmt);
                if (fread(fmt, 1, want, f) == want)
                    byte_rate = read_u32le(fmt + 8);
            } else if (memcmp(chunk, "data", 4) == 0) {
                if (byte_rate > 0)
                    duration = (int)((uint64_t)size * 1000u / byte_rate);
                break;
            }
            if (fseek(f, data_pos + (long)size + (size & 1), SEEK_SET) != 0)
                break;
        }
    }
    fclose(f);
    return duration;
}

static void parse_wav_info(Yp3Track *track, FILE *f)
{
    unsigned char header[12];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(header, 1, 12, f) != 12)
        return;
    if (memcmp(header, "RIFF", 4) != 0 || memcmp(header + 8, "WAVE", 4) != 0)
        return;
    for (;;) {
        unsigned char chunk[8];
        uint32_t size;
        long data_pos;
        if (fread(chunk, 1, 8, f) != 8)
            break;
        size = read_u32le(chunk + 4);
        data_pos = ftell(f);
        if (memcmp(chunk, "LIST", 4) == 0 && size >= 4) {
            char kind[5] = {0};
            uint32_t remaining;
            if (fread(kind, 1, 4, f) != 4)
                break;
            remaining = size - 4;
            if (memcmp(kind, "INFO", 4) == 0) {
                while (remaining >= 8) {
                    unsigned char sub[8];
                    uint32_t sub_size;
                    long sub_pos;
                    if (fread(sub, 1, 8, f) != 8)
                        break;
                    sub_size = read_u32le(sub + 4);
                    sub_pos = ftell(f);
                    if (sub_size > 0 && sub_size < 512) {
                        char *buf = (char *)malloc(sub_size + 1);
                        if (buf && fread(buf, 1, sub_size, f) == sub_size) {
                            buf[sub_size] = '\0';
                            if (memcmp(sub, "INAM", 4) == 0)
                                copy_text(track->title, sizeof(track->title), buf);
                            else if (memcmp(sub, "IART", 4) == 0)
                                copy_text(track->artist, sizeof(track->artist), buf);
                            else if (memcmp(sub, "IPRD", 4) == 0)
                                copy_text(track->album, sizeof(track->album), buf);
                        }
                        free(buf);
                    }
                    if (fseek(f, sub_pos + (long)sub_size + (sub_size & 1), SEEK_SET) != 0)
                        break;
                    if (remaining < 8 + sub_size + (sub_size & 1))
                        break;
                    remaining -= 8 + sub_size + (sub_size & 1);
                }
            }
        }
        if (fseek(f, data_pos + (long)size + (size & 1), SEEK_SET) != 0)
            break;
    }
}

static void read_loop_sidecar(Yp3Track *track)
{
    char sidecar[400];
    char line[128];
    FILE *f;
    track->loop_start_ms = -1;
    track->loop_end_ms = -1;
    if (snprintf(sidecar, sizeof(sidecar), "%s.bgmore", track->path) >=
        (int)sizeof(sidecar))
        return;
    f = fopen(sidecar, "r");
    if (!f)
        return;
    while (fgets(line, sizeof(line), f)) {
        int value;
        if (sscanf(line, "loop_start_ms=%d", &value) == 1)
            track->loop_start_ms = value;
        else if (sscanf(line, "loop_end_ms=%d", &value) == 1)
            track->loop_end_ms = value;
    }
    fclose(f);
    if (track->loop_start_ms < 0 || track->loop_end_ms <= track->loop_start_ms ||
        (track->duration_ms > 0 && track->loop_end_ms > track->duration_ms)) {
        track->loop_start_ms = -1;
        track->loop_end_ms = -1;
    }
}

int yp3_read_metadata(Yp3Track *track)
{
    FILE *f;
    long file_size = 0;
    const char *name;
    char title[96];
    const char *dot;
    size_t len;
    if (!track || !track->path[0])
        return -1;
    name = base_name(track->path);
    copy_text(title, sizeof(title), name);
    dot = strrchr(title, '.');
    if (dot && dot != title)
        title[dot - title] = '\0';
    /* Strip a leading track number such as "01_" for display. */
    len = strlen(title);
    if (len > 3 && isdigit((unsigned char)title[0]) &&
        isdigit((unsigned char)title[1]) && title[2] == '_')
        memmove(title, title + 3, len - 2);
    copy_text(track->title, sizeof(track->title), title);
    copy_text(track->artist, sizeof(track->artist), "UNKNOWN ARTIST");
    copy_text(track->album, sizeof(track->album), "UNKNOWN ALBUM");
    track->duration_ms = 0;

    f = fopen(track->path, "rb");
    if (!f)
        return -1;
    if (fseek(f, 0, SEEK_END) == 0)
        file_size = ftell(f);
    if (strstr(track->path, ".wav") || strstr(track->path, ".WAV")) {
        parse_wav_info(track, f);
        fclose(f);
        track->duration_ms = yp3_parse_wav_duration_ms(track->path);
    } else if (strstr(track->path, ".mp3") || strstr(track->path, ".MP3")) {
        parse_mp3_metadata(track, f, file_size);
        track->duration_ms = estimate_mp3_duration_ms(f, file_size);
        fclose(f);
    } else {
        fclose(f);
    }
    read_loop_sidecar(track);
    return 0;
}

#endif /* host metadata readers */

#include <string.h>

void yp3_player_init(Yp3Player *player)
{
    memset(player, 0, sizeof(*player));
    player->current = -1;
    player->volume = 72;
    player->battery = 82;
    player->repeat = YP3_REPEAT_ALL;
    player->rng_state = 0x6801u;
}

#ifndef MATERIA_DEVICE
static int cmp_track_path(const void *a, const void *b)
{
    return strcmp(((const Yp3Track *)a)->path, ((const Yp3Track *)b)->path);
}

static int add_track(Yp3Player *player, const char *path)
{
    Yp3Track *track;
    if (player->track_count >= YP3_MAX_TRACKS)
        return 0;
    track = &player->tracks[player->track_count];
    memset(track, 0, sizeof(*track));
    copy_text(track->path, sizeof(track->path), path);
    yp3_read_metadata(track);
    player->track_count++;
    if (player->current < 0)
        player->current = 0;
    return 1;
}

static int scan_recursive(Yp3Player *player, const char *directory, int depth)
{
    int added = 0;
    if (depth > 4 || player->track_count >= YP3_MAX_TRACKS)
        return 0;
#ifdef _WIN32
    {
        char pattern[512];
        struct _finddata_t entry;
        intptr_t handle;
        snprintf(pattern, sizeof(pattern), "%s\\*", directory);
        handle = _findfirst(pattern, &entry);
        if (handle == -1)
            return 0;
        do {
            char path[512];
            if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0)
                continue;
            snprintf(path, sizeof(path), "%s\\%s", directory, entry.name);
            if (entry.attrib & _A_SUBDIR)
                added += scan_recursive(player, path, depth + 1);
            else if (has_audio_extension(path))
                added += add_track(player, path);
        } while (_findnext(handle, &entry) == 0);
        _findclose(handle);
    }
#else
    {
        DIR *dir = opendir(directory);
        struct dirent *entry;
        if (!dir)
            return 0;
        while ((entry = readdir(dir)) != NULL) {
            char path[512];
            struct stat st;
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0)
                continue;
            snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name);
            if (stat(path, &st) != 0)
                continue;
            if (S_ISDIR(st.st_mode))
                added += scan_recursive(player, path, depth + 1);
            else if (S_ISREG(st.st_mode) && has_audio_extension(path))
                added += add_track(player, path);
            if (player->track_count >= YP3_MAX_TRACKS)
                break;
        }
        closedir(dir);
    }
#endif
    return added;
}

int yp3_player_scan_directory(Yp3Player *player, const char *directory)
{
    struct stat st;
    int before = player->track_count;
    if (!directory || stat(directory, &st) != 0)
        return -1;
    if (S_ISREG(st.st_mode)) {
        if (has_audio_extension(directory))
            add_track(player, directory);
    } else {
        scan_recursive(player, directory, 0);
    }
    if (player->track_count > before + 1) {
        qsort(player->tracks + before,
              (size_t)(player->track_count - before),
              sizeof(Yp3Track), cmp_track_path);
    }
    if (player->current < 0 && player->track_count > 0)
        player->current = 0;
    return player->track_count - before;
}

int yp3_player_add_demo_tracks(Yp3Player *player)
{
    static const struct {
        const char *path;
        const char *title;
        const char *artist;
        const char *album;
        int duration_ms;
    } demo[] = {
        {"assets/demo/01_hoshikuzu.wav", "ほしくずのうた", "MUSE ORCHESTRA", "NIGHT FIELD", 12000},
        {"assets/demo/02_yozora.wav", "夜空の旋律", "MUSE ORCHESTRA", "NIGHT FIELD", 12000},
        {"assets/demo/03_tsukiakari.wav", "月明かりの旅", "PIXEL STRINGS", "NIGHT FIELD", 12000},
        {"assets/demo/04_aoitori.wav", "青い鳥", "PIXEL STRINGS", "SKY WINDOW", 12000},
        {"assets/demo/05_sakura.wav", "桜の夢", "MUSE ORCHESTRA", "SKY WINDOW", 12000},
    };
    size_t i;
    int added = 0;
    for (i = 0; i < sizeof(demo) / sizeof(demo[0]); i++) {
        Yp3Track *track;
        if (player->track_count >= YP3_MAX_TRACKS)
            break;
        track = &player->tracks[player->track_count++];
        memset(track, 0, sizeof(*track));
        copy_text(track->path, sizeof(track->path), demo[i].path);
        copy_text(track->title, sizeof(track->title), demo[i].title);
        copy_text(track->artist, sizeof(track->artist), demo[i].artist);
        copy_text(track->album, sizeof(track->album), demo[i].album);
        track->duration_ms = yp3_parse_wav_duration_ms(track->path);
        if (track->duration_ms <= 0)
            track->duration_ms = demo[i].duration_ms;
        track->loop_start_ms = -1;
        track->loop_end_ms = -1;
        added++;
    }
    if (player->current < 0 && player->track_count > 0)
        player->current = 0;
    return added;
}

const Yp3Track *yp3_player_track(const Yp3Player *player, int index)
{
    if (index < 0 || index >= player->track_count)
        return NULL;
    return &player->tracks[index];
}

bool yp3_player_is_favorite(const Yp3Player *player, int index)
{
    return player->tracks[index].favorite;
}

void yp3_player_set_favorite(Yp3Player *player, int index, bool favorite)
{
    player->tracks[index].favorite = favorite;
}

size_t yp3_player_catalog_bytes(const Yp3Player *player)
{
    return sizeof(player->tracks);
}

int yp3_player_track_duration(const Yp3Player *player, int index)
{
    return player->tracks[index].duration_ms;
}
#endif /* host catalogue */

const Yp3Track *yp3_player_current_track(const Yp3Player *player)
{
    return yp3_player_track(player, player->current);
}

void yp3_player_play_index(Yp3Player *player, int index)
{
    if (index < 0 || index >= player->track_count)
        return;
    player->current = index;
    player->position_ms = 0;
    player->playing = true;
}

void yp3_player_toggle(Yp3Player *player)
{
    if (player->track_count == 0)
        return;
    if (player->current < 0)
        player->current = 0;
    player->playing = !player->playing;
}

static uint32_t next_rng(Yp3Player *player)
{
    uint32_t x = player->rng_state ? player->rng_state : 0x6801u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    player->rng_state = x;
    return x;
}

void yp3_player_next(Yp3Player *player, bool automatic)
{
    if (player->track_count == 0)
        return;
    if (automatic && (player->repeat == YP3_REPEAT_ONE ||
                      player->repeat == YP3_REPEAT_BGMORE)) {
        player->position_ms = 0;
        player->playing = true;
        return;
    }
    if (player->shuffle && player->track_count > 1) {
        int next = player->current;
        while (next == player->current)
            next = (int)(next_rng(player) % (uint32_t)player->track_count);
        player->current = next;
    } else {
        player->current++;
        if (player->current >= player->track_count) {
            if (automatic && player->repeat == YP3_REPEAT_OFF) {
                player->current = player->track_count - 1;
                player->playing = false;
            } else {
                player->current = 0;
            }
        }
    }
    player->position_ms = 0;
}

void yp3_player_previous(Yp3Player *player)
{
    if (player->track_count == 0)
        return;
    if (player->position_ms > 3000) {
        player->position_ms = 0;
        return;
    }
    player->current--;
    if (player->current < 0)
        player->current = player->track_count - 1;
    player->position_ms = 0;
}

void yp3_player_seek(Yp3Player *player, int delta_ms)
{
    const Yp3Track *track = yp3_player_current_track(player);
    player->position_ms += delta_ms;
    if (player->position_ms < 0)
        player->position_ms = 0;
    if (track && track->duration_ms > 0 && player->position_ms > track->duration_ms)
        player->position_ms = track->duration_ms;
}

void yp3_player_set_volume(Yp3Player *player, int volume)
{
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    player->volume = volume;
}

void yp3_player_tick(Yp3Player *player, int elapsed_ms)
{
    const Yp3Track *track;
    if (player->external_playback_clock || !player->playing || elapsed_ms <= 0)
        return;
    player->position_ms += elapsed_ms;
    track = yp3_player_current_track(player);
    if (track && player->repeat == YP3_REPEAT_BGMORE &&
        track->loop_start_ms >= 0 && track->loop_end_ms > track->loop_start_ms &&
        player->position_ms >= track->loop_end_ms) {
        int loop_length = track->loop_end_ms - track->loop_start_ms;
        player->position_ms = track->loop_start_ms +
            (player->position_ms - track->loop_end_ms) % loop_length;
        return;
    }
    if (track && track->duration_ms > 0 && player->position_ms >= track->duration_ms) {
        int overflow = player->position_ms - track->duration_ms;
        yp3_player_next(player, true);
        if (player->playing)
            player->position_ms = overflow;
    }
}

int yp3_player_playlist_permille(const Yp3Player *player)
{
    int64_t total = 0;
    int64_t done = 0;
    int i;
    if (player->track_count == 0)
        return 0;
    for (i = 0; i < player->track_count; i++) {
        int duration = yp3_player_track_duration(player, i);
        if (duration <= 0)
            duration = 180000;
        total += duration;
        if (i < player->current)
            done += duration;
    }
    done += player->position_ms;
    if (total <= 0)
        return 0;
    if (done > total)
        done = total;
    return (int)(done * 1000 / total);
}
