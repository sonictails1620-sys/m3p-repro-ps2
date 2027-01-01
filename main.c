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

extern unsigned char usbd_irx[];
extern unsigned int size_usbd_irx;
extern unsigned char usbhdfsd_irx[];
extern unsigned int size_usbhdfsd_irx;
extern unsigned char audsrv_irx[];
extern unsigned int size_audsrv_irx;

static char padBuf[256] __attribute__((aligned(64)));

#define MAX_FILES 32
char files[MAX_FILES][128];
int fileCount = 0;
int selectedFile = -1;
int isPlaying = 0;
int karaokeMode = 0;
char currentPath[64] = "mass0:/";
char statusText[128] = "Selecciona una pista WAV";

FILE *wavFile = NULL;
short audioBuf[2048];
float curX = 320.0f, curY = 240.0f;

int hitTest(float x, float y, float bx, float by, float bw, float bh) {
    return (x >= bx && x <= bx + bw && y >= by && y <= by + bh);
}

void scanFiles(const char *path) {
    fileCount = 0;
    DIR *d = opendir(path);
    if (!d) {
        snprintf(statusText, sizeof(statusText), "No se pudo abrir %s", path);
        return;
    }
    struct dirent *dir;
    while ((dir = readdir(d)) != NULL && fileCount < MAX_FILES) {
        int len = strlen(dir->d_name);
        if (len > 4 && strcasecmp(dir->d_name + len - 4, ".wav") == 0) {
            strncpy(files[fileCount], dir->d_name, 127);
            files[fileCount][127] = 0;
            fileCount++;
        }
    }
    closedir(d);
    snprintf(statusText, sizeof(statusText), "%s (%d pistas WAV)", path, fileCount);
}

void openWav(int idx) {
    if (wavFile) { fclose(wavFile); wavFile = NULL; }
    if (idx < 0 || idx >= fileCount) return;
    char full[256];
    snprintf(full, sizeof(full), "%s%s", currentPath, files[idx]);
    wavFile = fopen(full, "rb");
    if (wavFile) {
        fseek(wavFile, 44, SEEK_SET);
        struct audsrv_fmt_t fmt;
        fmt.bits = 16;
        fmt.freq = 44100;
        fmt.channels = 2;
        audsrv_set_format(&fmt);
        audsrv_set_volume(MAX_VOLUME);
        selectedFile = idx;
        isPlaying = 1;
        snprintf(statusText, sizeof(statusText), "Reproduciendo: %.45s", files[idx]);
    }
}

