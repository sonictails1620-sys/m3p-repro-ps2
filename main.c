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

static char padBuf[256] __attribute__((aligned(64)));

#define MAX_FILES 32
char files[MAX_FILES][128];
int fileCount = 0;
int selectedFile = -1;
int isPlaying = 0;
int karaokeMode = 0;
char currentPath[64] = "mass0:/";

FILE *wavFile = NULL;
short audioBuf[2048];

// Cursor
float curX = 320.0f, curY = 240.0f;

int hitTest(float x, float y, float bx, float by, float bw, float bh) {
    return (x >= bx && x <= bx + bw && y >= by && y <= by + bh);
}

void scanFiles(const char *path) {
    fileCount = 0;
    DIR *d = opendir(path);
    if (!d) return;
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
}

void openWav(int idx) {
    if (wavFile) { fclose(wavFile); wavFile = NULL; }
    if (idx < 0 || idx >= fileCount) return;
    char full[256];
    snprintf(full, sizeof(full), "%s%s", currentPath, files[idx]);
    wavFile = fopen(full, "rb");
    if (wavFile) {
        fseek(wavFile, 44, SEEK_SET); // Saltar cabecera WAV estándar
        struct audsrv_fmt_t fmt;
        fmt.bits = 16;
        fmt.freq = 44100;
        fmt.channels = 2;
        audsrv_set_format(&fmt);
        audsrv_set_volume(MAX_VOLUME);
        selectedFile = idx;
        isPlaying = 1;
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
            // Siguiente canción secuencial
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

    padInit(0);
    padPortOpen(0, 0, padBuf);

    // Iniciar gráficos gsKit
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
    gsKit_mode_switch(gsGlobal, GS_ONESHOT);

    // Colores UI m3p repro
    u64 cBg     = GS_SETREG_RGBAQ(0x12, 0x12, 0x18, 0x80, 0x00);
    u64 cPanel  = GS_SETREG_RGBAQ(0x1E, 0x1E, 0x2A, 0x80, 0x00);
    u64 cAccent = GS_SETREG_RGBAQ(0x6C, 0x5C, 0xE7, 0x80, 0x00);
    u64 cActive = GS_SETREG_RGBAQ(0x00, 0xCE, 0xC9, 0x80, 0x00);
    u64 cBtn    = GS_SETREG_RGBAQ(0x2D, 0x34, 0x36, 0x80, 0x00);
    u64 cCursor = GS_SETREG_RGBAQ(0xFF, 0x76, 0x75, 0x80, 0x00);
    u64 cWhite  = GS_SETREG_RGBAQ(0xFF, 0xFF, 0xFF, 0x80, 0x00);

    scanFiles(currentPath);

    struct padButtonStatus buttons;
    u32 old_pad = 0;

    while (1) {
        updateAudio();

        if (padRead(0, 0, &buttons) != 0) {
            u32 paddata = 0xffff ^ buttons.btns;
            u32 new_pad = paddata & ~old_pad;
            old_pad = paddata;

            // Mover cursor con cruceta o stick izquierdo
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

            // Clic con botón X (PAD_CROSS)
            if (new_pad & PAD_CROSS) {
                // Botón USB (mass0:/)
                if (hitTest(curX, curY, 30, 20, 120, 35)) {
                    strcpy(currentPath, "mass0:/");
                    scanFiles(currentPath);
                }
                // Botón MX4SIO (mass1:/)
                else if (hitTest(curX, curY, 165, 20, 120, 35)) {
                    strcpy(currentPath, "mass1:/");
                    scanFiles(currentPath);
                }
                // Lista de pistas (8 visibles)
                for (int i = 0; i < 8 && i < fileCount; i++) {
                    if (hitTest(curX, curY, 30, 75 + i * 32, 580, 28)) {
                        openWav(i);
                    }
                }
                // Controles inferiores: Prev, Play/Pause, Next, Karaoke
                if (hitTest(curX, curY, 110, 360, 80, 45) && fileCount > 0) {
                    openWav((selectedFile - 1 + fileCount) % fileCount);
                }
                else if (hitTest(curX, curY, 210, 360, 90, 45)) {
                    isPlaying = !isPlaying;
                }
                else if (hitTest(curX, curY, 320, 360, 80, 45) && fileCount > 0) {
                    openWav((selectedFile + 1) % fileCount);
                }
                else if (hitTest(curX, curY, 420, 360, 110, 45)) {
                    karaokeMode = !karaokeMode;
                }
            }
        }

        // Dibujar interfaz
        gsKit_clear(gsGlobal, cBg);

        // Barra superior (Fuentes)
        gsKit_prim_sprite(gsGlobal, 30, 20, 150, 55, 1, strcmp(currentPath, "mass0:/") == 0 ? cAccent : cBtn);
        gsKit_prim_sprite(gsGlobal, 165, 20, 285, 55, 1, strcmp(currentPath, "mass1:/") == 0 ? cAccent : cBtn);

        // Panel de lista de canciones
        gsKit_prim_sprite(gsGlobal, 20, 68, 620, 345, 1, cPanel);
        for (int i = 0; i < 8 && i < fileCount; i++) {
            u64 rowCol = (i == selectedFile) ? cActive : cBtn;
            gsKit_prim_sprite(gsGlobal, 30, 75 + i * 32, 610, 103 + i * 32, 2, rowCol);
        }

        // Botones de reproducción
        gsKit_prim_sprite(gsGlobal, 110, 360, 190, 405, 2, cBtn);
        gsKit_prim_sprite(gsGlobal, 210, 360, 300, 405, 2, isPlaying ? cActive : cAccent);
        gsKit_prim_sprite(gsGlobal, 320, 360, 400, 405, 2, cBtn);
        gsKit_prim_sprite(gsGlobal, 420, 360, 530, 405, 2, karaokeMode ? cActive : cBtn);

        // Dibujar Cursor (puntero)
        gsKit_prim_triangle(gsGlobal, curX, curY, curX + 14, curY + 10, curX + 5, curY + 18, 5, cCursor);
        gsKit_prim_line(gsGlobal, curX, curY, curX + 14, curY + 10, 6, cWhite);
        gsKit_prim_line(gsGlobal, curX, curY, curX + 5, curY + 18, 6, cWhite);

        gsKit_queue_exec(gsGlobal);
        gsKit_sync_flip(gsGlobal);
    }
    return 0;
}
