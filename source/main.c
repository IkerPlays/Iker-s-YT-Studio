#include <3ds.h>
#include <3ds/applets/swkbd.h>
#include <stdio.h>
#include <string.h>

#include "net.h"
#include "yt.h"

enum { TAB_VIDEOS, TAB_LIVE, TAB_COUNT };

/* Top screen: the list of the current tab, or the chat. Bottom screen: controls and details. */
static PrintConsole topScreen, bottomScreen;

static YtChannel channel;
static int channelLoaded;
static YtVideo videos[YT_VIDEO_MAX];
static int videoCount, videoSel;

static YtBroadcast broadcasts[YT_LIVE_MAX];
static int broadcastCount, broadcastSel;

static int tab = TAB_VIDEOS;
static u64 endArmedUntil; /* B was pressed once to end a broadcast */
static u64 liveNextRefresh; /* when the viewer counts are read again */
static char status[160] = "";
static char detail[256] = ""; /* stream server and key, shown after pressing A on a broadcast */

/* Comments of the selected video. */
static int commentsOpen;
static YtComment comments[YT_COMMENT_MAX];
static int commentCount;
static char commentsTitle[96];

/* Chat of the selected broadcast. */
static int chatOpen;
static char chatId[96], chatToken[300];
static int chatPollMs = 5000;
static u64 chatNextPoll;
static YtChatMsg chatMsgs[YT_CHAT_KEEP];
static int chatCount;
static char chatTitle[96];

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

static const char *live_label(const char *s)
{
    if (strcmp(s, "created") == 0 || strcmp(s, "ready") == 0)
        return "Preparado";
    if (strcmp(s, "testing") == 0)
        return "Pruebas";
    if (strcmp(s, "live") == 0)
        return "EN DIRECTO";
    if (strcmp(s, "complete") == 0)
        return "Terminado";
    return s;
}

static const char *next_privacy(const char *p)
{
    if (strcmp(p, "public") == 0)
        return "unlisted";
    if (strcmp(p, "unlisted") == 0)
        return "private";
    return "public";
}

/* Status line level: 0 info, 1 ok (green), 2 problem (red). */
static int statusLevel;

static void set_status(const char *msg)
{
    snprintf(status, sizeof status, "%s", msg);
    statusLevel = 0;
}

static void set_ok(const char *msg)
{
    snprintf(status, sizeof status, "%s", msg);
    statusLevel = 1;
}

static void set_bad(const char *msg)
{
    snprintf(status, sizeof status, "%s", msg);
    statusLevel = 2;
}

static void set_error_status(void)
{
    set_bad(yt_error());
}

static void flip(void)
{
    gfxFlushBuffers();
    gfxSwapBuffers();
}

/* Asks for text with the system keyboard. Returns 1 when the user accepted a non-empty text. */
static int ask_text(const char *hint, const char *accept, char *out, size_t size)
{
    SwkbdState swkbd;
    swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, (int)size - 1);
    swkbdSetHintText(&swkbd, hint);
    swkbdSetButton(&swkbd, SWKBD_BUTTON_LEFT, "Cancelar", false);
    swkbdSetButton(&swkbd, SWKBD_BUTTON_RIGHT, accept, true);
    out[0] = '\0';
    if (swkbdInputText(&swkbd, out, size) != SWKBD_BUTTON_RIGHT)
        return 0;
    return out[0] != '\0';
}

/* ANSI colours the libctru console understands. */
#define C_RESET "\x1b[0m"
#define C_BOLD  "\x1b[1m"
#define C_SEL   "\x1b[7m"      /* selected row: inverted */
#define C_TITLE "\x1b[33;1m"   /* yellow, bold */
#define C_OK    "\x1b[32;1m"   /* green */
#define C_WARN  "\x1b[33m"     /* yellow */
#define C_BAD   "\x1b[31;1m"   /* red, bold */
#define C_KEY   "\x1b[36;1m"   /* cyan, bold: the buttons */
#define C_NICK  "\x1b[36m"     /* cyan: authors */
#define C_MUTED "\x1b[37m"     /* light grey */
#define RULE    "--------------------------------------------------"

#define ROWS_VISIBLE 8

/* First row to show so that `sel` stays on screen. */
static int window_start(int count, int sel, int visible)
{
    int first = sel - visible / 2;
    if (first > count - visible)
        first = count - visible;
    return first < 0 ? 0 : first;
}

