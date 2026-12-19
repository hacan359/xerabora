#include "udpfs.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "platform.h"

#ifdef _WIN32
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#else
#define fseek64 fseeko
#define ftell64 ftello
#endif

#include "log.h"

#define UDPFS_PORT     0xF5F6
#define SVC_UDPFS      0xF5F5
#define PT_DISCOVERY   0
#define PT_INFORM      1
#define PT_DATA        2
#define DF_ACK         1
#define DF_FIN         2
#define MAX_PAYLOAD    1408
#define SEND_WINDOW    8  /* packets ahead of the last confirmed one, by default */
#define WINDOW_MAX     60
#define ACK_WAIT_MS    100
#define ACK_TRIES      20
#define MAX_HANDLES    16
#define MAX_READ       (64 * 1024)
#define SECTOR         512
#define TX_KEEP        64 /* sent packets kept for a resend, more than WINDOW_MAX */

#define MSG_OPEN_REQ      0x10
#define MSG_OPEN_REPLY    0x11
#define MSG_CLOSE_REQ     0x12
#define MSG_CLOSE_REPLY   0x13
#define MSG_READ_REQ      0x14
#define MSG_LSEEK_REQ     0x1A
#define MSG_LSEEK_REPLY   0x1B
#define MSG_DREAD_REQ     0x1C
#define MSG_DREAD_REPLY   0x1D
#define MSG_GETSTAT_REQ   0x1E
#define MSG_GETSTAT_REPLY 0x1F
#define MSG_RESULT_REPLY  0x26
#define MSG_BREAD_REQ     0x28

#define FIO_S_IFREG 0x2000
#define FIO_S_IFDIR 0x1000

/* The console's errno values. */
#define E_NOENT  2
#define E_IO     5
#define E_BADF   9
#define E_ACCES  13
#define E_INVAL  22
#define E_MFILE  24

struct handle
{
    FILE *f;
    char **names; /* a directory: its entries */
    int count, next;
    int pinned;   /* opened by the client for a launch: kept across a new session */
    char path[600];
};

struct sent
{
    unsigned seq;
    int len;
    unsigned char b[6 + MAX_PAYLOAD + 32];
};

static char g_root[512];
static sock_t g_disc = SOCK_INVALID, g_data = SOCK_INVALID;
static struct sockaddr_in g_peer;
static unsigned g_tx_seq, g_tx_acked, g_rx_expected;
static struct sent g_sent[TX_KEEP];
static volatile int g_window = SEND_WINDOW;
static volatile int g_flush;
static int g_sent_count;
static struct handle g_handle[MAX_HANDLES];
static unsigned char g_file[MAX_READ];

static unsigned long long g_bytes;
static unsigned g_reads, g_resent;
/* Why packets went again: a NACK from the console, or no ACK in time;
   and replies given up on. For the periodic line in the log. */
static unsigned g_nacks, g_timeouts, g_failed;
/* Read timing: the time inside replies, and the pauses of the console
   between a reply and its next request when they are under CHAIN_US. */
#define CHAIN_US 20000
static unsigned long long g_reply_us, g_chain_us, g_reply_end;
static unsigned g_chained;
/* One session, from a discovery to the next: when it began, its first
   request and last reply, and the disc sectors of both. */
static unsigned long long g_sess_start, g_sess_first, g_sess_last;
static unsigned long g_sess_first_lsn, g_sess_last_lsn;
static unsigned g_sess_reads;
static struct platform_lock g_lock;
static int g_lock_ready;

static void lock_ready(void)
{
    if (!g_lock_ready) {
        platform_lock_init(&g_lock);
        g_lock_ready = 1;
    }
}

void udpfs_set_root(const char *dir)
{
    size_t n;

    lock_ready();
    platform_lock(&g_lock);
    snprintf(g_root, sizeof(g_root), "%s", dir != NULL ? dir : "");
    n = strlen(g_root);
    while (n > 0 && (g_root[n - 1] == '/' || g_root[n - 1] == '\\'))
        g_root[--n] = '\0';
    platform_unlock(&g_lock);
}

