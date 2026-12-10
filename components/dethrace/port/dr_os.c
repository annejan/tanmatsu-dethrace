// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-3.0-or-later
//
// dethrace's OS layer (src/harness/include/harness/os.h) on the Tanmatsu,
// in the place of src/harness/os/linux.c. Also the BRender pieces that the
// software-only build leaves without a definition.

#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "dr_tanmatsu.h"
#include "harness/os.h"

static char name_buf[512];
static DIR* directory_iterator;

void OS_InstallSignalHandler(char* program_name) {
    (void)program_name;
}

void OS_RemoveSignalHandler(void) {}

char* OS_GetNextFileInDirectory(void) {
    struct dirent* entry;
    if (directory_iterator == NULL) {
        return NULL;
    }
    while ((entry = readdir(directory_iterator)) != NULL) {
        if (entry->d_type == DT_REG) {
            return entry->d_name;
        }
    }
    closedir(directory_iterator);
    directory_iterator = NULL;
    return NULL;
}

char* OS_GetFirstFileInDirectory(char* path) {
    if (directory_iterator != NULL) {
        closedir(directory_iterator);
    }
    directory_iterator = opendir(path);  // wrapped: relative paths work
    if (directory_iterator == NULL) {
        return NULL;
    }
    return OS_GetNextFileInDirectory();
}

// FAT ignores the case of names: no search needed.
FILE* OS_fopen(const char* pathname, const char* mode) {
    return fopen(pathname, mode);
}

size_t OS_ConsoleReadPassword(char* buffer, size_t len) {
    if (len > 0) {
        buffer[0] = '\0';
    }
    return 0;
}

char* OS_Dirname(const char* path) {
    strlcpy(name_buf, path, sizeof(name_buf));
    char* slash = strrchr(name_buf, '/');
    if (slash == NULL) {
        strcpy(name_buf, ".");
    } else if (slash == name_buf) {
        name_buf[1] = '\0';
    } else {
        *slash = '\0';
    }
    return name_buf;
}

char* OS_Basename(const char* path) {
    const char* slash = strrchr(path, '/');
    strlcpy(name_buf, slash ? slash + 1 : path, sizeof(name_buf));
    return name_buf;
}

char* OS_GetWorkingDirectory(char* argv0) {
    (void)argv0;
    strlcpy(name_buf, dr_game_dir(), sizeof(name_buf));
    return name_buf;
}

// dethrace.ini is read from here: /dethrace on the card.
int OS_GetPrefPath(char* dest, char* app) {
    (void)app;
    mkdir(DR_DATA_DIR, 0755);
    strcpy(dest, DR_DATA_DIR "/");
    return 0;
}

// No network play on the badge.
int OS_GetAdapterAddress(char* name, void* sockaddr_in) {
    (void)name;
    (void)sockaddr_in;
    return 0;
}

int OS_InitSockets(void) {
    return -1;
}

void OS_CleanupSockets(void) {}

int OS_GetLastSocketError(void) {
    return 0;
}

int OS_SetSocketNonBlocking(int socket) {
    (void)socket;
    return -1;
}

int OS_CloseSocket(int socket) {
    (void)socket;
    return 0;
}

// main.c registers the OpenGL renderer next to the software one. Without
// glrend in the build, the device list gets an entry that never starts.
struct br_device;
struct br_device* BrDrv1GLBegin(char* arguments) {
    (void)arguments;
    return NULL;
}

// BRender loads drivers from DLLs through these (core/host/himage.c has
// them for Windows and DOS only). Every driver here is linked in, so none
// is ever found.
void* HostImageLoad(char* name) {
    (void)name;
    return NULL;
}

void HostImageUnload(void* image) {
    (void)image;
}

void* HostImageLookupName(void* image, char* name, unsigned long hint) {
    (void)image;
    (void)name;
    (void)hint;
    return NULL;
}

void* HostImageLookupOrdinal(void* image, unsigned long ordinal) {
    (void)image;
    (void)ordinal;
    return NULL;
}

// Network play asks for the user's name (PDNetObtainSystemUserName).
int gethostname(char* name, size_t len) {
    if (len > 0) {
        strlcpy(name, "tanmatsu", len);
    }
    return 0;
}

// port/dr_x87.h: operations on a slot that holds a magic-number sum, done
// the slow way. Zero in a race (host test).
unsigned x87_slow_adds;

// BrTokenType() walks BRender's list of every token (several hundred, in
// PSRAM) for each look-up, and the renderer looks up the type of each
// token-value pair it is given: 2% of a race (tpk_profiler, build 8). A
// token's type never changes once it is made, so a small cache in front
// gives the same answers. Tokens that are not found are not cached: they
// may be made later.
uint32_t __real_BrTokenType(uint32_t t);

uint32_t __wrap_BrTokenType(uint32_t t) {
    static struct {
        uint32_t token;
        uint32_t type;
    } cache[256];
    const unsigned i = (t ^ (t >> 8)) & 255;
    if (cache[i].token == t && t != 0) {
        return cache[i].type;
    }
    const uint32_t type = __real_BrTokenType(t);
    if (type != 0) {
        cache[i].token = t;
        cache[i].type  = type;
    }
    return type;
}
