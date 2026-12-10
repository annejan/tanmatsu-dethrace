// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// ESP-IDF has no working directory. dethrace builds its paths from
// getcwd() (PDBuildAppPath, allsys.c) after the harness chdir()s into the
// game folder, and it also opens relative paths: "DATA/...",
// "MUSIC/Track02.ogg", "DIAGNOST.TXT". These wrappers (-Wl,--wrap=...)
// keep the folder that chdir() names and put it in front of each relative
// path. Absolute paths pass unchanged. A backslash becomes a slash.
//
// The FAT file system on the card ignores the case of names, so the game's
// upper-case names find the files however they are written.

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dr_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_profiler.h"

#define PATH_SIZE 512

static char cwd[PATH_SIZE] = DR_GAME_DIR;

FILE* __real_fopen(const char* path, const char* mode);
int   __real_access(const char* path, int mode);
int   __real_stat(const char* path, struct stat* st);
DIR*  __real_opendir(const char* path);
int   __real_remove(const char* path);
int   __real_rename(const char* from, const char* to);
int   __real_mkdir(const char* path, mode_t mode);

// The path as the card knows it, in out. Returns out.
static const char* full_path(const char* path, char* out) {
    if (path == NULL) {
        return NULL;
    }
    size_t n = 0;
    if (path[0] != '/' && path[0] != '\\') {
        // "./name" is "name".
        while (path[0] == '.' && (path[1] == '/' || path[1] == '\\')) {
            path += 2;
        }
        n = strlcpy(out, cwd, PATH_SIZE);
        if (n >= PATH_SIZE - 1) {
            return path;
        }
        if (path[0] == '\0' || (path[0] == '.' && path[1] == '\0')) {
            return out;
        }
        if (n > 0 && out[n - 1] != '/') {
            out[n++] = '/';
        }
    }
    for (; *path != '\0' && n < PATH_SIZE - 1; path++) {
        out[n++] = *path == '\\' ? '/' : *path;
    }
    out[n] = '\0';
    // FAT does not take a trailing slash on a folder name.
    while (n > 1 && out[n - 1] == '/') {
        out[--n] = '\0';
    }
    return out;
}

// tpk_profiler_io: a profile sample that waits on the SD card says in which
// call.
FILE* __wrap_fopen(const char* path, const char* mode) {
    char buf[PATH_SIZE];
    tpk_profiler_io = TPK_PROFILER_IO_OPEN;
    // Loading a race opens files for 40 s without an event poll: each open
    // is progress for the stall detector (build 4 restarted at 30 s).
    tpk_crashlog_progress();
    FILE* f         = __real_fopen(full_path(path, buf), mode);
    tpk_profiler_io = TPK_PROFILER_IO_NONE;
    return f;
}

size_t __real_fread(void* ptr, size_t size, size_t count, FILE* f);

size_t __wrap_fread(void* ptr, size_t size, size_t count, FILE* f) {
    tpk_profiler_io = TPK_PROFILER_IO_READ;
    size_t n        = __real_fread(ptr, size, count, f);
    tpk_profiler_io = TPK_PROFILER_IO_NONE;
    return n;
}

int __wrap_access(const char* path, int mode) {
    char buf[PATH_SIZE];
    tpk_profiler_io = TPK_PROFILER_IO_OPEN;
    int r           = __real_access(full_path(path, buf), mode);
    tpk_profiler_io = TPK_PROFILER_IO_NONE;
    return r;
}

int __wrap_stat(const char* path, struct stat* st) {
    char buf[PATH_SIZE];
    return __real_stat(full_path(path, buf), st);
}

DIR* __wrap_opendir(const char* path) {
    char buf[PATH_SIZE];
    return __real_opendir(full_path(path, buf));
}

int __wrap_remove(const char* path) {
    char buf[PATH_SIZE];
    return __real_remove(full_path(path, buf));
}

int __wrap_rename(const char* from, const char* to) {
    char a[PATH_SIZE], b[PATH_SIZE];
    // rename() on FAT fails when the new name exists; the game renames a
    // fresh file over an old one (utility.c).
    const char* dest = full_path(to, b);
    __real_remove(dest);
    return __real_rename(full_path(from, a), dest);
}

int __wrap_mkdir(const char* path, mode_t mode) {
    char buf[PATH_SIZE];
    return __real_mkdir(full_path(path, buf), mode);
}

char* __wrap_getcwd(char* buf, size_t size) {
    if (buf == NULL || size <= strlen(cwd)) {
        errno = ERANGE;
        return NULL;
    }
    strcpy(buf, cwd);
    return buf;
}

int __wrap_chdir(const char* path) {
    char        buf[PATH_SIZE];
    const char* full = full_path(path, buf);
    struct stat st;
    if (__real_stat(full, &st) != 0 || !S_ISDIR(st.st_mode)) {
        errno = ENOENT;
        return -1;
    }
    strlcpy(cwd, full, sizeof(cwd));
    return 0;
}