const char *udpfs_root(void)
{
    return g_root;
}

void udpfs_stats(unsigned long long *bytes, unsigned *reads, unsigned *resent)
{
    *bytes = g_bytes;
    *reads = g_reads;
    *resent = g_resent;
}

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, uint32_t v)
{
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* ---- UDPRDMA --------------------------------------------------------- */

static void raw_send(const unsigned char *b, int len)
{
    sendto(g_data, (const char *)b, len, 0, (const struct sockaddr *)&g_peer, sizeof(g_peer));
}

static void data_header(unsigned char *b, unsigned seq, unsigned ack, unsigned flags, unsigned hdr_words, unsigned bytes)
{
    put16(b, PT_DATA | ((seq & 0xFFF) << 4));
    put32(b + 2, (ack & 0xFFF) | ((flags & 3) << 12) | ((hdr_words & 15) << 14) | ((uint32_t)(bytes & 0x3FFF) << 18));
}

static void send_ack(int ack)
{
    unsigned char b[6];

    data_header(b, g_tx_seq, ack ? g_rx_expected - 1 : g_rx_expected, ack ? DF_ACK : 0, 0, 0);
    raw_send(b, 6);
}

/* Drops the kept packets the console has confirmed up to ack. */
static void confirm(unsigned ack)
{
    int i, n = 0;

    g_tx_acked = ack & 0xFFF;
    for (i = 0; i < g_sent_count; i++) {
        if (((g_sent[i].seq - ack - 1) & 0xFFF) < 2048) {
            if (n != i)
                g_sent[n] = g_sent[i];
            n++;
        }
    }
    g_sent_count = n;
}

static void resend_from(unsigned seq)
{
    int i;

    for (i = 0; i < g_sent_count; i++) {
        if (((g_sent[i].seq - seq) & 0xFFF) < 2048) {
            raw_send(g_sent[i].b, g_sent[i].len);
            g_resent++;
        }
    }
}

/* Sends one data packet and keeps it until it is confirmed. */
static void send_packet(const unsigned char *hdr, int hdr_len, const unsigned char *data, int data_len, int fin)
{
    struct sent *s;
    int padded = (data_len + 3) & ~3;

    if (g_sent_count >= TX_KEEP) {
        memmove(&g_sent[0], &g_sent[1], sizeof(g_sent[0]) * (TX_KEEP - 1));
        g_sent_count = TX_KEEP - 1;
    }
    s = &g_sent[g_sent_count++];
    s->seq = g_tx_seq;
    data_header(s->b, g_tx_seq, g_rx_expected - 1, DF_ACK | (fin ? DF_FIN : 0), (unsigned)hdr_len / 4, (unsigned)padded);
    if (hdr_len > 0)
        memcpy(s->b + 6, hdr, (size_t)hdr_len);
    memset(s->b + 6 + hdr_len, 0, (size_t)padded);
    if (data_len > 0)
        memcpy(s->b + 6 + hdr_len, data, (size_t)data_len);
    s->len = 6 + hdr_len + padded;
    raw_send(s->b, s->len);
    g_tx_seq = (g_tx_seq + 1) & 0xFFF;
}

/* Takes acknowledgements for up to timeout_ms. Returns 1 once the
   console confirmed want, 0 on a timeout. A NACK resends at once. */
static int wait_ack(unsigned want, int timeout_ms)
{
    unsigned char b[2048];

    while (platform_wait_readable(g_data, timeout_ms) > 0) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = (int)recvfrom(g_data, (char *)b, sizeof(b), 0, (struct sockaddr *)&from, &fl);
        uint32_t d;

        if (n < 6 || (b[0] & 15) != PT_DATA)
            continue;
        d = get32(b + 2);
        if ((d >> 14) != 0)
            continue; /* a request; the console sends none during a transfer */
        if ((d >> 12) & DF_ACK) {
            confirm(d & 0xFFF);
            if (((want - (d & 0xFFF)) & 0xFFF) == 0)
                return 1;
            if (want == 0x1000)
                return 1;
        } else {
            g_nacks++;
            resend_from(d & 0xFFF);
        }
    }
    return 0;
}