void updateAudio() {
    if (!isPlaying || !wavFile) return;
    if (audsrv_queued() < 8192) {
        size_t r = fread(audioBuf, 1, sizeof(audioBuf), wavFile);
        if (r > 0) {
            if (karaokeMode) {
                int samples = r / 2;
                for (int i = 0; i + 1 < samples; i += 2) {
                    int diff = (audioBuf[i] - audioBuf[i+1]) / 2;
                    audioBuf[i] = (short)diff;
                    audioBuf[i+1] = (short)diff;
                }
            }
            audsrv_play_audio((char*)audioBuf, r);
        } else {
            if (fileCount > 0) openWav((selectedFile + 1) % fileCount);
        }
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

    GSGLOBAL *gsGlobal = gsKit_init_global();
    gsGlobal->Mode = GS_MODE_NTSC;
    gsGlobal->Interlace = GS_INTERLACED;
    gsGlobal->Field = GS_FIELD;
    gsGlobal->Width = 640;
    gsGlobal->Height = 448;
    gsGlobal->PSM = GS_PSM_CT32;
    gsGlobal->ZBuffering = GS_SETTING_OFF;
    gsGlobal->DoubleBuffering = GS_SETTING_ON;

    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC, D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    gsKit_init_screen(gsGlobal);

    GSFONTM *fontm = gsKit_init_fontm();
    gsKit_fontm_upload(gsGlobal, fontm);
    fontm->Spacing = 0.75f;

    gsKit_mode_switch(gsGlobal, GS_ONESHOT);

    u64 cBg     = GS_SETREG_RGBAQ(0x12, 0x12, 0x18, 0x80, 0x00);
    u64 cPanel  = GS_SETREG_RGBAQ(0x1E, 0x1E, 0x2A, 0x80, 0x00);
    u64 cAccent = GS_SETREG_RGBAQ(0x6C, 0x5C, 0xE7, 0x80, 0x00);
    u64 cActive = GS_SETREG_RGBAQ(0x00, 0xCE, 0xC9, 0x80, 0x00);
    u64 cBtn    = GS_SETREG_RGBAQ(0x2D, 0x34, 0x36, 0x80, 0x00);
    u64 cCursor = GS_SETREG_RGBAQ(0xFF, 0x76, 0x75, 0x80, 0x00);
    u64 cWhite  = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00);

    // Esperar breve montaje USB
    for (int w = 0; w < 60; w++) { gsKit_vsync_wait(); }
    scanFiles(currentPath);

    struct padButtonStatus buttons;
    u32 old_pad = 0;

    while (1) {
        updateAudio();

        if (padRead(0, 0, &buttons) != 0) {
            u32 paddata = 0xffff ^ buttons.btns;
            u32 new_pad = paddata & ~old_pad;
            old_pad = paddata;

            float speed = 5.0f;
            if (paddata & PAD_LEFT)  curX -= speed;
            if (paddata & PAD_RIGHT) curX += speed;
            if (paddata & PAD_UP)    curY -= speed;
            if (paddata & PAD_DOWN)  curY += speed;

            int lx = (int)buttons.ljoy_h - 128;
            int ly = (int)buttons.ljoy_v - 128;
            if (abs(lx) > 20) curX += (lx / 128.0f) * 7.0f;
            if (abs(ly) > 20) curY += (ly / 128.0f) * 7.0f;

            if (curX < 0) curX = 0;
            if (curX > 630) curX = 630;
            if (curY < 0) curY = 0;
            if (curY > 438) curY = 438;

            if (new_pad & PAD_CROSS) {
                if (hitTest(curX, curY, 30, 18, 110, 34)) {
                    strcpy(currentPath, "mass0:/");
                    scanFiles(currentPath);
                }
                else if (hitTest(curX, curY, 150, 18, 110, 34)) {
                    strcpy(currentPath, "mass1:/");
                    scanFiles(currentPath);
                }
                for (int i = 0; i < 8 && i < fileCount; i++) {
                    if (hitTest(curX, curY, 30, 72 + i * 32, 580, 28)) {
                        openWav(i);
                    }
                }
                if (hitTest(curX, curY, 90, 375, 90, 42) && fileCount > 0) {
                    openWav((selectedFile - 1 + fileCount) % fileCount);
                }
                else if (hitTest(curX, curY, 195, 375, 110, 42)) {
                    isPlaying = !isPlaying;
                }
                else if (hitTest(curX, curY, 320, 375, 90, 42) && fileCount > 0) {
                    openWav((selectedFile + 1) % fileCount);
                }
                else if (hitTest(curX, curY, 425, 375, 125, 42)) {
                    karaokeMode = !karaokeMode;
                }
            }
        }

        gsKit_clear(gsGlobal, cBg);

        // Barra superior
        gsKit_prim_sprite(gsGlobal, 30, 18, 140, 52, 1, strcmp(currentPath, "mass0:/") == 0 ? cAccent : cBtn);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 45, 25, 2, 0.55f, cWhite, "USB (mass0)");

        gsKit_prim_sprite(gsGlobal, 150, 18, 260, 52, 1, strcmp(currentPath, "mass1:/") == 0 ? cAccent : cBtn);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 162, 25, 2, 0.55f, cWhite, "MX4SIO");

        gsKit_fontm_print_scaled(gsGlobal, fontm, 280, 25, 2, 0.55f, cActive, "M3P REPRO PS2");

        // Panel de canciones
        gsKit_prim_sprite(gsGlobal, 20, 64, 620, 338, 1, cPanel);
        for (int i = 0; i < 8 && i < fileCount; i++) {
            u64 rowCol = (i == selectedFile) ? cActive : cBtn;
            gsKit_prim_sprite(gsGlobal, 30, 72 + i * 32, 610, 100 + i * 32, 2, rowCol);
            gsKit_fontm_print_scaled(gsGlobal, fontm, 40, 77 + i * 32, 3, 0.52f, cWhite, files[i]);
        }

        // Estado actual
        gsKit_fontm_print_scaled(gsGlobal, fontm, 30, 344, 2, 0.50f, cWhite, statusText);

        // Botones inferiores
        gsKit_prim_sprite(gsGlobal, 90, 375, 180, 417, 2, cBtn);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 112, 385, 3, 0.55f, cWhite, "PREV");

        gsKit_prim_sprite(gsGlobal, 195, 375, 305, 417, 2, isPlaying ? cActive : cAccent);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 212, 385, 3, 0.55f, cWhite, isPlaying ? "PAUSE" : "PLAY");

        gsKit_prim_sprite(gsGlobal, 320, 375, 410, 417, 2, cBtn);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 342, 385, 3, 0.55f, cWhite, "NEXT");

        gsKit_prim_sprite(gsGlobal, 425, 375, 550, 417, 2, karaokeMode ? cActive : cBtn);
        gsKit_fontm_print_scaled(gsGlobal, fontm, 440, 385, 3, 0.55f, cWhite, "KARAOKE");

        // Cursor
        gsKit_prim_triangle(gsGlobal, curX, curY, curX + 14, curY + 10, curX + 5, curY + 18, 5, cCursor);
        gsKit_prim_line(gsGlobal, curX, curY, curX + 14, curY + 10, 6, cWhite);
        gsKit_prim_line(gsGlobal, curX, curY, curX + 5, curY + 18, 6, cWhite);

        gsKit_queue_exec(gsGlobal);
        gsKit_sync_flip(gsGlobal);
    }
    return 0;
}
