#include <kernel.h>
#include <sifrpc.h>
#include <loadfile.h>
#include <iopcontrol.h>
#include <sbv_patches.h>
#include <libpad.h>
#include <audsrv.h>
#include <gsKit.h>
#include <dmaKit.h>
#include <gsToolkit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <math.h>

extern unsigned char usbd_irx[];
extern unsigned int size_usbd_irx;
extern unsigned char usbhdfsd_irx[];
extern unsigned int size_usbhdfsd_irx;
extern unsigned char audsrv_irx[];
extern unsigned int size_audsrv_irx;

static char padBuf[256] __attribute__((aligned(64)));

#define MAX_ITEMS 128
typedef struct {
    char name[128];
    int isDir;
} FileEntry;

FileEntry items[MAX_ITEMS];
int itemCount = 0, scrollOffset = 0, playingIdx = -1;
int isPlaying = 0, karaokeMode = 0, screenMode = 0;

char rootDevice[16] = "mass0:/";
char currentPath[256] = "mass0:/";
char playingPath[256] = "";
char playingName[128] = "Ninguna pista seleccionada";
char statusText[128] = "Elige un dispositivo o carpeta";

FILE *wavFile = NULL;
long wavSize = 0, wavPos = 0;
short audioBuf[2048];
int vizLevel = 0;
float curX = 320.0f, curY = 240.0f, animTick = 0.0f;

int hitTest(float x, float y, float bx, float by, float bw, float bh) {
    return (x >= bx && x <= bx + bw && y >= by && y <= by + bh);
}

void drawPanel(GSGLOBAL *gs, float x, float y, float w, float h, u64 bg, u64 border) {
    gsKit_prim_sprite(gs, x - 2, y - 2, x + w + 2, y + h + 2, 1, border);
    gsKit_prim_sprite(gs, x, y, x + w, y + h, 2, bg);
}

int checkIsDir(const char *basePath, const char *name, unsigned char dtype) {
    if (dtype == DT_DIR) return 1;
    char testPath[512];
    snprintf(testPath, sizeof(testPath), "%s%s", basePath, name);
    DIR *sub = opendir(testPath);
    if (sub) { closedir(sub); return 1; }
    return 0;
}

void scanDir(const char *path) {
    itemCount = 0;
    scrollOffset = 0;
    DIR *d = opendir(path);
    if (!d) {
        snprintf(statusText, sizeof(statusText), "No se pudo abrir %s (verifica USB/MX4SIO)", path);
        return;
    }
    if (strlen(path) > strlen(rootDevice)) {
        strcpy(items[itemCount].name, "..");
        items[itemCount].isDir = 1;
        itemCount++;
    }
    struct dirent *dir;
    while ((dir = readdir(d)) != NULL && itemCount < MAX_ITEMS) {
        if (strcmp(dir->d_name, ".") == 0 || strcmp(dir->d_name, "..") == 0) continue;
        if (checkIsDir(path, dir->d_name, dir->d_type)) {
            strncpy(items[itemCount].name, dir->d_name, 127);
            items[itemCount].name[127] = 0;
            items[itemCount].isDir = 1;
            itemCount++;
        }
    }
    rewinddir(d);
    while ((dir = readdir(d)) != NULL && itemCount < MAX_ITEMS) {
        if (strcmp(dir->d_name, ".") == 0 || strcmp(dir->d_name, "..") == 0) continue;
        int len = strlen(dir->d_name);
        if (len > 4 && strcasecmp(dir->d_name + len - 4, ".wav") == 0) {
            strncpy(items[itemCount].name, dir->d_name, 127);
            items[itemCount].name[127] = 0;
            items[itemCount].isDir = 0;
            itemCount++;
        }
    }
    closedir(d);
    snprintf(statusText, sizeof(statusText), "Carpeta: %.52s (%d items)", path, itemCount);
}

void goUpDir() {
    size_t len = strlen(currentPath), rootLen = strlen(rootDevice);
    if (len <= rootLen) return;
    if (currentPath[len - 1] == '/') currentPath[len - 1] = 0;
    char *lastSlash = strrchr(currentPath, '/');
    if (lastSlash && (size_t)(lastSlash - currentPath + 1) >= rootLen) *(lastSlash + 1) = 0;
    else strcpy(currentPath, rootDevice);
    scanDir(currentPath);
}