static int in_flight(void)
{
    return (int)((g_tx_seq - g_tx_acked - 1) & 0xFFF);
}

/* Sends a reply: an optional header in the first packet, then data in
   chunks sized for the console's DMA, inside the send window. Returns
   0 once the console confirmed the last packet. */
static int send_reply(const unsigned char *hdr, int hdr_len, const unsigned char *data, int len)
{
    static const int chunk[3] = {1024, 1280, 1408};
    int best = 1408, best_n = (len + 1407) / 1408, i, off = 0, tries;
    unsigned fin;

    for (i = 0; i < 2; i++) {
        if ((len + chunk[i] - 1) / chunk[i] <= best_n) {
            best = chunk[i];
            break;
        }
    }

    g_sent_count = 0;
    do {
        int room = off == 0 && hdr_len > 0 && best > MAX_PAYLOAD - hdr_len ? MAX_PAYLOAD - hdr_len : best;
        int take = len - off < room ? len - off : room;

        for (tries = 0; in_flight() >= g_window; tries++) {
            unsigned before = g_tx_acked;

            if (!wait_ack(0x1000, ACK_WAIT_MS) && g_sent_count > 0) {
                g_timeouts++;
                resend_from(g_sent[0].seq);
            }
            if (g_tx_acked != before)
                tries = 0;
            else if (tries >= ACK_TRIES) {
                g_failed++;
                return -1;
            }
        }
        send_packet(off == 0 ? hdr : NULL, off == 0 ? hdr_len : 0, data + off, take, off + take >= len);
        off += take;
    } while (off < len);

    fin = (g_tx_seq - 1) & 0xFFF;
    for (tries = 0; tries < ACK_TRIES; tries++) {
        if (wait_ack(fin, ACK_WAIT_MS))
            return 0;
        if (g_sent_count == 0)
            return 0;
        g_timeouts++;
        resend_from(g_sent[0].seq);
    }
    g_failed++;
    return -1;
}

static void send_message(const unsigned char *msg, int len)
{
    send_reply(NULL, 0, msg, len);
}

static void send_result(int result, const unsigned char *data, int len)
{
    unsigned char h[8] = {MSG_RESULT_REPLY, 0, 0, 0};

    put32(h + 4, (uint32_t)result);
    send_reply(h, 8, data, len);
}

/* ---- Files ----------------------------------------------------------- */

/* Joins the folder and a console path. Returns 0 for a path that
   leaves the folder. */
static int resolve(const char *path, char *out, size_t size)
{
    const char *p = path;

    if (g_root[0] == '\0' || strstr(path, "..") != NULL || strchr(path, ':') != NULL)
        return 0;
    while (*p == '/' || *p == '\\')
        p++;
    snprintf(out, size, "%s/%s", g_root, p);
    for (; *out != '\0'; out++)
        if (*out == '\\')
            *out = '/';
    return 1;
}

/* Fills mode and size for a path. Returns 0 when it is not there. */
static int stat_path(const char *path, uint32_t *mode, uint64_t *size)
{
    int is_dir = 0;
    unsigned long long bytes = 0;

    if (!platform_stat(path, &is_dir, &bytes, NULL))
        return 0;
    *mode = is_dir ? FIO_S_IFDIR : FIO_S_IFREG;
    *size = (uint64_t)bytes;
    return 1;
}

static void free_handle(struct handle *h)
{
    int i;

    if (h->f != NULL)
        fclose(h->f);
    for (i = 0; i < h->count; i++)
        free(h->names[i]);
    free(h->names);
    memset(h, 0, sizeof(*h));
}

/* Closes what the console opened; a pinned image stays open. */
static void close_all(void)
{
    int i;

    for (i = 0; i < MAX_HANDLES; i++)
        if (!g_handle[i].pinned)
            free_handle(&g_handle[i]);
}

