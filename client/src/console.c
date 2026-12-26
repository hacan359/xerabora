#include "console.h"
#include "games.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "log.h"
#include "platform.h"
#include "protocol.h"
#include "ra.h"
#include "version.h"
#include "watchlist.h"
#include "hardcore.h"
#include "patches.h"

/* ---- Serial to hash --------------------------------------------------
   The console computes the image hash when the player checks a game in
   the menu and sends it with the serial. Telemetry carries only the
   serial, so the pair is remembered here and saved to the config
   directory, one "SERIAL HASH" pair per line. */

struct game_row
{
    char serial[16];
    char hash[33];
};

static struct game_row *g_games = NULL;
static int g_games_count = 0;
static int g_games_cap = 0;

static int valid_hash(const char *hash)
{
    int i;

    for (i = 0; i < 32; i++)
        if (!isxdigit((unsigned char)hash[i]))
            return 0;
    return hash[32] == '\0';
}

/* Pairs given before the file was loaded wait in the table; the file
   is written once it has been merged in. */
static int g_games_loaded = 0;
static int g_games_unsaved = 0;

/* Writes the table beside the file and puts it in the file's place, so
   a failed write leaves the old file whole. */
static void save_games(void)
{
    char path[600], tmp[608];
    FILE *f;
    int i, ok;

    if (!g_games_loaded) {
        g_games_unsaved = 1;
        return;
    }
    if (config_games_path(path, sizeof(path)) != 0)
        return;
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    f = fopen(tmp, "w");
    if (f == NULL) {
        log_warn("games file not saved: %s could not be written", tmp);
        return;
    }
    for (i = 0; i < g_games_count; i++)
        fprintf(f, "%s %s\n", g_games[i].serial, g_games[i].hash);
    ok = ferror(f) == 0;
    ok = fclose(f) == 0 && ok;
    if (!ok || !platform_replace(tmp, path)) {
        log_warn("games file not saved: %s could not be replaced", path);
        remove(tmp);
        return;
    }
    g_games_unsaved = 0;
}

static int known_serial(const char *serial)
{
    int i;

    for (i = 0; i < g_games_count; i++)
        if (strcmp(g_games[i].serial, serial) == 0)
            return 1;
    return 0;
}

/* Appends a pair, doubling the table when it is full. Returns 0, or -1
   when memory runs out; the pair is then not remembered. */
static int add_game(const char *serial, const char *hash)
{
    if (g_games_count == g_games_cap) {
        int cap = g_games_cap ? g_games_cap * 2 : 64;
        struct game_row *grown = realloc(g_games, (size_t)cap * sizeof(*grown));

        if (grown == NULL) {
            log_warn("out of memory: %s = %s not remembered", serial, hash);
            return -1;
        }
        g_games = grown;
        g_games_cap = cap;
    }
    snprintf(g_games[g_games_count].serial, sizeof(g_games[0].serial), "%s", serial);
    snprintf(g_games[g_games_count].hash, sizeof(g_games[0].hash), "%s", hash);
    g_games_count++;
    return 0;
}

void console_load_games(void)
{
    char path[600], line[128], serial[16], hash[40];
    FILE *f;

    if (config_games_path(path, sizeof(path)) != 0)
        return;
    g_games_loaded = 1;
    f = fopen(path, "r");
    if (f != NULL) {
        /* One row per serial: a pair from the command line wins over
           the file, and of two rows in the file the first one stays. */
        while (fgets(line, sizeof(line), f) != NULL) {
            if (sscanf(line, "%15s %39s", serial, hash) != 2 || !valid_hash(hash))
                continue;
            if (known_serial(serial)) {
                g_games_unsaved = 1;
                continue;
            }
            if (add_game(serial, hash) != 0)
                break;
        }
        fclose(f);
    }
    if (g_games_unsaved)
        save_games();
    if (g_games_count > 0)
        log_info("%d known game%s loaded from %s", g_games_count, g_games_count == 1 ? "" : "s", path);
}

static int g_mode_dirty = 0;

int console_take_mode_change(void)
{
    int was = g_mode_dirty;

    g_mode_dirty = 0;
    return was;
}

void console_game_started(void)
{
    hardcore_console_reset();
    g_mode_dirty = 1;
}

