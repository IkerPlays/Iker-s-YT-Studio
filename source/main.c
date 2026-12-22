#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "net.h"
#include "yt.h"

/* Top screen: channel and the latest uploads. Bottom screen: controls. */
static PrintConsole topScreen, bottomScreen;
static YtChannel channel;
static YtVideo videos[YT_VIDEO_MAX];
static int videoCount, selected;
static char status[160] = "";
static int channelLoaded;

static const char *next_privacy(const char *p)
{
    if (strcmp(p, "public") == 0)
        return "unlisted";
    if (strcmp(p, "unlisted") == 0)
        return "private";
    return "public";
}

static const char *privacy_label(const char *p)
{
    if (strcmp(p, "public") == 0)
        return "Pública";
    if (strcmp(p, "unlisted") == 0)
        return "No listada";
    if (strcmp(p, "private") == 0)
        return "Privada";
    return "-";
}

static void draw(void)
{
    consoleSelect(&topScreen);
    consoleClear();
    printf("Iker's YT Studio\n");
    printf("----------------------------------------\n");
    if (channelLoaded) {
        printf("%.44s\n", channel.title);
        printf("Suscriptores: %s\n", channel.subscribers);
        printf("Vistas: %s   Vídeos: %s\n", channel.views, channel.videos);
    }
    printf("----------------------------------------\n");
    for (int i = 0; i < videoCount; i++) {
        printf("%s %.30s\n", i == selected ? ">" : " ", videos[i].title);
        printf("   %-11s  vistas: %s\n", privacy_label(videos[i].privacy), videos[i].views);
    }
    if (videoCount == 0)
        printf("(sin vídeos)\n");

    consoleSelect(&bottomScreen);
    consoleClear();
    printf("%.48s\n\n", status);
    printf("Arriba/Abajo  elegir vídeo\n");
    printf("A             cambiar privacidad\n");
    printf("X             recargar\n");
    printf("START         salir\n");
}

static void set_status(const char *msg)
{
    snprintf(status, sizeof status, "%s", msg);
}

static void reload(void)
{
    set_status("Cargando...");
    draw();
    gfxFlushBuffers();
    gfxSwapBuffers();

    channelLoaded = yt_channel(&channel) == 0;
    videoCount = 0;
    if (yt_videos(videos, &videoCount) != 0 && !channelLoaded) {
        set_status(yt_error());
        return;
    }
    if (selected >= videoCount)
        selected = videoCount > 0 ? videoCount - 1 : 0;
    set_status(channelLoaded ? "Listo" : yt_error());
}

static void change_privacy(void)
{
    if (videoCount == 0)
        return;
    YtVideo *v = &videos[selected];
    const char *next = next_privacy(v->privacy);
    set_status("Cambiando privacidad...");
    draw();
    gfxFlushBuffers();
    gfxSwapBuffers();

    if (yt_set_privacy(v->id, next) == 0) {
        snprintf(v->privacy, sizeof v->privacy, "%s", next);
        set_status("Privacidad cambiada");
    } else {
        set_status(yt_error());
    }
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    gfxInitDefault();
    consoleInit(GFX_TOP, &topScreen);
    consoleInit(GFX_BOTTOM, &bottomScreen);

    romfsInit();
    if (!net_init()) {
        set_status("No se pudo iniciar la red.");
    } else if (!yt_init()) {
        set_status(yt_error());
    } else {
        reload();
    }
    draw();

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();

        if (down & KEY_START)
            break;

        if (down & KEY_X && yt_signed_in()) {
            reload();
            draw();
        }
        if (down & KEY_A && yt_signed_in()) {
            change_privacy();
            draw();
        }
        if ((down & KEY_DOWN) && selected < videoCount - 1) {
            selected++;
            draw();
        }
        if ((down & KEY_UP) && selected > 0) {
            selected--;
            draw();
        }

        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }

    net_exit();
    romfsExit();
    gfxExit();
    return 0;
}