static void add_name(struct handle *h, const char *name)
{
    char **grown;

    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return;
    grown = realloc(h->names, sizeof(char *) * (size_t)(h->count + 1));
    if (grown == NULL)
        return;
    h->names = grown;
    h->names[h->count] = malloc(strlen(name) + 1);
    if (h->names[h->count] != NULL)
        strcpy(h->names[h->count++], name);
}

static void add_entry(const char *name, void *arg)
{
    add_name((struct handle *)arg, name);
}

static int list_dir(struct handle *h)
{
    return platform_list_dir(h->path, add_entry, h);
}

static struct handle *handle_at(int32_t id)
{
    if (id < 1 || id > MAX_HANDLES)
        return NULL;
    return g_handle[id - 1].path[0] != '\0' ? &g_handle[id - 1] : NULL;
}

static void put_stat(unsigned char *p, uint32_t mode, uint64_t size)
{
    put32(p, mode);
    put32(p + 4, (uint32_t)size);
    put32(p + 8, (uint32_t)(size >> 32));
}

static void on_open(const unsigned char *m, int len)
{
    unsigned char r[36] = {MSG_OPEN_REPLY};
    char path[600];
    uint32_t mode = 0;
    uint64_t size = 0;
    int32_t id = -E_INVAL;
    int i, is_dir = len >= 8 ? m[1] : 0, writes = len >= 8 ? (m[2] | (m[3] << 8)) & 0x0602 : 0;

    if (len > 8 && memchr(m + 8, 0, (size_t)(len - 8)) != NULL) {
        if (!resolve((const char *)m + 8, path, sizeof(path)) || writes) {
            id = -E_ACCES;
        } else if (!stat_path(path, &mode, &size) || (mode == FIO_S_IFDIR) != (is_dir != 0)) {
            id = -E_NOENT;
        } else {
            id = -E_MFILE;
            for (i = 0; i < MAX_HANDLES && id < 0; i++) {
                struct handle *h = &g_handle[i];

                if (h->path[0] != '\0')
                    continue;
                snprintf(h->path, sizeof(h->path), "%s", path);
                h->pinned = 0;
                if (is_dir ? list_dir(h) : (h->f = platform_fopen(path, "rb")) != NULL) {
                    id = i + 1;
                    log_info("udpfs: the console opened %s", (const char *)m + 8);
                } else {
                    free_handle(h);
                    id = -E_IO;
                    break;
                }
            }
        }
    }

    put32(r + 4, (uint32_t)id);
    put_stat(r + 8, mode, size);
    send_message(r, sizeof(r));
}

static void on_close(const unsigned char *m, int len)
{
    unsigned char r[8] = {MSG_CLOSE_REPLY};
    struct handle *h = len >= 8 ? handle_at((int32_t)get32(m + 4)) : NULL;

    if (h != NULL && !h->pinned)
        free_handle(h);
    put32(r + 4, (uint32_t)(h != NULL ? 0 : -E_BADF));
    send_message(r, sizeof(r));
}

static void on_read(const unsigned char *m, int len, int blocks)
{
    struct handle *h = len >= 12 ? handle_at((int32_t)get32(m + 4)) : NULL;
    unsigned long long started;
    unsigned long lsn = 0;
    size_t want, got;

    if (h == NULL || h->f == NULL || (blocks && len < 16)) {
        send_result(-E_BADF, NULL, 0);
        return;
    }
    if (blocks) {
        uint64_t sector = (uint64_t)get32(m + 8) | ((uint64_t)get32(m + 12) << 32);

        want = (size_t)(m[2] | (m[3] << 8)) * SECTOR;
        lsn = (unsigned long)(sector * SECTOR / 2048);
        if (want > MAX_READ || fseek64(h->f, (long long)(sector * SECTOR), SEEK_SET) != 0) {
            send_result(-E_INVAL, NULL, 0);
            return;
        }
    } else {
        want = get32(m + 8);
        if (want > MAX_READ)
            want = MAX_READ;
    }
    started = platform_usec();
    if (g_reply_end != 0 && started - g_reply_end < CHAIN_US) {
        g_chain_us += started - g_reply_end;
        g_chained++;
    }
    got = fread(g_file, 1, want, h->f);
    g_bytes += got;
    g_reads++;
    send_result((int)got, g_file, (int)got);
    g_reply_end = platform_usec();
    g_reply_us += g_reply_end - started;
    if (g_sess_reads++ == 0) {
        g_sess_first = started;
        g_sess_first_lsn = lsn;
    }
    g_sess_last = g_reply_end;
    g_sess_last_lsn = lsn;
}