void console_remember_game(const char *serial, const char *hash)
{
    int i;

    if (serial == NULL || hash == NULL || serial[0] == '\0' || !valid_hash(hash))
        return;

    for (i = 0; i < g_games_count; i++) {
        if (strcmp(g_games[i].serial, serial) == 0) {
            if (strcmp(g_games[i].hash, hash) != 0) {
                snprintf(g_games[i].hash, sizeof(g_games[i].hash), "%s", hash);
                save_games();
            }
            return;
        }
    }

    if (add_game(serial, hash) != 0)
        return;
    log_info("remembered %s = %s", serial, hash);
    save_games();
}

const char *console_hash_for(const char *serial)
{
    int i;

    for (i = 0; i < g_games_count; i++)
        if (strcmp(g_games[i].serial, serial) == 0)
            return g_games[i].hash;

    return NULL;
}

/* ---- The console's address, from discovery or any later packet, so the
   client can speak first (an unlock notice) through the socket its
   telemetry arrives on. */
static struct sockaddr_in g_console;
/* The subnet broadcast (/24 assumed): in play the console answers no ARP,
   Windows marks it Unreachable and unicasts die on the PC. Everything
   pushed goes out both ways. */
static struct sockaddr_in g_console_bcast;
static int g_console_known = 0;
static sock_t g_console_sock = SOCK_INVALID;

/* ---- Replies ---------------------------------------------------------- */

static size_t pad_reply(char *buf, size_t len, size_t cap)
{
    size_t want = (len + XERABORA_REPLY_ALIGN - 1) / XERABORA_REPLY_ALIGN * XERABORA_REPLY_ALIGN;

    if (want < XERABORA_REPLY_MIN)
        want = XERABORA_REPLY_MIN;
    if (want > cap)
        return len;

    memset(buf + len, ' ', want - len);
    return want;
}

static void send_reply(sock_t sock, char *buf, size_t len, size_t cap, const struct sockaddr_in *to)
{
    sendto(sock, buf, (int)pad_reply(buf, len, cap), 0, (const struct sockaddr *)to, sizeof(*to));
}

/* The console puts its own address in the request; the reply goes there,
   not to the datagram's source, which NAT may have rewritten. A request
   without a usable address is answered to its source. send_reply_both
   adds the source when the two differ. */
static void pick_target(struct sockaddr_in *to, const struct sockaddr_in *from, const char *ip, int port)
{
    unsigned long addr = (ip[0] != '\0') ? inet_addr(ip) : INADDR_NONE;

    *to = *from;
    if (port > 0 && port < 65536 && addr != INADDR_NONE && addr != 0) {
        memset(to, 0, sizeof(*to));
        to->sin_family = AF_INET;
        to->sin_port = htons((unsigned short)port);
        to->sin_addr.s_addr = (unsigned int)addr;
    }
}

/* Sends a reply to the address the console named and, when it differs,
   to the datagram's source as well. */
static void send_reply_both(sock_t sock, char *buf, size_t len, size_t cap,
                            const struct sockaddr_in *to, const struct sockaddr_in *from)
{
    send_reply(sock, buf, len, cap, to);
    if (to->sin_addr.s_addr != from->sin_addr.s_addr || to->sin_port != from->sin_port)
        send_reply(sock, buf, len, cap, from);
}

/* Watch list serialized for the console, cached by hash: the console
   repeats a request up to twelve times, and the RA server should be
   asked once. Written by the worker thread below, read by the receive
   loop only while no worker runs. */
static unsigned char g_serve[RA_SNAP_MAX_BYTES * 8];
static int g_serve_len = 0;
static int g_serve_level = 0;   /* the PS2_LEVEL_... the list was built for */
static char g_serve_hash[33] = "";
/* Length of the list alone; the patch tail is appended behind it on
   every request. g_serve_patches is the number of entries in the tail. */
static int g_serve_list_len = 0;
/* The set of the same game as the RA server sent it, for RAD1. */
static char *g_set = NULL;
static int g_set_len = 0;
static int g_serve_patches = 0;

/* The time until which the console is taking the watch list: set by an
   OK, cleared when the last chunk goes out. */
#define TRANSFER_HOLD_S 10
static time_t g_transfer_until = 0;

int console_transfer_active(void)
{
    if (g_transfer_until != 0 && time(NULL) >= g_transfer_until)
        g_transfer_until = 0;
    return g_transfer_until != 0;
}

/* The last hash that could not be served, and why. A definite answer
   (unknown game, set too big) holds until another hash fails; a server
   or network failure is forgotten after NEG_TRANSIENT_S seconds so the
   console's next check asks again. */
