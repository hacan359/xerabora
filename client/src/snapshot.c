#include "snapshot.h"
#include "log.h"

#include <string.h>

#include "diag.h"
#include "protocol.h"
#include "watchlist.h"

static struct snapshot_stats g_stats;

static unsigned int g_last_sq = 0;
static int g_have_last = 0;

/* Reassembly of the snapshot in progress. */
static unsigned int g_asm_sq = 0;
static unsigned int g_asm_np = 0;
static unsigned int g_asm_seen = 0; /* bit mask of parts received */
static unsigned int g_asm_full = 0; /* bit mask when complete */
static unsigned int g_asm_bytes = 0;
static unsigned int g_asm_chunk = RA_SNAP_CHUNK_BYTES;
static int g_stale = 0;

/* The size of a complete snapshot that fits no list built here, for
   console_refit(); 0 when the size was right. */
static unsigned int g_odd_bytes = 0;

/* Changes only ("RA1D", format in protocol/PROTOCOL.md). g_whole is 1
   while watchlist_values() holds the whole snapshot g_last_sq, so that
   changed blocks can go on top. */
static int g_whole = 0;
static int g_want_whole = 0;
static unsigned int g_asked_sq = 0;     /* seq at the last such request */
static unsigned int g_chg_sq = 0, g_chg_np = 0, g_chg_seen = 0;
static unsigned int g_chg_len[RA_CHG_PARTS];
static unsigned char g_chg[RA_CHG_PARTS][RA_SNAP_CHUNK_BYTES];

int snapshot_stale(void)
{
    return g_stale;
}

unsigned int snapshot_odd_bytes(void)
{
    return g_odd_bytes;
}

/* 1 once after changes came that build on a snapshot the client does
   not hold: a packet was lost, or the client started during the game. */
int snapshot_needs_whole(void)
{
    int want = g_want_whole;

    g_want_whole = 0;
    return want;
}

/* The serial is a fixed-width field padded with '~' (not '_', which
   serials contain). */
int snapshot_serial(const char *pkt, char *out, size_t out_size)
{
    const char *p = strstr(pkt, " id=");
    size_t i;

    if (p == NULL)
        return 0;

    p += 4;
    for (i = 0; i + 1 < out_size && i < 15; i++) {
        if (p[i] == '~' || p[i] == ' ' || p[i] == '\0')
            break;
        out[i] = p[i];
    }
    out[i] = '\0';
    return i > 0;
}

static int field_dec(const char *pkt, const char *label, int width, unsigned int *out)
{
    const char *p = strstr(pkt, label);
    unsigned int v = 0;
    int i;

    if (p == NULL)
        return 0;

    p += strlen(label);
    for (i = 0; i < width; i++) {
        if (p[i] < '0' || p[i] > '9')
            return 0;
        v = v * 10 + (unsigned int)(p[i] - '0');
    }
    *out = v;
    return 1;
}

/* The patch write count at its last log line. */
static unsigned int g_patch_logged = 1;

void snapshot_reset(void)
{
    memset(&g_stats, 0, sizeof(g_stats));
    g_stats.patch_state = PATCH_STATE_UNKNOWN;
    g_patch_logged = 1;
    g_stale = 0;
    g_have_last = 0;
    g_asm_seen = 0;
    g_asm_sq = 0;
    g_asm_np = 0;
    g_whole = 0;
    g_want_whole = 0;
    g_asked_sq = 0;
    g_chg_seen = 0;
    g_odd_bytes = 0;
    diag_reset();
}

unsigned int snapshot_seq(void)
{
    return g_last_sq;
}

const struct snapshot_stats *snapshot_stats(void)
{
    return &g_stats;
}

static unsigned int le32(const unsigned char *p)
{
    return (unsigned int)p[0] | (unsigned int)p[1] << 8 | (unsigned int)p[2] << 16 | (unsigned int)p[3] << 24;
}

/* What a complete snapshot, whole or put together from changes, is good for. */
static int snapshot_done(unsigned int sq, unsigned int bytes)
{
    if (g_have_last && sq > g_last_sq + 1)
        g_stats.gaps += sq - g_last_sq - 1;

    g_last_sq = sq;
    g_have_last = 1;
    g_asm_seen = 0;
    g_whole = 1;
    g_stats.frames++;
    g_stats.bytes = bytes;
    watchlist_set_have_values(1);
    return 1;
}