/* One line for the session so far: its length, and where its first
   request and last reply fall in it. */
static void log_session(void)
{
    unsigned long long now = platform_usec();

    if (g_sess_start == 0)
        return;
    if (g_sess_reads == 0) {
        log_info("udpfs: session of %lu ms, no requests", (unsigned long)((now - g_sess_start) / 1000));
        return;
    }
    log_info("udpfs: session of %lu ms, %u requests: the first %lu ms in at sector %lu, the last reply %lu ms in at sector %lu",
             (unsigned long)((now - g_sess_start) / 1000), g_sess_reads,
             (unsigned long)((g_sess_first - g_sess_start) / 1000), g_sess_first_lsn,
             (unsigned long)((g_sess_last - g_sess_start) / 1000), g_sess_last_lsn);
}

static void on_lseek(const unsigned char *m, int len)
{
    unsigned char r[12] = {MSG_LSEEK_REPLY};
    struct handle *h = len >= 16 ? handle_at((int32_t)get32(m + 4)) : NULL;
    long long pos = -E_BADF;

    if (h != NULL && h->f != NULL) {
        long long off = (long long)((uint64_t)get32(m + 8) | ((uint64_t)get32(m + 12) << 32));

        pos = fseek64(h->f, off, m[1] == 1 ? SEEK_CUR : m[1] == 2 ? SEEK_END : SEEK_SET) == 0 ? ftell64(h->f) : -E_INVAL;
    }
    put32(r + 4, (uint32_t)pos);
    put32(r + 8, (uint32_t)((uint64_t)pos >> 32));
    send_message(r, sizeof(r));
}

static void on_dread(const unsigned char *m, int len)
{
    unsigned char r[48 + 260] = {MSG_DREAD_REPLY};
    struct handle *h = len >= 8 ? handle_at((int32_t)get32(m + 4)) : NULL;
    int size = 48, result = -E_BADF;

    if (h != NULL && h->f == NULL) {
        result = 0;
        if (h->next < h->count) {
            const char *name = h->names[h->next++];
            char path[900];
            uint32_t mode = FIO_S_IFREG;
            uint64_t bytes = 0;
            size_t n = strlen(name);

            if (n > 255)
                n = 255;
            snprintf(path, sizeof(path), "%s/%s", h->path, name);
            stat_path(path, &mode, &bytes);
            put16(r + 2, (unsigned)n);
            put32(r + 8, mode);
            put32(r + 16, (uint32_t)bytes);
            put32(r + 20, (uint32_t)(bytes >> 32));
            memcpy(r + 48, name, n);
            size = 48 + (int)((n + 1 + 3) & ~(size_t)3);
            result = 1;
        }
    }
    put32(r + 4, (uint32_t)result);
    send_message(r, size);
}

static void on_getstat(const unsigned char *m, int len)
{
    unsigned char r[48] = {MSG_GETSTAT_REPLY};
    char path[600];
    uint32_t mode = 0;
    uint64_t size = 0;
    int result = -E_NOENT;

    if (len > 4 && memchr(m + 4, 0, (size_t)(len - 4)) != NULL && m[4] != '\0' &&
        resolve((const char *)m + 4, path, sizeof(path)) && stat_path(path, &mode, &size))
        result = 0;
    put32(r + 4, (uint32_t)result);
    put32(r + 8, mode);
    put32(r + 16, (uint32_t)size);
    put32(r + 20, (uint32_t)(size >> 32));
    send_message(r, sizeof(r));
}

/* ---- The loop -------------------------------------------------------- */