#define NEG_TRANSIENT_S 30
static char g_neg_hash[33] = "";
static char g_neg_reason[80] = "";
static time_t g_neg_until = 0; /* 0: no expiry */

static const char *neg_reason_for(const char *hash)
{
    if (strcmp(g_neg_hash, hash) != 0)
        return NULL;
    if (g_neg_until != 0 && time(NULL) >= g_neg_until) {
        g_neg_hash[0] = '\0';
        return NULL;
    }
    return g_neg_reason;
}

static void neg_remember(const char *hash, const char *reason, int transient)
{
    snprintf(g_neg_hash, sizeof(g_neg_hash), "%s", hash);
    snprintf(g_neg_reason, sizeof(g_neg_reason), "%s", reason);
    g_neg_until = transient ? time(NULL) + NEG_TRANSIENT_S : 0;
}

/* ---- Identification off the receive loop ----------------------------
   Loading a set is several server round trips, seconds for a big set.
   Done inline it held the UDP socket, the console's retries piled up
   behind it, and the console gave up. A worker thread does the load;
   the receive loop answers WAIT meanwhile and touches neither rc_client
   nor the watch list until the worker is collected. One job at a time. */
static struct
{
    volatile int state; /* 0 idle, 1 running, 2 finished, not collected */
    rc_client_t *client;
    char hash[33];
    int ok;
    int transient;
    char reason[80];
} g_ident;

static int set_is_empty(rc_client_t *client)
{
    rc_client_user_game_summary_t sum;

    rc_client_get_user_game_summary(client, &sum);
    return sum.num_core_achievements == 0;
}

static void set_drop(void)
{
    free(g_set);
    g_set = NULL;
    g_set_len = 0;
}

/* Takes its own copy of the set the RA server just sent. */
static void set_take(void)
{
    size_t n = 0;
    const char *raw = ra_set_raw(&n);

    if (raw == NULL || n == 0 || n > 0x7FFFFFFF)
        return;
    g_set = (char *)malloc(n);
    if (g_set == NULL)
        return;
    memcpy(g_set, raw, n);
    g_set_len = (int)n;
}

/* Runs on the worker thread. Everything it touches -- rc_client, the
   watch list, the serve buffer -- is left alone by the main thread
   while state is not 0. */
static void ident_run(void *arg)
{
    const char *hash = g_ident.hash;

    (void)arg;
    g_ident.ok = 0;
    g_ident.transient = 0;
    g_ident.reason[0] = '\0';
    g_serve_len = 0;
    g_serve_hash[0] = '\0';
    set_drop();
    ra_set_forget();

    ra_apply_mode(g_ident.client);
    if (!ra_load_game(g_ident.client, hash)) {
        int rc = ra_last_load_result();

        if (rc == RC_NO_GAME_LOADED) {
            snprintf(g_ident.reason, sizeof(g_ident.reason), "Unknown to RetroAchievements");
        } else {
            snprintf(g_ident.reason, sizeof(g_ident.reason),
                     "RetroAchievements did not answer: %s", rc_error_str(rc));
            g_ident.transient = 1;
        }
    } else if (set_is_empty(g_ident.client)) {
        /* The server answers a known game with no set for this dump
           with a placeholder titled "Unsupported Game Version (...)"
           and zero achievements. "No memory reads" would be true and
           useless; the player needs to hear "other dump". */
        const rc_client_game_t *game = rc_client_get_game_info(g_ident.client);

        if (game != NULL && game->title != NULL && strstr(game->title, "Unsupported Game Version") != NULL)
            snprintf(g_ident.reason, sizeof(g_ident.reason), "Wrong dump: the set is for another version of this game");
        else
            snprintf(g_ident.reason, sizeof(g_ident.reason), "No achievements for this image on RetroAchievements");
        log_warn("%s", g_ident.reason);
    } else if (!watchlist_build(g_ident.client)) {
        snprintf(g_ident.reason, sizeof(g_ident.reason), "%s", watchlist_last_error());
    } else {
        g_serve_len = watchlist_serialize(g_serve, sizeof(g_serve), hash);
        g_serve_level = watchlist_ps2_level();
        g_serve_list_len = g_serve_len;
        g_serve_patches = 0;
        if (g_serve_len == 0) {
            log_warn("watch list does not fit in the reply buffer");
            snprintf(g_ident.reason, sizeof(g_ident.reason), "Watch list too big for the reply buffer");
        } else {
            snprintf(g_serve_hash, sizeof(g_serve_hash), "%s", hash);
            set_take();
            log_info("watch list ready for the console: %d addresses, %d bytes", watchlist_count(), g_serve_len);
            g_ident.ok = 1;
        }
    }
    g_ident.state = 2;
}