static const char *privacy_colour(const char *p)
{
    if (strcmp(p, "public") == 0)
        return C_OK;
    if (strcmp(p, "unlisted") == 0)
        return C_WARN;
    if (strcmp(p, "private") == 0)
        return C_MUTED;
    return C_MUTED;
}

static void draw_header(void)
{
    printf(C_TITLE " Iker's YT Studio " C_RESET C_MUTED "v%s" C_RESET "\n", APP_VERSION);
    printf(" %s%s Vídeos %s  %s%s Directos %s\n",
           tab == TAB_VIDEOS ? C_SEL : "", tab == TAB_VIDEOS ? C_BOLD : "", C_RESET,
           tab == TAB_LIVE ? C_SEL : "", tab == TAB_LIVE ? C_BOLD : "", C_RESET);
    printf(C_MUTED RULE C_RESET "\n");
}

static void draw_top(void)
{
    consoleSelect(&topScreen);
    consoleClear();

    if (commentsOpen) {
        printf(C_TITLE " Comentarios" C_RESET " %.36s\n", commentsTitle);
        printf(C_MUTED RULE C_RESET "\n");
        if (commentCount == 0)
            printf(C_MUTED " (sin comentarios)" C_RESET "\n");
        for (int i = 0; i < commentCount; i++) {
            printf(C_NICK "%.16s" C_RESET " " C_MUTED "%s likes" C_RESET "\n", comments[i].author, comments[i].likes);
            printf("  %.44s\n", comments[i].text);
        }
        return;
    }

    if (chatOpen) {
        printf(C_TITLE " Chat" C_RESET " %.40s\n", chatTitle);
        printf(C_MUTED RULE C_RESET "\n");
        if (chatCount == 0)
            printf(C_MUTED " (sin mensajes todavía)" C_RESET "\n");
        for (int i = 0; i < chatCount; i++)
            printf(C_NICK "%.14s" C_RESET ": %.32s\n", chatMsgs[i].author, chatMsgs[i].text);
        return;
    }

    draw_header();

    if (!yt_signed_in()) {
        printf("\n " C_BAD "Sin inicio de sesión de Studio." C_RESET "\n\n");
        printf(" Inicia sesión en Iker's Tube\n (pestaña Studio) y pulsa X.\n");
        return;
    }

    if (tab == TAB_VIDEOS) {
        if (channelLoaded) {
            printf(C_BOLD " %.44s" C_RESET "\n", channel.title);
            printf(" Suscriptores " C_OK "%s" C_RESET "   Vistas " C_OK "%s" C_RESET "   Vídeos " C_OK "%s" C_RESET "\n",
                   channel.subscribers, channel.views, channel.videos);
        }
        printf(C_MUTED " Mostrando %d de hasta %d%s" C_RESET "\n", videoCount, YT_VIDEO_MAX,
               yt_has_more_videos() ? "  (B: más)" : "");
        printf(C_MUTED RULE C_RESET "\n");
        if (videoCount == 0)
            printf(C_MUTED " (sin vídeos)" C_RESET "\n");

        int first = window_start(videoCount, videoSel, ROWS_VISIBLE);
        for (int i = first; i < videoCount && i < first + ROWS_VISIBLE; i++) {
            int sel = i == videoSel;
            printf("%s %-40.40s " C_RESET "\n", sel ? C_SEL : "", videos[i].title);
            printf("   %s%-11s" C_RESET C_MUTED "  %s  vistas %s" C_RESET "\n",
                   privacy_colour(videos[i].privacy), privacy_label(videos[i].privacy),
                   videos[i].published, videos[i].views);
        }
        if (first > 0)
            printf(C_MUTED " ... " C_RESET "\n");
    } else {
        printf(C_MUTED " %d directo(s)" C_RESET "\n", broadcastCount);
        printf(C_MUTED RULE C_RESET "\n");
        if (broadcastCount == 0) {
            printf(C_MUTED " (sin directos: pulsa Y para crear uno)" C_RESET "\n\n");
            printf(C_MUTED " Si falla al crear, activa los directos\n en YouTube Studio (web) del canal." C_RESET "\n");
        }
        int first = window_start(broadcastCount, broadcastSel, ROWS_VISIBLE);
        for (int i = first; i < broadcastCount && i < first + ROWS_VISIBLE; i++) {
            int sel = i == broadcastSel;
            int live = strcmp(broadcasts[i].lifeCycle, "live") == 0;
            printf("%s %-40.40s " C_RESET "\n", sel ? C_SEL : "", broadcasts[i].title);
            printf("   %s%-11s" C_RESET, live ? C_BAD : (strcmp(broadcasts[i].lifeCycle, "complete") == 0 ? C_MUTED : C_WARN),
                   live_label(broadcasts[i].lifeCycle));
            printf(C_MUTED "  %s" C_RESET, privacy_label(broadcasts[i].privacy));
            if (live) {
                printf(C_BAD "  %s esp." C_RESET, broadcasts[i].viewers);
                /* actualStartTime is ISO 8601 UTC: "2026-12-31T17:05:00Z" -> show "17:05" */
                if (strlen(broadcasts[i].started) >= 16)
                    printf(C_MUTED "  %.5s UTC" C_RESET, broadcasts[i].started + 11);
            }
            printf("\n");
        }
    }
}