static void on_data(const unsigned char *b, int n)
{
    uint32_t d = get32(b + 2);
    unsigned seq = (unsigned)(b[0] | (b[1] << 8)) >> 4;
    int hdr = (int)((d >> 14) & 15) * 4, len = hdr + (int)(d >> 18);
    const unsigned char *m = b + 6;

    if (len > n - 6)
        return;
    if ((d >> 12) & DF_ACK)
        confirm(d & 0xFFF);
    if (len == 0) {
        if (!((d >> 12) & DF_ACK))
            resend_from(d & 0xFFF);
        return;
    }

    if (seq != g_rx_expected) {
        if (seq == ((g_rx_expected - 1) & 0xFFF)) {
            /* The request again: its answer was lost on the way. */
            send_ack(1);
            if (g_sent_count > 0)
                resend_from(g_sent[0].seq);
            return;
        }
        if (seq != 0) {
            send_ack(0);
            return;
        }
        /* The console started over. */
        g_tx_seq = g_tx_acked = 0;
        g_sent_count = 0;
        g_rx_expected = 0;
    }
    g_rx_expected = (g_rx_expected + 1) & 0xFFF;
    send_ack(1);

    switch (m[0]) {
        case MSG_OPEN_REQ:
            on_open(m, len);
            break;
        case MSG_CLOSE_REQ:
            on_close(m, len);
            break;
        case MSG_READ_REQ:
            on_read(m, len, 0);
            break;
        case MSG_BREAD_REQ:
            on_read(m, len, 1);
            break;
        case MSG_LSEEK_REQ:
            on_lseek(m, len);
            break;
        case MSG_DREAD_REQ:
            on_dread(m, len);
            break;
        case MSG_GETSTAT_REQ:
            on_getstat(m, len);
            break;
        default: {
            /* Writes and the rest: the folder is read only. */
            unsigned char r[8] = {MSG_RESULT_REPLY};

            put32(r + 4, (uint32_t)-E_ACCES);
            send_message(r, sizeof(r));
        }
    }
}

/* Once a minute during transfers, and at once when the console starts a
   new session: throughput, what went again, and where the time went. */
static void log_period(int now_too)
{
    static time_t last;
    static unsigned long long bytes0, reply0, chain0;
    static unsigned reads0, resent0, nacks0, timeouts0, failed0, chained0;
    time_t now = time(NULL);

    if (last == 0)
        last = now;
    if (!now_too && now - last < 60)
        return;
    if (g_reads != reads0) {
        unsigned reads = g_reads - reads0, chained = g_chained - chained0;

        log_info("udpfs: %lu KB/s, %u requests, %u packets resent (%u NACK, %u timeout), %u replies failed, window %d",
                 (unsigned long)((g_bytes - bytes0) / 1024 / (unsigned long long)(now > last ? now - last : 1)), reads,
                 g_resent - resent0, g_nacks - nacks0, g_timeouts - timeouts0, g_failed - failed0, g_window);
        log_info("udpfs: %lu KB in %lu ms of replies, %lu us a reply; %u requests came within %d ms of a reply, %lu us after it",
                 (unsigned long)((g_bytes - bytes0) / 1024), (unsigned long)((g_reply_us - reply0) / 1000),
                 (unsigned long)((g_reply_us - reply0) / reads), chained, CHAIN_US / 1000,
                 (unsigned long)(chained > 0 ? (g_chain_us - chain0) / chained : 0));
    }
    last = now;
    reply0 = g_reply_us;
    chain0 = g_chain_us;
    chained0 = g_chained;
    bytes0 = g_bytes;
    reads0 = g_reads;
    resent0 = g_resent;
    nacks0 = g_nacks;
    timeouts0 = g_timeouts;
    failed0 = g_failed;
}

