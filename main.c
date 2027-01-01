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
typedef struct { char name[128]; int isDir; } FileEntry;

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

void drawBtn(GSGLOBAL *gs, float x, float y, float w, float h, u64 bg, u64 bd, int hov) {
    u64 cHi = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x30, 0x00);
    u64 cHov = GS_SETREG_RGBAQ(0x00, 0xE5, 0xFF, 0x80, 0x00);
    gsKit_prim_sprite(gs, x - 2, y - 2, x + w + 2, y + h + 2, 1, hov ? cHov : bd);
    gsKit_prim_sprite(gs, x, y, x + w, y + h, 2, bg);
    gsKit_prim_sprite(gs, x + 2, y + 1, x + w - 2, y + 4, 3, cHi);
}

void drawIconFolder(GSGLOBAL *gs, float x, float y, u64 col) {
    gsKit_prim_sprite(gs, x, y + 2, x + 8, y + 5, 4, col);
    gsKit_prim_sprite(gs, x, y + 4, x + 18, y + 15, 4, col);
}

void drawIconNote(GSGLOBAL *gs, float x, float y, u64 col) {
    gsKit_prim_sprite(gs, x + 4, y + 2, x + 15, y + 5, 4, col);
    gsKit_prim_sprite(gs, x + 4, y + 2, x + 6, y + 13, 4, col);
    gsKit_prim_sprite(gs, x + 13, y + 2, x + 15, y + 12, 4, col);
    gsKit_prim_sprite(gs, x + 1, y + 11, x + 6, y + 15, 4, col);
    gsKit_prim_sprite(gs, x + 10, y + 10, x + 15, y + 14, 4, col);
}