static void key_line(const char *key, const char *text)
{
    printf(C_KEY "%-7s" C_RESET " %s\n", key, text);
}

static void draw_bottom(void)
{
    consoleSelect(&bottomScreen);
    consoleClear();
    printf(C_TITLE " Estado" C_RESET "\n");
    printf(C_MUTED RULE C_RESET "\n");
    const char *colour = statusLevel == 1 ? C_OK : (statusLevel == 2 ? C_BAD : C_RESET);
    printf("%s%s" C_RESET "\n", colour, status);
    if (detail[0])
        printf("\n" C_BOLD "%s" C_RESET "\n", detail);
    printf("\n" C_MUTED RULE C_RESET "\n");

    if (commentsOpen) {
        key_line("X", "recargar comentarios");
        key_line("SELECT", "volver a los vídeos");
    } else if (chatOpen) {
        key_line("Y", "escribir en el chat");
        key_line("SELECT", "volver al directo");
    } else if (!yt_signed_in()) {
        key_line("X", "reintentar");
    } else if (tab == TAB_VIDEOS) {
        key_line("UP/DOWN", "elegir vídeo");
        key_line("A", "cambiar privacidad");
        key_line("Y", "editar título");
        key_line("X", "recargar");
        key_line("SELECT", "comentarios");
        if (yt_has_more_videos())
            key_line("B", "cargar más vídeos");
    } else {
        key_line("UP/DOWN", "elegir directo");
        key_line("Y", "crear directo nuevo");
        key_line("A", "ver servidor y clave");
        key_line("X", "pasar a EN DIRECTO");
        key_line("B", "terminar (dos veces)");
        key_line("SELECT", "abrir chat");
    }
    key_line("L / R", "cambiar pestaña");
    key_line("START", "salir");
}

static void draw(void)
{
    draw_top();
    draw_bottom();
}

static void busy(const char *msg)
{
    set_status(msg);
    draw_bottom();
    flip();
}

static void reload_videos(void)
{
    busy("Cargando vídeos...");
    channelLoaded = yt_channel(&channel) == 0;
    videoCount = 0;
    if (yt_videos(videos, &videoCount) != 0 && !channelLoaded) {
        set_error_status();
        return;
    }
    if (videoSel >= videoCount)
        videoSel = videoCount > 0 ? videoCount - 1 : 0;
    if (channelLoaded)
        set_ok("Listo");
    else
        set_error_status();
}

static void load_more_videos(void)
{
    if (!yt_has_more_videos()) {
        set_status("No hay más vídeos");
        return;
    }
    busy("Cargando más vídeos...");
    if (yt_videos_more(videos, &videoCount) != 0)
        set_error_status();
    else
        set_ok("Más vídeos cargados");
}

static void reload_live(void)
{
    busy("Cargando directos...");
    broadcastCount = 0;
    if (yt_broadcasts(broadcasts, &broadcastCount) != 0) {
        set_error_status();
        return;
    }
    for (int i = 0; i < broadcastCount; i++) {
        if (strcmp(broadcasts[i].lifeCycle, "live") == 0)
            yt_fill_viewers(&broadcasts[i]);
    }
    if (broadcastSel >= broadcastCount)
        broadcastSel = broadcastCount > 0 ? broadcastCount - 1 : 0;
    set_ok("Directos cargados");
}