static void serve(void *arg)
{
    unsigned char b[2048];

    (void)arg;
    for (;;) {
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n, flush = g_flush;

        g_flush = 0;
        if (flush)
            log_session();
        log_period(flush);

        if (platform_wait_readable2(g_disc, g_data, 1000) <= 0)
            continue;

        platform_lock(&g_lock);
        if (platform_wait_readable(g_disc, 0) > 0) {
            n = (int)recvfrom(g_disc, (char *)b, sizeof(b), 0, (struct sockaddr *)&from, &fl);
            if (n >= 6 && (b[0] & 15) == PT_DISCOVERY && (b[2] | (b[3] << 8)) == SVC_UDPFS) {
                struct sockaddr_in own;
                socklen_t ol = sizeof(own);
                unsigned char r[6];

                /* A new console, or the same one after a restart. */
                log_session();
                log_period(1);
                g_sess_start = platform_usec();
                g_sess_reads = 0;
                g_reply_end = 0;
                g_peer = from;
                g_tx_seq = g_tx_acked = 0;
                g_rx_expected = 0;
                g_sent_count = 0;
                close_all();
                memset(&own, 0, sizeof(own));
                getsockname(g_data, (struct sockaddr *)&own, &ol);
                put16(r, PT_INFORM | (1 << 4));
                put16(r + 2, SVC_UDPFS);
                put16(r + 4, ntohs(own.sin_port));
                raw_send(r, 6);
                log_info("udpfs: console at %s", inet_ntoa(from.sin_addr));
            }
        }

        if (platform_wait_readable(g_data, 0) > 0) {
            fl = sizeof(from);
            n = (int)recvfrom(g_data, (char *)b, sizeof(b), 0, (struct sockaddr *)&from, &fl);
            if (n >= 6 && (b[0] & 15) == PT_DATA && from.sin_addr.s_addr == g_peer.sin_addr.s_addr) {
                g_peer = from;
                on_data(b, n);
            }
        }
        platform_unlock(&g_lock);
    }
}

static sock_t bound(int port)
{
    sock_t s = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    int on = 1;

    if (s == SOCK_INVALID)
        return SOCK_INVALID;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
        sock_close(s);
        return SOCK_INVALID;
    }
    return s;
}

int udpfs_pin(const char *rel, unsigned long long *size)
{
    char path[600];
    uint32_t mode = 0;
    uint64_t bytes = 0;
    int i, id = -1;

    lock_ready();
    platform_lock(&g_lock);
    for (i = 0; i < MAX_HANDLES; i++)
        if (g_handle[i].pinned)
            free_handle(&g_handle[i]);
    if (g_root[0] != '\0' && resolve(rel, path, sizeof(path)) && stat_path(path, &mode, &bytes) &&
        mode == FIO_S_IFREG) {
        for (i = 0; i < MAX_HANDLES && id < 0; i++) {
            struct handle *h = &g_handle[i];

            if (h->path[0] != '\0')
                continue;
            h->f = platform_fopen(path, "rb");
            if (h->f == NULL)
                break;
            snprintf(h->path, sizeof(h->path), "%s", path);
            h->pinned = 1;
            id = i + 1;
        }
    }
    platform_unlock(&g_lock);
    if (size != NULL)
        *size = bytes;
    if (id > 0)
        log_info("udpfs: %s is open for the console as handle %d", rel, id);
    else
        log_warn("udpfs: could not open %s for the console", rel);
    return id;
}

void udpfs_set_window(int n)
{
    g_window = n < 1 ? 1 : n > WINDOW_MAX ? WINDOW_MAX : n;
    log_info("udpfs: send window %d packets", g_window);
}

void udpfs_flush_stats(void)
{
    g_flush = 1;
}

int udpfs_window(void)
{
    return g_window;
}

int udpfs_start(void)
{
    const char *w = getenv("XERABORA_UDPFS_WINDOW");

    if (w != NULL && w[0] != '\0')
        udpfs_set_window(atoi(w));

    lock_ready();
    g_disc = bound(UDPFS_PORT);
    g_data = bound(0);
    if (g_disc == SOCK_INVALID || g_data == SOCK_INVALID) {
        log_warn("udpfs: UDP port %d is busy, images are not served", UDPFS_PORT);
        return -1;
    }
    if (platform_thread_spawn(serve, NULL) != 0)
        return -1;
    log_info("udpfs: serving %s", g_root[0] != '\0' ? g_root : "nothing yet, no folder set");
    return 0;
}