void drawIconMedia(GSGLOBAL *gs, float x, float y, int type, u64 col) {
    if (type == 0) { // PREV
        gsKit_prim_sprite(gs, x, y + 2, x + 3, y + 16, 4, col);
        gsKit_prim_triangle(gs, x + 14, y + 2, x + 14, y + 16, x + 4, y + 9, 4, col);
    } else if (type == 1) { // PLAY
        gsKit_prim_triangle(gs, x + 2, y + 1, x + 2, y + 17, x + 16, y + 9, 4, col);
    } else if (type == 2) { // PAUSE
        gsKit_prim_sprite(gs, x + 2, y + 2, x + 6, y + 16, 4, col);
        gsKit_prim_sprite(gs, x + 10, y + 2, x + 14, y + 16, 4, col);
    } else if (type == 3) { // NEXT
        gsKit_prim_triangle(gs, x + 1, y + 2, x + 1, y + 16, x + 11, y + 9, 4, col);
        gsKit_prim_sprite(gs, x + 12, y + 2, x + 15, y + 16, 4, col);
    } else { // MIC KARAOKE
        gsKit_prim_sprite(gs, x + 5, y + 1, x + 11, y + 9, 4, col);
        gsKit_prim_sprite(gs, x + 7, y + 9, x + 9, y + 14, 4, col);
        gsKit_prim_sprite(gs, x + 4, y + 14, x + 12, y + 16, 4, col);
    }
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
    itemCount = 0; scrollOffset = 0;
    DIR *d = opendir(path);
    if (!d) {
        snprintf(statusText, sizeof(statusText), "No se pudo abrir %s", path);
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
int main(int argc, char *argv[]) {
    SifInitRpc(0);
    while (!SifIopReset("", 0)) {};
    while (!SifIopSync()) {};
    SifInitRpc(0);
    sbv_patch_enable_lmb();
    sbv_patch_disable_prefix_check();
    SifLoadModule("rom0:SIO2MAN", 0, NULL);
    SifLoadModule("rom0:PADMAN", 0, NULL);
    SifLoadModule("rom0:LIBSD", 0, NULL);
    SifExecModuleBuffer(usbd_irx, size_usbd_irx, 0, NULL, NULL);
    SifExecModuleBuffer(usbhdfsd_irx, size_usbhdfsd_irx, 0, NULL, NULL);
    SifExecModuleBuffer(audsrv_irx, size_audsrv_irx, 0, NULL, NULL);
    audsrv_init();
    padInit(0);
    padPortOpen(0, 0, padBuf);

    GSGLOBAL *gs = gsKit_init_global();
    gs->Mode = GS_MODE_NTSC; gs->Interlace = GS_INTERLACED; gs->Field = GS_FIELD;
    gs->Width = 640; gs->Height = 448; gs->PSM = GS_PSM_CT32;
    gs->ZBuffering = GS_SETTING_OFF; gs->DoubleBuffering = GS_SETTING_ON;
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gs);

    GSFONTM *fontm = gsKit_init_fontm();
    gsKit_fontm_upload(gs, fontm);
    fontm->Spacing = 0.72f;
    gsKit_mode_switch(gs, GS_ONESHOT);

    u64 cBgDark = GS_SETREG_RGBAQ(0x0C, 0x0E, 0x17, 0x80, 0x00);
    u64 cPanel  = GS_SETREG_RGBAQ(0x16, 0x19, 0x26, 0x80, 0x00);
    u64 cBorder = GS_SETREG_RGBAQ(0x32, 0x38, 0x52, 0x80, 0x00);
    u64 cPurple = GS_SETREG_RGBAQ(0x7C, 0x4D, 0xFF, 0x80, 0x00);
    u64 cCyan   = GS_SETREG_RGBAQ(0x00, 0xE5, 0xFF, 0x80, 0x00);
    u64 cFolder = GS_SETREG_RGBAQ(0x25, 0x2A, 0x40, 0x80, 0x00);
    u64 cGold   = GS_SETREG_RGBAQ(0xFF, 0xCA, 0x28, 0x80, 0x00);
    u64 cRow    = GS_SETREG_RGBAQ(0x1E, 0x22, 0x34, 0x80, 0x00);
    u64 cRowAct = GS_SETREG_RGBAQ(0x23, 0x3A, 0x4D, 0x80, 0x00);
    u64 cCursor = GS_SETREG_RGBAQ(0xFF, 0x52, 0x77, 0x80, 0x00);
    u64 cWhite  = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00);
    u64 cMuted  = GS_SETREG_RGBAQ(0x9E, 0xA4, 0xC0, 0x80, 0x00);

    for (int w = 0; w < 50; w++) gsKit_vsync_wait();
    padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK);

    DIR *testD = opendir("mass0:/");
    if (testD) { closedir(testD); strcpy(rootDevice, "mass0:/"); strcpy(currentPath, "mass0:/"); }
    else {
        testD = opendir("mass1:/");
        if (testD) { closedir(testD); strcpy(rootDevice, "mass1:/"); strcpy(currentPath, "mass1:/"); }
        else { strcpy(rootDevice, "mc0:/"); strcpy(currentPath, "mc0:/"); }
    }
    scanDir(currentPath);

    struct padButtonStatus buttons;
    u32 old_pad = 0;
    int padModeReady = 0;
    const int ROWS = 7;

    while (1) {
        animTick += 0.08f;
        updateAudio();
        int state = padGetState(0, 0);
        if (state == PAD_STATE_STABLE || state == PAD_STATE_FINDCTP1) {
            if (!padModeReady) { padSetMainMode(0, 0, PAD_MMODE_DUALSHOCK, PAD_MMODE_LOCK); padModeReady = 1; }
            if (padRead(0, 0, &buttons) != 0) {
                u32 paddata = 0xffff ^ buttons.btns;
                u32 new_pad = paddata & ~old_pad;
                old_pad = paddata;
                if (paddata & PAD_LEFT)  curX -= 5.5f;
                if (paddata & PAD_RIGHT) curX += 5.5f;
                if (paddata & PAD_UP)    curY -= 5.5f;
                if (paddata & PAD_DOWN)  curY += 5.5f;

                if ((buttons.mode >> 4) == 0x07) {
                    int lx = (int)buttons.ljoy_h - 128, ly = (int)buttons.ljoy_v - 128;
                    if (abs(lx) > 38) curX += (lx / 128.0f) * 7.5f;
                    if (abs(ly) > 38) curY += (ly / 128.0f) * 7.5f;
                }
                if (curX < 4) curX = 4; if (curX > 626) curX = 626;
                if (curY < 4) curY = 4; if (curY > 434) curY = 434;

                if (screenMode == 0) {
                    if ((new_pad & PAD_START) || ((new_pad & PAD_CROSS) && hitTest(curX, curY, 205, 300, 230, 50))) {
                        screenMode = 1; scanDir(currentPath);
                    }
                } else {
                    if ((new_pad & PAD_L1) && scrollOffset > 0) scrollOffset--;
                    if ((new_pad & PAD_R1) && scrollOffset + ROWS < itemCount) scrollOffset++;
                    if (new_pad & PAD_CIRCLE) goUpDir();
                    if (new_pad & PAD_CROSS) {
                        if (hitTest(curX, curY, 22, 14, 82, 32)) { strcpy(rootDevice, "mass0:/"); strcpy(currentPath, "mass0:/"); scanDir(currentPath); }
                        else if (hitTest(curX, curY, 112, 14, 92, 32)) { strcpy(rootDevice, "mass1:/"); strcpy(currentPath, "mass1:/"); scanDir(currentPath); }
                        else if (hitTest(curX, curY, 212, 14, 72, 32)) { strcpy(rootDevice, "mc0:/"); strcpy(currentPath, "mc0:/"); scanDir(currentPath); }
                        else if (hitTest(curX, curY, 292, 14, 72, 32)) { strcpy(rootDevice, "mc1:/"); strcpy(currentPath, "mc1:/"); scanDir(currentPath); }
                        else if (hitTest(curX, curY, 372, 14, 88, 32)) { strcpy(rootDevice, "cdfs:/"); strcpy(currentPath, "cdfs:/"); scanDir(currentPath); }
                        else if (hitTest(curX, curY, 582, 58, 34, 34) && scrollOffset > 0) scrollOffset--;
                        else if (hitTest(curX, curY, 582, 242, 34, 34) && scrollOffset + ROWS < itemCount) scrollOffset++;
                        for (int r = 0; r < ROWS; r++) {
                            int idx = scrollOffset + r;
                            if (idx >= itemCount) break;
                            if (hitTest(curX, curY, 28, 58 + r * 31, 546, 27)) {
                                if (items[idx].isDir) {
                                    if (strcmp(items[idx].name, "..") == 0) goUpDir();
                                    else { strcat(currentPath, items[idx].name); strcat(currentPath, "/"); scanDir(currentPath); }
                                } else openWavByIndex(idx);
                            }
                        }
                        if (hitTest(curX, curY, 155, 376, 92, 42)) playNextWav(-1);
                        else if (hitTest(curX, curY, 258, 376, 112, 42) && wavFile) isPlaying = !isPlaying;
                        else if (hitTest(curX, curY, 381, 376, 92, 42)) playNextWav(1);
                        else if (hitTest(curX, curY, 484, 376, 128, 42)) karaokeMode = !karaokeMode;
                    }
                }
            }
        }
        gsKit_clear(gs, cBgDark);
        if (screenMode == 0) {
            drawBtn(gs, 65, 50, 510, 340, cPanel, cPurple, 0);
            for (int b = 0; b < 16; b++) {
                float h = 25.0f + sinf(animTick + b * 0.55f) * 20.0f;
                gsKit_prim_sprite(gs, 130 + b * 24, 145 - h, 144 + b * 24, 145, 3, (b % 2 == 0) ? cPurple : cCyan);
            }
            gsKit_fontm_print_scaled(gs, fontm, 165, 165, 4, 0.95f, cWhite, "M3P REPRO");
            gsKit_fontm_print_scaled(gs, fontm, 235, 208, 4, 0.55f, cCyan, "EDITION PLAYSTATION 2");
            gsKit_fontm_print_scaled(gs, fontm, 140, 248, 4, 0.48f, cMuted, "Mueve el cursor con Stick/Cruceta y pulsa X");
            int hov = hitTest(curX, curY, 205, 300, 230, 50);
            drawBtn(gs, 205, 300, 230, 50, hov ? cCyan : cPurple, cWhite, hov);
            drawIconMedia(gs, 226, 316, 1, hov ? cBgDark : cWhite);
            gsKit_fontm_print_scaled(gs, fontm, 252, 314, 5, 0.65f, hov ? cBgDark : cWhite, "ABRIR REPRO");
        } else {
            drawBtn(gs, 22, 14, 82, 32, strcmp(rootDevice, "mass0:/") == 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 22, 14, 82, 32));
            gsKit_fontm_print_scaled(gs, fontm, 34, 20, 4, 0.48f, cWhite, "USB 0");
            drawBtn(gs, 112, 14, 92, 32, strcmp(rootDevice, "mass1:/") == 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 112, 14, 92, 32));
            gsKit_fontm_print_scaled(gs, fontm, 122, 20, 4, 0.48f, cWhite, "MX4SIO");
            drawBtn(gs, 212, 14, 72, 32, strcmp(rootDevice, "mc0:/") == 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 212, 14, 72, 32));
            gsKit_fontm_print_scaled(gs, fontm, 226, 20, 4, 0.48f, cWhite, "MC0");
            drawBtn(gs, 292, 14, 72, 32, strcmp(rootDevice, "mc1:/") == 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 292, 14, 72, 32));
            gsKit_fontm_print_scaled(gs, fontm, 306, 20, 4, 0.48f, cWhite, "MC1");
            drawBtn(gs, 372, 14, 88, 32, strcmp(rootDevice, "cdfs:/") == 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 372, 14, 88, 32));
            gsKit_fontm_print_scaled(gs, fontm, 384, 20, 4, 0.48f, cWhite, "CD/DVD");
            gsKit_fontm_print_scaled(gs, fontm, 478, 19, 3, 0.52f, cCyan, "M3P REPRO");

            drawBtn(gs, 20, 52, 600, 232, cPanel, cBorder, 0);
            drawBtn(gs, 582, 58, 34, 34, scrollOffset > 0 ? cPurple : cRow, cBorder, hitTest(curX, curY, 582, 58, 34, 34));
            gsKit_fontm_print_scaled(gs, fontm, 592, 63, 4, 0.55f, cWhite, "^");
            drawBtn(gs, 582, 242, 34, 34, (scrollOffset + ROWS < itemCount) ? cPurple : cRow, cBorder, hitTest(curX, curY, 582, 242, 34, 34));
            gsKit_fontm_print_scaled(gs, fontm, 592, 247, 4, 0.55f, cWhite, "v");

            for (int r = 0; r < ROWS; r++) {
                int idx = scrollOffset + r;
                if (idx >= itemCount) break;
                float ry = 58 + r * 31;
                int hovR = hitTest(curX, curY, 28, ry, 546, 27);
                int curS = (!items[idx].isDir && idx == playingIdx && strcmp(currentPath, playingPath) == 0);
                drawBtn(gs, 28, ry, 546, 27, items[idx].isDir ? cFolder : (curS ? cRowAct : cRow), curS ? cCyan : cBorder, hovR);
                if (items[idx].isDir) {
                    drawIconFolder(gs, 36, ry + 5, cGold);
                    gsKit_fontm_print_scaled(gs, fontm, 64, ry + 4, 4, 0.48f, cWhite, items[idx].name);
                } else {
                    drawIconNote(gs, 36, ry + 5, curS ? cCyan : cPurple);
                    gsKit_fontm_print_scaled(gs, fontm, 64, ry + 4, 4, 0.48f, curS ? cCyan : cWhite, items[idx].name);
                }
            }
            gsKit_fontm_print_scaled(gs, fontm, 24, 290, 3, 0.44f, cMuted, statusText);
            drawBtn(gs, 20, 314, 600, 114, cPanel, cPurple, 0);
            for (int v = 0; v < 5; v++) {
                int barH = isPlaying ? (6 + ((vizLevel + v * 7) % 32)) : 4;
                gsKit_prim_sprite(gs, 34 + v * 12, 362 - barH, 42 + v * 12, 362, 3, cCyan);
            }
            gsKit_fontm_print_scaled(gs, fontm, 105, 326, 4, 0.52f, cWhite, playingName);
            gsKit_prim_sprite(gs, 105, 354, 605, 363, 3, cRow);
            if (wavSize > 0) {
                float pct = (float)wavPos / (float)wavSize;
                if (pct > 1.0f) pct = 1.0f;
                gsKit_prim_sprite(gs, 105, 354, 105 + pct * 500.0f, 363, 4, cCyan);
            }
            int hPrev = hitTest(curX, curY, 155, 376, 92, 42);
            drawBtn(gs, 155, 376, 92, 42, cRow, cBorder, hPrev);
            drawIconMedia(gs, 165, 388, 0, cWhite);
            gsKit_fontm_print_scaled(gs, fontm, 186, 387, 4, 0.48f, cWhite, "PREV");

            int hPlay = hitTest(curX, curY, 258, 376, 112, 42);
            drawBtn(gs, 258, 376, 112, 42, isPlaying ? cCyan : cPurple, cWhite, hPlay);
            drawIconMedia(gs, 268, 388, isPlaying ? 2 : 1, isPlaying ? cBgDark : cWhite);
            gsKit_fontm_print_scaled(gs, fontm, 290, 387, 4, 0.48f, isPlaying ? cBgDark : cWhite, isPlaying ? "PAUSE" : "PLAY");

            int hNext = hitTest(curX, curY, 381, 376, 92, 42);
            drawBtn(gs, 381, 376, 92, 42, cRow, cBorder, hNext);
            drawIconMedia(gs, 391, 388, 3, cWhite);
            gsKit_fontm_print_scaled(gs, fontm, 412, 387, 4, 0.48f, cWhite, "NEXT");

            int hKar = hitTest(curX, curY, 484, 376, 128, 42);
            drawBtn(gs, 484, 376, 128, 42, karaokeMode ? cCyan : cRow, karaokeMode ? cWhite : cBorder, hKar);
            drawIconMedia(gs, 494, 388, 4, karaokeMode ? cBgDark : cGold);
            gsKit_fontm_print_scaled(gs, fontm, 514, 387, 4, 0.48f, karaokeMode ? cBgDark : cWhite, "KARAOKE");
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