void console_forget_set(void)
{
    g_serve_list_len = 0;
    g_serve_patches = 0;
    g_serve_len = 0;
    g_serve_hash[0] = '\0';
    set_drop();
}

int console_ident_busy(void)
{
    return g_ident.state != 0;
}

static int ident_start(rc_client_t *client, const char *hash)
{
    if (g_ident.state != 0)
        return 0;
    g_ident.client = client;
    snprintf(g_ident.hash, sizeof(g_ident.hash), "%s", hash);
    g_ident.state = 1;
    if (platform_thread_start(ident_run, NULL) != 0) {
        g_ident.state = 0;
        log_error("could not start the identification thread");
        return -1;
    }
    return 1;
}

int console_request_set(rc_client_t *client, const char *hash, const char **reason)
{
    const char *why;

    if (reason != NULL)
        *reason = "";
    if (g_ident.state != 0)
        return 0;
    if (strcmp(g_serve_hash, hash) == 0 && g_serve_len > 0)
        return 1;
    why = neg_reason_for(hash);
    if (why != NULL) {
        if (reason != NULL)
            *reason = why;
        return -1;
    }
    return ident_start(client, hash) >= 0 ? 0 : -1;
}

int console_ident_collect(char *hash, size_t hash_size, int *ok, char *reason, size_t reason_size)
{
    if (g_ident.state != 2)
        return 0;
    platform_thread_join();
    g_ident.state = 0;
    snprintf(hash, hash_size, "%s", g_ident.hash);
    *ok = g_ident.ok;
    snprintf(reason, reason_size, "%s", g_ident.reason);
    if (!g_ident.ok)
        neg_remember(g_ident.hash, g_ident.reason, g_ident.transient);
    return 1;
}