void openWavByIndex(int idx) {
    if (idx < 0 || idx >= itemCount || items[idx].isDir) return;
    if (wavFile) { fclose(wavFile); wavFile = NULL; }
    char full[512];
    snprintf(full, sizeof(full), "%s%s", currentPath, items[idx].name);
    wavFile = fopen(full, "rb");
    if (wavFile) {
        fseek(wavFile, 0, SEEK_END);
        wavSize = ftell(wavFile);
        if (wavSize > 44) wavSize -= 44;
        fseek(wavFile, 44, SEEK_SET);
        wavPos = 0;
        struct audsrv_fmt_t fmt = {44100, 16, 2};
        audsrv_set_format(&fmt);
        audsrv_set_volume(MAX_VOLUME);
        playingIdx = idx;
        strcpy(playingPath, currentPath);
        strcpy(playingName, items[idx].name);
        isPlaying = 1;
        snprintf(statusText, sizeof(statusText), "Sonando: %.52s", playingName);
    }
}

void playNextWav(int dirStep) {
    if (itemCount == 0) return;
    int start = (playingIdx >= 0) ? playingIdx : 0;
    for (int step = 1; step <= itemCount; step++) {
        int cand = (start + dirStep * step + itemCount * 10) % itemCount;
        if (!items[cand].isDir) { openWavByIndex(cand); return; }
    }
}

void updateAudio() {
    if (!isPlaying || !wavFile) { if (vizLevel > 0) vizLevel -= 2; return; }
    if (audsrv_queued() < 8192) {
        size_t r = fread(audioBuf, 1, sizeof(audioBuf), wavFile);
        if (r > 0) {
            wavPos += r;
            int peak = 0, samples = r / 2;
            for (int i = 0; i + 1 < samples; i += 2) {
                int a = abs(audioBuf[i]);
                if (a > peak) peak = a;
                if (karaokeMode) {
                    int diff = (audioBuf[i] - audioBuf[i+1]) / 2;
                    audioBuf[i] = (short)diff; audioBuf[i+1] = (short)diff;
                }
            }
            vizLevel = (peak * 36) / 32768;
            audsrv_play_audio((char*)audioBuf, r);
        } else playNextWav(1);
    }
}
                gsKit_prim_sprite(gs, 34 + v * 12, 362 - barH, 42 + v * 12, 362, 3, cCyan);
            }
            gsKit_fontm_print_scaled(gs, fontm, 105, 326, 4, 0.52f, cWhite, playingName);
            gsKit_prim_sprite(gs, 105, 354, 605, 363, 3, cRow);
            if (wavSize > 0) {
                float pct = (float)wavPos / (float)wavSize;
                if (pct > 1.0f) pct = 1.0f;
                gsKit_prim_sprite(gs, 105, 354, 105 + pct * 500.0f, 363, 4, cCyan);
            }
            drawPanel(gs, 175, 378, 82, 40, cRow, cBorder);
            gsKit_fontm_print_scaled(gs, fontm, 193, 388, 4, 0.50f, cWhite, "PREV");
            drawPanel(gs, 268, 378, 104, 40, isPlaying ? cCyan : cPurple, cWhite);
            gsKit_fontm_print_scaled(gs, fontm, 286, 388, 4, 0.50f, isPlaying ? cBgDark : cWhite, isPlaying ? "PAUSE" : "PLAY");
            drawPanel(gs, 383, 378, 82, 40, cRow, cBorder);
            gsKit_fontm_print_scaled(gs, fontm, 401, 388, 4, 0.50f, cWhite, "NEXT");
            drawPanel(gs, 480, 378, 130, 40, karaokeMode ? cCyan : cRow, karaokeMode ? cWhite : cBorder);
            gsKit_fontm_print_scaled(gs, fontm, 496, 388, 4, 0.50f, karaokeMode ? cBgDark : cWhite, "KARAOKE");
        }
        gsKit_prim_triangle(gs, curX, curY, curX + 16, curY + 11, curX + 6, curY + 20, 8, cCursor);
        gsKit_prim_line(gs, curX, curY, curX + 16, curY + 11, 9, cWhite);
        gsKit_prim_line(gs, curX, curY, curX + 6, curY + 20, 9, cWhite);
        gsKit_prim_line(gs, curX + 16, curY + 11, curX + 6, curY + 20, 9, cWhite);
        gsKit_queue_exec(gs);
        gsKit_sync_flip(gs);
    }
    return 0;
}
