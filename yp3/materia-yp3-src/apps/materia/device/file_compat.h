/* File primitives for the shared settings parser on the native filesystem. */
#ifndef MATERIA_FILE_COMPAT_H
#define MATERIA_FILE_COMPAT_H
#include <stddef.h>
#include <stdio.h>

typedef struct MateriaFile FILE;
FILE *fopen(const char *path, const char *mode);
int fclose(FILE *file);
char *fgets(char *buffer, int capacity, FILE *file);
int fprintf(FILE *file, const char *format, ...);
#endif