static void change_privacy(void)
{
    if (videoCount == 0)
        return;
    YtVideo *v = &videos[videoSel];
    const char *next = next_privacy(v->privacy);
    busy("Cambiando privacidad...");
    if (yt_set_privacy(v->id, next) == 0) {
        snprintf(v->privacy, sizeof v->privacy, "%s", next);
        set_ok("Privacidad cambiada");
    } else {
        set_error_status();
    }
}

static void edit_title(void)
{
    if (videoCount == 0)
        return;
    char title[96];
    if (!ask_text("Nuevo título del vídeo", "Guardar", title, sizeof title)) {
        set_status("Cancelado");
        return;
    }
    busy("Guardando título...");
    YtVideo *v = &videos[videoSel];
    if (yt_set_title(v->id, title) == 0) {
        snprintf(v->title, sizeof v->title, "%s", title);
        set_ok("Título cambiado");
    } else {
        set_error_status();
    }
}

static void show_key(void);

static void create_broadcast(void)
{
    char title[96];
    if (!ask_text("Título del directo", "Crear", title, sizeof title)) {
        set_status("Cancelado");
        return;
    }
    busy("Creando directo...");
    YtBroadcast created;
    if (yt_broadcast_create(title, "private", &created) != 0) {
        set_error_status();
        return;
    }
    detail[0] = '\0';
    reload_live();
    for (int i = 0; i < broadcastCount; i++) {
        if (strcmp(broadcasts[i].id, created.id) == 0) {
            broadcastSel = i;
            break;
        }
    }
    show_key(); /* OBS needs this right away */
    set_ok("Creado como privado. Mete la clave en OBS y pulsa X cuando emita.");
}

static void show_key(void)
{
    if (broadcastCount == 0)
        return;
    const char *sid = broadcasts[broadcastSel].streamId;
    if (sid[0] == '\0' || strcmp(sid, "-") == 0) {
        set_bad("Este directo no tiene stream: créalo desde aquí (Y)");
        return;
    }
    busy("Pidiendo la clave...");
    char server[160] = "", key[96] = "";
    if (yt_stream_key(broadcasts[broadcastSel].streamId, server, sizeof server, key, sizeof key) == 0) {
        snprintf(detail, sizeof detail, "Servidor:\n%s\n\nClave:\n%s", server, key);
        set_ok("Clave lista (no la compartas)");
    } else {
        set_error_status();
    }
}

static void go_live(void)
{
    if (broadcastCount == 0)
        return;
    busy("Pasando a directo...");
    if (yt_broadcast_go_live(broadcasts[broadcastSel].id) == 0) {
        set_ok("Pasado a EN DIRECTO");
        reload_live();
    } else {
        /* The usual cause: OBS is not sending yet. */
        char msg[160];
        snprintf(msg, sizeof msg, "%.100s. ¿OBS ya emite con la clave?", yt_error());
        set_bad(msg);
    }
}

static void end_live(void)
{
    if (broadcastCount == 0)
        return;
    busy("Terminando directo...");
    if (yt_broadcast_end(broadcasts[broadcastSel].id) == 0) {
        set_ok("Directo terminado");
        reload_live();
    } else {
        set_error_status();
    }
}

static void open_chat(void)
{
    if (broadcastCount == 0)
        return;
    busy("Abriendo el chat...");
    if (yt_live_chat_id(broadcasts[broadcastSel].id, chatId, sizeof chatId) != 0) {
        set_error_status();
        return;
    }
    snprintf(chatTitle, sizeof chatTitle, "%s", broadcasts[broadcastSel].title);
    chatToken[0] = '\0';
    chatCount = 0;
    chatPollMs = 5000;
    chatNextPoll = 0; /* the first read happens right away */
    chatOpen = 1;
    set_ok("Chat abierto");
}

/* Reads the new chat messages once the poll time has come. */
static void poll_chat_if_due(void)
{
    if (!chatOpen || osGetTime() < chatNextPoll)
        return;
    if (yt_chat_poll(chatId, chatToken, sizeof chatToken, &chatPollMs, chatMsgs, &chatCount) != 0)
        set_error_status();
    chatNextPoll = osGetTime() + chatPollMs;
    draw_top();
    flip();
}

