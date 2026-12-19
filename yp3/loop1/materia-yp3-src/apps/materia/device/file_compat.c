#include "file_compat.h"
#include "file.h"
#include <stdarg.h>
#include <stdbool.h>
#include <string.h>

struct MateriaFile {
    int fd;
    unsigned next, length;
    bool used, failed;
    char buffer[512];
};

static FILE config_file;

FILE *fopen(const char *path, const char *mode)
{
    FILE *file = &config_file;
    if (file->used)
        return NULL;
    int flags = mode[0] == 'w' ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY;
    int fd = open(path, flags, 0666);
    if (fd < 0)
        return NULL;
    file->fd = fd;
    file->next = file->length = 0;
    file->failed = false;
    file->used = true;
    return file;
}

int fclose(FILE *file)
{
    bool failed = file->failed;
    file->used = false;
    return close(file->fd) < 0 || failed ? -1 : 0;
}

char *fgets(char *buffer, int capacity, FILE *file)
{
    int written = 0;
    while (written < capacity - 1) {
        if (file->next == file->length) {
            int bytes = read(file->fd, file->buffer, sizeof(file->buffer));
            if (bytes <= 0) {
                file->failed = bytes < 0;
                break;
            }
            file->next = 0;
            file->length = (unsigned)bytes;
        }
        char next = file->buffer[file->next++];
        buffer[written++] = next;
        if (next == '\n')
            break;
    }
    buffer[written] = '\0';
    return written ? buffer : NULL;
}

int fprintf(FILE *file, const char *format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    int length = vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    if (length < 0 || (size_t)length >= sizeof(line) ||
        write(file->fd, line, length) != length) {
        file->failed = true;
        return -1;
    }
    return length;
}