int console_serve(sock_t sock, const char *pkt, size_t len,
                  const struct sockaddr_in *from, rc_client_t *client)
{
    char hash[64], serial[32], ip[32], reply[XERABORA_CHUNK + 64];
    struct sockaddr_in to;
    int port = 0, idx = 0, n;

    (void)len;
    hash[0] = serial[0] = ip[0] = '\0';

    if (strncmp(pkt, "RAP1 ", 5) == 0) {
        if (sscanf(pkt + 5, "%31s %d", ip, &port) != 2)
            return 1;
        pick_target(&to, from, ip, port);
        /* The version shows on the console's link test. " changes": the
           client takes long snapshots as changed blocks ("RA1D"). */
        n = snprintf(reply, sizeof(reply), "RAO1 OK %s/%s changes", XERABORA_NAME, XERABORA_VERSION);
        send_reply_both(sock, reply, (size_t)n, sizeof(reply), &to, from);
        log_info("console found at %s:%d", ip, port);
        g_console = to;
        g_console_bcast = to;
        g_console_bcast.sin_addr.s_addr |= htonl(0xFF); /* /24 assumed */
        /* The unicast dies on the PC when Windows has the console's
           neighbor entry as Unreachable (it stopped answering ARP once
           the game booted). The broadcast copy needs no ARP. */
        send_reply(sock, reply, (size_t)n, sizeof(reply), &g_console_bcast);
        g_console_known = 1;
        g_console_sock = sock;
        return 2;
    }

    if (strncmp(pkt, "RAH1 ", 5) == 0 || strncmp(pkt, "RAK1 ", 5) == 0 ||
        strncmp(pkt, "RAK2 ", 5) == 0 || strncmp(pkt, "RAI1 ", 5) == 0 ||
        strncmp(pkt, "RAM1 ", 5) == 0 || strncmp(pkt, "RAL2 ", 5) == 0)
        console_learn(sock, from);

    /* "RAM1": the console sits in the loader's menu and listens for the
       gamepad and for a launch. Nothing to answer. */
    if (strncmp(pkt, "RAM1 ", 5) == 0) {
        games_console_in_menu();
        return 1;
    }

    /* "RAL2 <boot file> OK|NO <reason>": the answer to a launch. */
    if (strncmp(pkt, "RAL2 ", 5) == 0) {
        char text[160];
        size_t take = len - 5 < sizeof(text) - 1 ? len - 5 : sizeof(text) - 1;

        memcpy(text, pkt + 5, take);
        text[take] = '\0';
        text[strcspn(text, "\r\n")] = '\0';
        games_launch_answer(text);
        return 1;
    }

    /* "RAT1 <marks>": the EE Count register at eight steps of the
       game's start. Logged once a start, in ms from the first step. */
    if (strncmp(pkt, "RAT1 ", 5) == 0) {
        static char seen[65];
        /* Count runs at the EE clock, 294.912 MHz. */
        const unsigned long long per_ms = 294912;
        unsigned long ms[8] = {0};
        unsigned long long ticks = 0;
        unsigned prev = 0, mark;
        int i;

        if (len < 5 + 64 || memcmp(seen, pkt + 5, 64) == 0)
            return 1;
        memcpy(seen, pkt + 5, 64);
        for (i = 0; i < 8; i++) {
            char hex[9];

            memcpy(hex, pkt + 5 + i * 8, 8);
            hex[8] = '\0';
            mark = (unsigned)strtoul(hex, NULL, 16);
            if (i > 0)
                ticks += (unsigned)(mark - prev);
            prev = mark;
            ms[i] = (unsigned long)(ticks / per_ms);
        }
        log_info("start marks, ms from the ELF load: IOP ready %lu, memory wiped %lu, ELF loaded %lu, ELF entered %lu, "
                 "reset requested %lu, IOP back %lu, modules loaded %lu",
                 ms[1], ms[2], ms[3], ms[4], ms[5], ms[6], ms[7]);
        return 1;
    }

    if (strncmp(pkt, "RAI1 ", 5) == 0) {
        /* The running game's serial and the image hash its watch list
           was built for, once a second. */
        char game[16] = "", image[40] = "", mods[8] = "", proof[40] = "", version[32] = "";
        int got = sscanf(pkt + 5, "%15s %39s %7s %39s %31s", game, image, mods, proof, version);

        if (got >= 2) {
            int full = got == 5;
            static int fields;

            if (got != fields) {
                fields = got;
                log_detail("RAI1 with %d fields", got);
            }

            if (hardcore_console(game, image, full ? mods : NULL, full ? proof : NULL, full ? version : NULL))
                g_mode_dirty = 1;
            console_remember_game(game, image);
        }
        return 1;
    }

    if (strncmp(pkt, "RAH1 ", 5) == 0) {
        /* The console's ten-second heartbeat: what its receive side has
           seen since the game started. Zero datagrams while the client
           is sending names the broken link. */
        unsigned rx = 0, rau = 0, rab = 0;
        char mask[16] = "", done[4] = "";

        sscanf(pkt + 5, "%u %u %u %15s %3s", &rx, &rau, &rab, mask, done);
        log_info("console heartbeat: %u datagrams in, %u unlock notices, %u badge chunks, mask %s, badge done %s",
                 rx, rau, rab, mask, done);
        return 1;
    }

    if (strncmp(pkt, "RAK2 ", 5) == 0) {
        /* The console's word on the badge: where its EE buffer is and
           what the SIF DMA returned. Sent once, when the sixteenth
           chunk completes the picture. */
        char ee[16] = "", dma[16] = "";

        sscanf(pkt + 5, "%15s %15s", ee, dma);
        log_info("console assembled the badge (EE buffer %s, DMA %s)", ee, dma);
        return 1;
    }

    if (strncmp(pkt, "RAK1 ", 5) == 0) {
        /* The console's word on an unlock notice: which one, where its
           EE buffer is, and what the DMA returned. */
        unsigned seq = 0;
        char ee[16] = "", dma[16] = "";

        sscanf(pkt + 5, "%u %15s %15s", &seq, ee, dma);
        log_info("console acknowledged unlock notice %u (EE buffer %s, DMA %s)", seq, ee, dma);
        return 1;
    }

    if (strncmp(pkt, "RAQ1 ", 5) == 0) {
        unsigned int crc = 0, kinds = 0;
        int nodes = 0, ops = 0;
        int got = sscanf(pkt + 5, "%63s %31s %31s %d %x %x %d %d", hash, serial, ip, &port, &crc, &kinds, &nodes, &ops);

        if (got < 1 || !valid_hash(hash))
            return 1;
        pick_target(&to, from, ip, port);
        if (got >= 2)
            console_remember_game(serial, hash);
        /* The level of the console for the next list; not while a list
           is being built. */
        if (g_ident.state == 0)
            watchlist_set_ps2_level(nodes < RA_NODE_MAX ? PS2_LEVEL_OLD : ops ? PS2_LEVEL_OPS : PS2_LEVEL_CHAINS);

        if (g_ident.state != 0) {
            /* A load is in flight; the caches are the worker's until it
               is collected. WAIT keeps the console asking. */
            n = snprintf(reply, sizeof(reply), "RAA1 WAIT");
        } else if (strcmp(g_serve_hash, hash) == 0 && g_serve_len > 0 && g_serve_level == watchlist_ps2_level()) {
            /* The list in hand was built for a console of this level. */
            int chunks;
            char title[64] = "";
            unsigned total = 0, unlocked = 0, unsupported = 0;

            /* Rebuilds the patch tail from the checksum and the kinds
               in this request. */
            g_serve_len = patches_append(g_serve, g_serve_list_len, sizeof(g_serve),
                                         got >= 2 ? serial : "", got >= 5 ? crc : 0,
                                         got >= 6 && !hardcore_wanted() ? kinds : 0);
            g_serve_patches = (g_serve_len - g_serve_list_len) / 8;
            if (g_serve_patches > 0)
                g_serve_patches--;
            chunks = (g_serve_len + XERABORA_CHUNK - 1) / XERABORA_CHUNK;

            /* The counts and title are extras for the console's notice.
               The list size and chunk count come first, so older console
               builds that read only those two numbers still work; a
               console that also reads the three counts gets them, and
               one that reads just the first count (total) still works
               because it comes before unlocked and unsupported. */
            ra_game_summary(client, title, sizeof(title), &total, &unlocked, &unsupported);
            /* The title ends in a mark when patches are attached. */
            n = snprintf(reply, sizeof(reply), "RAA1 OK %d %d %u %u %u %s%s",
                         g_serve_len, chunks, total, unlocked, unsupported, title,
                         g_serve_patches > 0 ? " [patch]" : "");
            if (g_serve_patches > 0)
                log_info("console asked about %s: ready, %d bytes, patches of %d entries (checksum %08X, kinds %X)",
                         hash, g_serve_len, g_serve_patches, crc, kinds);
            else if (got >= 6 && kinds != 0)
                log_info("console asked about %s: ready, %d bytes, no patch of kinds %X for checksum %08X",
                         hash, g_serve_len, kinds, crc);
            else
                log_info("console asked about %s: ready, %d bytes", hash, g_serve_len);
            g_transfer_until = time(NULL) + TRANSFER_HOLD_S;
        } else if (neg_reason_for(hash) != NULL) {
            /* The reason rides behind NO: a console that reads it shows
               the sentence, an older one shows its own "does not know". */
            n = snprintf(reply, sizeof(reply), "RAA1 NO %s", g_neg_reason);
            log_info("console asked about %s: %s", hash, g_neg_reason);
        } else {
            /* Identification is a live server request and takes seconds.
               It runs on the worker; the console hears WAIT now and the
               answer on a later retry. */
            n = snprintf(reply, sizeof(reply), "RAA1 WAIT");
            if (ident_start(client, hash) > 0)
                log_info("console asked about %s: identifying", hash);
        }

        send_reply_both(sock, reply, (size_t)n, sizeof(reply), &to, from);
        return 1;
    }

    if (strncmp(pkt, "RAW1 ", 5) == 0) {
        /* Which kinds of patch there are for an executable: a line per
           kind, its number, its writes and its name. */
        unsigned int crc = 0;
        int entries[PATCH_KINDS], k, kinds;

        if (sscanf(pkt + 5, "%31s %x %31s %d", serial, &crc, ip, &port) < 2)
            return 1;
        pick_target(&to, from, ip, port);

        kinds = patches_kinds_for(serial, crc, entries);
        /* Hardcore on: no patches are sent. */
        if (hardcore_wanted()) {
            kinds = 0;
            memset(entries, 0, sizeof(entries));
        }
        n = snprintf(reply, sizeof(reply), "RAW1 OK %d%s", kinds, hardcore_wanted() ? " HARDCORE" : "");
        for (k = 0; k < PATCH_KINDS; k++)
            if (entries[k] > 0)
                n += snprintf(reply + n, sizeof(reply) - (size_t)n, "\n%d %d %s", k, entries[k], patches_kind_name(k));
        log_info("console asked for the patches of %s (checksum %08X): %d kinds", serial, crc, kinds);
        send_reply_both(sock, reply, (size_t)n, sizeof(reply), &to, from);
        return 1;
    }

    if (strncmp(pkt, "RAG1 ", 5) == 0) {
        int hdr, take;

        if (sscanf(pkt + 5, "%63s %d %31s %d", hash, &idx, ip, &port) < 2 || !valid_hash(hash))
            return 1;
        pick_target(&to, from, ip, port);

        /* Chunks come from the cache alone: the console asks for them
           only after an OK, which named this hash. */
        if (g_ident.state != 0 || strcmp(g_serve_hash, hash) != 0 || g_serve_len == 0 ||
            idx < 0 || idx * XERABORA_CHUNK >= g_serve_len)
            return 1;

        take = g_serve_len - idx * XERABORA_CHUNK;
        if (take > XERABORA_CHUNK)
            take = XERABORA_CHUNK;

        hdr = snprintf(reply, sizeof(reply), "RAC1 %d %d ", idx, take);
        memcpy(reply + hdr, &g_serve[idx * XERABORA_CHUNK], (size_t)take);
        send_reply_both(sock, reply, (size_t)hdr + (size_t)take, sizeof(reply), &to, from);
        if (idx * XERABORA_CHUNK + take >= g_serve_len)
            g_transfer_until = 0;
        return 1;
    }

    if (strncmp(pkt, "RAD1 ", 5) == 0) {
        int hdr, take;

        if (sscanf(pkt + 5, "%63s %d %31s %d", hash, &idx, ip, &port) < 2 || !valid_hash(hash))
            return 1;
        pick_target(&to, from, ip, port);

        /* Answers only for the game the watch list is served for. */
        if (g_ident.state != 0 || strcmp(g_serve_hash, hash) != 0 || g_set_len == 0 ||
            idx < 0 || idx > (g_set_len - 1) / XERABORA_CHUNK)
            return 1;

        take = g_set_len - idx * XERABORA_CHUNK;
        if (take > XERABORA_CHUNK)
            take = XERABORA_CHUNK;

        hdr = snprintf(reply, sizeof(reply), "RAE1 %d %d %d ", idx, take, g_set_len);
        memcpy(reply + hdr, &g_set[idx * XERABORA_CHUNK], (size_t)take);
        send_reply_both(sock, reply, (size_t)hdr + (size_t)take, sizeof(reply), &to, from);
        if (idx == 0)
            log_info("the set of this game goes to the agent: %d bytes", g_set_len);
        return 1;
    }

    return 0;
}