static void send_chat(void)
{
    char text[200];
    if (!ask_text("Mensaje para el chat", "Enviar", text, sizeof text)) {
        set_status("Cancelado");
        return;
    }
    busy("Enviando...");
    if (yt_chat_send(chatId, text) == 0) {
        set_ok("Enviado");
        chatNextPoll = 0; /* read it back soon */
    } else {
        set_error_status();
    }
}

static void load_comments(void)
{
    if (videoCount == 0)
        return;
    busy("Cargando comentarios...");
    commentCount = 0;
    if (yt_comments(videos[videoSel].id, comments, &commentCount) != 0) {
        set_error_status();
        return;
    }
    snprintf(commentsTitle, sizeof commentsTitle, "%s", videos[videoSel].title);
    commentsOpen = 1;
    set_ok("Comentarios cargados");
}

static void switch_tab(int to)
{
    tab = to;
    detail[0] = '\0';
    if (tab == TAB_LIVE && yt_signed_in()) {
        reload_live();
        liveNextRefresh = osGetTime() + 30000;
    }
    draw();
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
        set_bad("No se pudo iniciar la red.");
    } else if (!yt_init()) {
        set_error_status();
    } else {
        reload_videos();
    }
    draw();

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();

        if (down & KEY_START)
            break;

        if (commentsOpen) {
            if (down & KEY_SELECT) {
                commentsOpen = 0;
                draw();
            } else if (down & KEY_X) {
                load_comments();
                draw();
            }
        } else if (chatOpen) {
            if (down & KEY_SELECT) {
                chatOpen = 0;
                draw();
            } else if (down & KEY_Y) {
                send_chat();
                draw();
            } else {
                poll_chat_if_due();
            }
        } else if (down & KEY_R && tab != TAB_LIVE) {
            switch_tab(TAB_LIVE);
        } else if (down & KEY_L && tab != TAB_VIDEOS) {
            switch_tab(TAB_VIDEOS);
        } else if (!yt_signed_in()) {
            /* Without a login only X works: it tries again, e.g. after signing in on Iker's Tube. */
            if (down & KEY_X) {
                if (yt_init())
                    reload_videos();
                else
                    set_error_status();
                draw();
            }
        } else if (tab == TAB_VIDEOS) {
            if (down & KEY_X) {
                reload_videos();
                draw();
            }
            if (down & KEY_A) {
                change_privacy();
                draw();
            }
            if (down & KEY_Y) {
                edit_title();
                draw();
            }
            if (down & KEY_SELECT) {
                load_comments();
                draw();
            }
            if (down & KEY_B) {
                load_more_videos();
                draw();
            }
            if ((down & KEY_DOWN) && videoSel < videoCount - 1) {
                videoSel++;
                draw();
            }
            if ((down & KEY_UP) && videoSel > 0) {
                videoSel--;
                draw();
            }
        } else if (tab == TAB_LIVE) {
            if (down & KEY_Y) {
                create_broadcast();
                draw();
            }
            if (down & KEY_A) {
                show_key();
                draw();
            }
            if (down & KEY_X) {
                go_live();
                draw();
            }
            if (down & KEY_B) {
                /* Ending a broadcast cuts the stream: a second B within 5 seconds confirms it. */
                if (endArmedUntil && osGetTime() < endArmedUntil) {
                    endArmedUntil = 0;
                    end_live();
                } else {
                    endArmedUntil = osGetTime() + 5000;
                    set_bad("Pulsa B otra vez en 5 s para TERMINAR el directo");
                }
                draw();
            }
            if (down & KEY_SELECT) {
                open_chat();
                draw();
            }
            if ((down & KEY_DOWN) && broadcastSel < broadcastCount - 1) {
                broadcastSel++;
                detail[0] = '\0';
                draw();
            }
            if ((down & KEY_UP) && broadcastSel > 0) {
                broadcastSel--;
                detail[0] = '\0';
                draw();
            }
        }

        /* While the live list is open, refresh the viewer counts every 30 seconds. */
        if (!chatOpen && !commentsOpen && tab == TAB_LIVE && yt_signed_in() && osGetTime() >= liveNextRefresh) {
            for (int i = 0; i < broadcastCount; i++) {
                if (strcmp(broadcasts[i].lifeCycle, "live") == 0)
                    yt_fill_viewers(&broadcasts[i]);
            }
            liveNextRefresh = osGetTime() + 30000;
            draw_top();
        }

        flip();
        gspWaitForVBlank();
    }

    net_exit();
    romfsExit();
    gfxExit();
    return 0;
}