/* One packet of changes: vb bytes at p. Returns 1 when with it the
   snapshot sq is in place. Nothing is written until all its packets are here
   and all of them check out, so half a change never shows. */
static int feed_changes(unsigned int sq, unsigned int pt, unsigned int np, const unsigned char *p, unsigned int vb)
{
    unsigned char *values = watchlist_values();
    unsigned int k, pass;

    if (np > RA_CHG_PARTS || vb < RA_CHG_HEAD || vb > RA_SNAP_CHUNK_BYTES)
        return 0;
    /* The seq in the text header has six digits. */
    if (!g_whole || le32(p) % 1000000u != g_last_sq || le32(p + 4) != g_stats.bytes) {
        if (sq - g_asked_sq >= 6) {     /* ten times a second at most */
            g_asked_sq = sq;
            g_want_whole = 1;
        }
        return 0;
    }

    if (g_chg_seen == 0 || sq != g_chg_sq || np != g_chg_np) {
        if (g_chg_seen != 0)
            g_stats.torn++;
        g_chg_sq = sq;
        g_chg_np = np;
        g_chg_seen = 0;
    }
    memcpy(g_chg[pt], p, vb);
    g_chg_len[pt] = vb;
    g_chg_seen |= 1u << pt;
    if (g_chg_seen != (1u << np) - 1u)
        return 0;
    g_chg_seen = 0;

    for (pass = 0; pass < 2; pass++) { /* checks all of it, then writes */
        for (k = 0; k < np; k++) {
            unsigned int at = RA_CHG_HEAD;

            while (at < g_chg_len[k]) {
                unsigned int off, n;

                if (at + 2 > g_chg_len[k])
                    return 0;
                off = ((unsigned int)g_chg[k][at] | (unsigned int)g_chg[k][at + 1] << 8) * RA_CHG_BLOCK;
                if (off >= g_stats.bytes)
                    return 0;
                n = g_stats.bytes - off < RA_CHG_BLOCK ? g_stats.bytes - off : RA_CHG_BLOCK;
                if (at + 2 + n > g_chg_len[k])
                    return 0;
                if (pass == 1)
                    memcpy(values + off, &g_chg[k][at + 2], n);
                at += 2 + n;
            }
        }
    }
    g_stats.changes++;
    return snapshot_done(sq, g_stats.bytes);
}