/* ---- Unlock notice ------------------------------------------------------ */

void console_learn(sock_t sock, const struct sockaddr_in *from)
{
    if (g_console_known && g_console.sin_addr.s_addr == from->sin_addr.s_addr &&
        g_console.sin_port == from->sin_port)
        return;
    g_console = *from;
    g_console_bcast = *from;
    g_console_bcast.sin_addr.s_addr |= htonl(0xFF); /* /24 assumed */
    g_console_known = 1;
    g_console_sock = sock;
    log_info("console at %s:%d, learned from its own packets",
             inet_ntoa(from->sin_addr), ntohs(from->sin_port));
}

int console_known(void)
{
    return g_console_known && g_console_sock != SOCK_INVALID;
}

int console_send_text(const char *text)
{
    char msg[320];
    size_t n = strlen(text);

    if (!console_known() || n >= sizeof(msg))
        return 0;
    memcpy(msg, text, n + 1);
    send_reply(g_console_sock, msg, n, sizeof(msg), &g_console);
    send_reply(g_console_sock, msg, n, sizeof(msg), &g_console_bcast);
    return 1;
}

int console_send_reset(void)
{
    /* The console takes a message as "<tag> <argument>" and drops one
       shorter than five bytes, so the tag travels with an argument it
       does not read. */
    char msg[] = "RAR1 0";

    if (!g_console_known || g_console_sock == SOCK_INVALID) {
        log_warn("no console address yet, nothing to reset");
        return 0;
    }

    send_reply(g_console_sock, msg, sizeof(msg) - 1, sizeof(msg), &g_console);
    send_reply(g_console_sock, msg, sizeof(msg) - 1, sizeof(msg), &g_console_bcast);
    log_info("reset sent to the console");
    return 1;
}

/* Sends "RAF1": the console answers with a whole snapshot instead of
   waiting up to a second for the next one. */
void console_send_whole(void)
{
    console_send_text("RAF1 0");
}

/* Rebuilds the list at each console level until its snapshot size
   equals bytes, the size the console sends. Keeps that list and returns
   1; returns 0 and restores the list when no level fits. */
int console_refit(rc_client_t *client, unsigned int bytes)
{
    int was = watchlist_ps2_level(), level, bad;

    if (g_ident.state != 0 || g_serve_len == 0)
        return 0;
    bad = watchlist_unreadable(NULL, NULL, 0);
    for (level = PS2_LEVEL_OPS; level >= PS2_LEVEL_OLD; level--) {
        if (level == was)
            continue;
        watchlist_set_ps2_level(level);
        if (watchlist_build(client) && (unsigned int)watchlist_snapshot_bytes() == bytes)
            break;
    }
    if (level < PS2_LEVEL_OLD) {
        watchlist_set_ps2_level(was);
        watchlist_build(client);
        return 0;
    }
    g_serve_list_len = g_serve_len = watchlist_serialize(g_serve, sizeof(g_serve), g_serve_hash);
    g_serve_patches = 0;
    g_serve_level = level;
    if (watchlist_unreadable(NULL, NULL, 0) > bad)
        log_warn("the console has an older list for this game. Run 'RA: check game support' again: "
                 "more achievements can unlock (%d)", watchlist_unreadable(NULL, NULL, 0) - bad);
    return 1;
}