int snapshot_feed(const char *pkt, size_t len)
{
    int changes = len > 5 && memcmp(pkt, "RA1D ", 5) == 0;
    unsigned int sq, vb, cnt, pt, np;
    const char *idp;
    size_t off, dst;
    unsigned char *values = watchlist_values();

    if (!field_dec(pkt, " sq=", 6, &sq) ||
        !field_dec(pkt, " vb=", 4, &vb) ||
        !field_dec(pkt, " n=", 4, &cnt) ||
        !field_dec(pkt, " pt=", 1, &pt) ||
        !field_dec(pkt, " np=", 1, &np))
        return 0;

    /* vb == 0 means the console has no watch list loaded. */
    if (vb == 0 || cnt == 0 || np == 0 || pt >= np)
        return 0;

    /* The binary tail starts after the last header field. */
    idp = strstr(pkt, " id=");
    if (idp == NULL)
        return 0;
    off = (size_t)(idp - pkt) + 4 + 15 + 1;
    if (off + vb > len || vb > RA_SNAP_MAX_BYTES)
        return 0;

    /* The console's receive FIFO depth rides in every packet; a depth
       that sticks above zero means frames arrive at the controller and
       nobody drains them. Optional: old consoles may not send it. */
    {
        unsigned int rxq;

        if (field_dec(pkt, " rxq=", 3, &rxq)) {
            g_stats.rxq = rxq;
            if (rxq > g_stats.rxq_max)
                g_stats.rxq_max = rxq;
        }
    }

    /* Reads the console's link counters from the header. */
    {
        unsigned int v;
        const char *lk = strstr(pkt, " lk=");
        const char *er = strstr(pkt, " err=");

        if (field_dec(pkt, " us=", 5, &v)) g_stats.send_us = v;
        if (field_dec(pkt, " mx=", 5, &v)) g_stats.send_max_us = v;
        if (field_dec(pkt, " fail=", 6, &v)) g_stats.send_fail = v;
        if (field_dec(pkt, " sk=", 6, &v)) g_stats.send_deferred = v;
        if (field_dec(pkt, " ds=", 6, &v)) g_stats.ee_skipped = v;
        if (field_dec(pkt, " bad=", 4, &v)) g_stats.console_torn = v;
        if (field_dec(pkt, " rc=", 7, &v)) g_stats.read_cycles = v;
        if (field_dec(pkt, " fc=", 7, &v)) g_stats.frame_cycles = v;
        /* Patches: 0 for no list on the console, else the writes made
           plus one. Logged on the first report, then each time the
           count has doubled. */
        {
            const char *wp = strstr(pkt, " w=");

            if (wp != NULL && wp < idp && field_dec(pkt, " w=", 4, &v)) {
                if (g_stats.patch_state == PATCH_STATE_UNKNOWN || v >= g_patch_logged * 2) {
                    if (v == 0)
                        log_info("console runs the game without patches");
                    else
                        log_info("console wrote patches %u time(s) so far", v - 1);
                    g_patch_logged = v > 0 ? v : 1;
                }
                g_stats.patch_state = v;
            }
        }
        if (lk != NULL && lk + 8 <= pkt + len) {
            memcpy(g_stats.link, lk + 4, 4);
            g_stats.link[4] = '\0';
        }
        /* Reads err with its sign: "+000" or "-005". */
        if (er != NULL && field_dec(pkt, " err=+", 3, &v))
            g_stats.send_err = (int)v;
        else if (er != NULL && field_dec(pkt, " err=-", 3, &v))
            g_stats.send_err = -(int)v;
    }

    g_stats.count = cnt;
    if (!changes)
        g_stats.parts = np;

    /* The console reads the list it stored when the image was checked;
       this client rebuilt its list from the current achievement set. If
       the two differ, values would land on the wrong addresses. */
    if ((int)cnt != watchlist_count()) {
        g_stale = 1;
        return 0;
    }
    g_stale = 0;

    /* The console repeats a snapshot when it sends faster than the EE
       produces them. Feeding the same frame twice would erase deltas. */
    if (g_have_last && sq == g_last_sq) {
        g_stats.dupes++;
        return 0;
    }

    if (changes)
        return feed_changes(sq, pt, np, (const unsigned char *)pkt + off, vb);

    /* Only a complete snapshot is delivered. Mixing a fresh part with a
       stale one would make "A == 1 and B == 2 in the same frame" fire on
       two different moments. */
    if (g_asm_sq != sq || g_asm_np != np) {
        if (g_asm_seen != 0 && g_asm_seen != g_asm_full)
            g_stats.torn++;
        g_asm_sq = sq;
        g_asm_np = np;
        g_asm_seen = 0;
        g_asm_bytes = 0;
        g_asm_full = (np >= 32) ? 0xFFFFFFFFu : ((1u << np) - 1u);
        g_asm_chunk = RA_SNAP_CHUNK_BYTES;
    }

    /* Every part but the last carries a full chunk, which gives the
       real chunk size. A part already placed with a different chunk
       size would sit at the wrong offset, so the snapshot restarts. */
    if (pt + 1 < np && vb != g_asm_chunk) {
        if (g_asm_seen != 0) {
            g_asm_seen = 0;
            g_asm_bytes = 0;
        }
        g_asm_chunk = vb;
    }

    dst = (size_t)pt * g_asm_chunk;
    if (dst + vb > RA_SNAP_MAX_BYTES)
        return 0;

    g_whole = 0;            /* Part old, part new until it is complete */
    memcpy(values + dst, pkt + off, vb);
    g_asm_seen |= 1u << pt;
    if (dst + vb > g_asm_bytes)
        g_asm_bytes = (unsigned int)(dst + vb);

    if (g_asm_seen != g_asm_full)
        return 0;

    /* Two sizes are right: direct values only, from a console that does
       not follow pointers, and direct values plus one pair per chain
       from one that does. The size says which, so no handshake is
       needed; the two are equal when the set has no chains. */
    if ((int)g_asm_bytes == watchlist_bytes()) {
        watchlist_set_have_nodes(0);
    } else if ((int)g_asm_bytes == watchlist_snapshot_bytes()) {
        watchlist_set_have_nodes(1);
    } else {
        g_stale = 1;
        g_asm_seen = 0;
        g_odd_bytes = g_asm_bytes;
        return 0;
    }
    g_odd_bytes = 0;

    return snapshot_done(sq, g_asm_bytes);
}