/* ---- Network gamepad: "RAJ1 <seq> <buttons> <lx ly rx ry>", every field
   fixed-width hex so the IOP parses it by offset. */
int console_send_pad(unsigned seq, unsigned buttons, const unsigned char axes[4])
{
    char msg[64];
    int n;

    if (!g_console_known || g_console_sock == SOCK_INVALID)
        return 0;

    n = snprintf(msg, sizeof(msg), "RAJ1 %08x %04x %02x%02x%02x%02x", seq, buttons & 0xFFFFu,
                 axes[0], axes[1], axes[2], axes[3]);
    send_reply(g_console_sock, msg, (size_t)n, sizeof(msg), &g_console);
    send_reply(g_console_sock, msg, (size_t)n, sizeof(msg), &g_console_bcast);
    return 1;
}

static int g_notice = 1;

void console_set_notice(int on)
{
    g_notice = on ? 1 : 0;
}

int console_notice(void)
{
    return g_notice;
}

int console_notify_unlock(unsigned id, unsigned points)
{
    char msg[64];
    int n;

    if (!g_notice) {
        log_info("unlock notice kept off the TV by the setting");
        return 0;
    }
    if (!g_console_known || g_console_sock == SOCK_INVALID) {
        log_warn("no console address yet, the unlock notice stays here");
        return 0;
    }

    n = snprintf(msg, sizeof(msg), "RAU1 %u %u", id, points);
    send_reply(g_console_sock, msg, (size_t)n, sizeof(msg), &g_console);
    send_reply(g_console_sock, msg, (size_t)n, sizeof(msg), &g_console_bcast);
    return 1;
}

/* ---- Badge push: one 512-byte slice per datagram behind an 11-byte fixed-
   width header ("RAB1 03 16 "), so the IOP parses two digit fields. Lab
   feature. */
int console_send_badge_chunk(const unsigned char *px, int idx)
{
    char msg[16 + XERABORA_BADGE_CHUNK];
    int n;

    if (!g_console_known || g_console_sock == SOCK_INVALID)
        return 0;
    if (idx < 0 || idx >= XERABORA_BADGE_CHUNKS)
        return 0;

    n = snprintf(msg, sizeof(msg), "RAB1 %02d %02d ", idx, XERABORA_BADGE_CHUNKS);
    memcpy(msg + n, px + (size_t)idx * XERABORA_BADGE_CHUNK, XERABORA_BADGE_CHUNK);
    /* Not send_reply: padding would put garbage behind the pixels. */
    sendto(g_console_sock, msg, n + XERABORA_BADGE_CHUNK, 0,
           (const struct sockaddr *)&g_console, sizeof(g_console));
    sendto(g_console_sock, msg, n + XERABORA_BADGE_CHUNK, 0,
           (const struct sockaddr *)&g_console_bcast, sizeof(g_console_bcast));
    return 1;
}
