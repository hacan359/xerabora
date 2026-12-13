#include "games.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "config.h"
#include "console.h"
#include "http.h"
#include "log.h"
#include "platform.h"
#include "ra.h"
#include "udpfs.h"

#include "rc_api_info.h"
#include "rc_consoles.h"
#include "rc_hash.h"

#ifdef _WIN32
#define fseek64 _fseeki64
#define SEP "\\"
#else
#define fseek64 fseeko
#define SEP "/"
#endif

#define MAX_GAMES     2048
#define SCAN_DEPTH    3
#define SECTOR        2048
#define CD_MAX_BYTES  (750ULL * 1024 * 1024)
#define TITLE_BATCH   50
#define LAUNCH_WAIT   20  /* seconds to wait for the menu's answer */
#define MENU_AGO      6   /* a RAM1 this recent means the menu is up; it repeats every 2 s */

struct game
{
    char rel[512];          /* path inside the folder, '/' separated */
    unsigned long long size;
    long long mtime;
    char hash[33];          /* "" when the image could not be hashed */
    char serial[16];        /* boot file name, e.g. SLUS_123.45 */
    unsigned layer1;        /* first sector of the second layer, 0 for one layer */
    int dvd;                /* 1 DVD, 0 CD */
    unsigned game_id;       /* 0 when RetroAchievements has no game for the hash */
    char title[128];
    char icon[160];
    int seen;               /* found by the scan running now */
};

static struct platform_lock g_lock;
static int g_lock_ready;
static char g_dir[512];
static char g_scan_dir[512];   /* g_dir as the running scan took it */
static struct game *g_games;     /* the published list, under g_lock */
static int g_count;
static volatile int g_scan_wanted;
static volatile int g_scanning;
static int g_thread_up;
static char g_scan_note[160];

/* Launch state, main thread only. */
static char g_pending[256];      /* the RAL1 line waiting for the menu */
static time_t g_pending_at;
static time_t g_menu_at;         /* the last RAM1 from the OPL menu */
static char g_answer[160];

static void lock_ready(void)
{
    if (!g_lock_ready) {
        platform_lock_init(&g_lock);
        g_lock_ready = 1;
    }
}

/* Decimal text of a 64-bit number. MinGW's printf takes no %llu. */
static const char *u64s(char out[24], unsigned long long v)
{
    char *p = out + 23;

    *p = '\0';
    do {
        *--p = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0);
    return p;
}

/* ---- ISO9660 ------------------------------------------------------------ */

static uint32_t le32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int read_sectors(FILE *f, uint32_t lba, void *buf, size_t bytes)
{
    if (fseek64(f, (long long)lba * SECTOR, SEEK_SET) != 0)
        return 0;
    return fread(buf, 1, bytes, f) == bytes;
}

/* Finds the boot file name in SYSTEM.CNF: "BOOT2 = cdrom0:\SLUS_123.45;1"
   gives "SLUS_123.45". */
static int boot_name(const char *cnf, char *out, size_t size)
{
    const char *p = strstr(cnf, "BOOT2");
    const char *s, *e;
    size_t n;

    if (p == NULL)
        return 0;
    s = strchr(p, '\\');
    if (s == NULL)
        s = strchr(p, ':');
    if (s == NULL)
        return 0;
    s++;
    e = s;
    while (*e != '\0' && *e != ';' && *e != '\r' && *e != '\n')
        e++;
    n = (size_t)(e - s);
    if (n == 0 || n >= size)
        return 0;
    memcpy(out, s, n);
    out[n] = '\0';
    return 1;
}

/* Parses what the console needs to start an image: the boot file name,
   the media and the start of the second layer. Returns 0 for a file
   that is no PS2 disc image. */
static int probe_iso(const char *path, struct game *g)
{
    unsigned char pvd[SECTOR], dir[SECTOR * 4];
    char cnf[SECTOR + 1];
    uint32_t space, root, root_len, off;
    FILE *f = platform_fopen(path, "rb");
    int found = 0;

    if (f == NULL)
        return 0;
    if (!read_sectors(f, 16, pvd, SECTOR) || pvd[0] != 1 || memcmp(pvd + 1, "CD001", 5) != 0) {
        fclose(f);
        return 0;
    }
    space = le32(pvd + 80);
    root = le32(pvd + 156 + 2);
    root_len = le32(pvd + 156 + 10);
    if (root_len > sizeof(dir))
        root_len = sizeof(dir);
    if (!read_sectors(f, root, dir, root_len)) {
        fclose(f);
        return 0;
    }

    for (off = 0; off < root_len;) {
        unsigned rec = dir[off], name_len;

        if (rec == 0) {
            off = (off / SECTOR + 1) * SECTOR; /* records do not cross sectors */
            continue;
        }
        name_len = dir[off + 32];
        if (off + 33 + name_len <= root_len && name_len >= 10 &&
            strncmp((const char *)dir + off + 33, "SYSTEM.CNF", 10) == 0) {
            uint32_t lba = le32(dir + off + 2), len = le32(dir + off + 10);

            if (len > SECTOR)
                len = SECTOR;
            memset(cnf, 0, sizeof(cnf));
            if (read_sectors(f, lba, cnf, len))
                found = boot_name(cnf, g->serial, sizeof(g->serial));
            break;
        }
        off += rec;
    }

    g->layer1 = 0;
    if (found && g->dvd && space > 16) {
        unsigned char l1[6];

        /* A second volume descriptor right past the first layer's end
           marks a dual-layer image, as OPL finds it. */
        if (read_sectors(f, space, l1, sizeof(l1)) && l1[0] == 1 && memcmp(l1 + 1, "CD001", 5) == 0)
            g->layer1 = space - 16;
    }
    fclose(f);
    return found;
}

/* CD or DVD: the folder OPL keeps it in, else the size. */
static int is_dvd(const char *rel, unsigned long long size)
{
    if (strncmp(rel, "CD/", 3) == 0 || strncmp(rel, "cd/", 3) == 0)
        return 0;
    if (strncmp(rel, "DVD/", 4) == 0 || strncmp(rel, "dvd/", 4) == 0)
        return 1;
    return size > CD_MAX_BYTES;
}

/* ---- Cache: one line per image, tab separated --------------------------- */

static int cache_path(char *out, size_t size)
{
    char base[512];

    if (platform_config_dir(base, sizeof(base)) != 0)
        return 0;
    snprintf(out, size, "%s" SEP "games.cache", base);
    return 1;
}

static void cache_save(const struct game *list, int count)
{
    char path[600];
    FILE *f;
    int i;

    if (!cache_path(path, sizeof(path)) || (f = platform_fopen(path, "w")) == NULL)
        return;
    fprintf(f, "%s\n", g_scan_dir);
    for (i = 0; i < count; i++) {
        const struct game *g = &list[i];
        char sz[24], mt[24];

        fprintf(f, "%s\t%s\t%s\t%s\t%s\t%u\t%d\t%u\t%s\t%s\n", g->rel, u64s(sz, g->size),
                u64s(mt, g->mtime > 0 ? (unsigned long long)g->mtime : 0),
                g->hash[0] != '\0' ? g->hash : "-", g->serial[0] != '\0' ? g->serial : "-", g->layer1, g->dvd,
                g->game_id, g->title[0] != '\0' ? g->title : "-", g->icon[0] != '\0' ? g->icon : "-");
    }
    fclose(f);
}

static void field(char **p, char *out, size_t size)
{
    char *e = strchr(*p, '\t');
    size_t n;

    if (e == NULL)
        e = *p + strcspn(*p, "\r\n");
    n = (size_t)(e - *p);
    if (n >= size)
        n = size - 1;
    memcpy(out, *p, n);
    out[n] = '\0';
    if (strcmp(out, "-") == 0)
        out[0] = '\0';
    *p = *e == '\t' ? e + 1 : e;
}

/* Loads the cache written for the same folder. */
static int cache_load(struct game *list, int max)
{
    char path[600], line[1400], num[32];
    FILE *f;
    int n = 0;

    if (!cache_path(path, sizeof(path)) || (f = platform_fopen(path, "r")) == NULL)
        return 0;
    if (fgets(line, sizeof(line), f) == NULL || (line[strcspn(line, "\r\n")] = '\0', strcmp(line, g_scan_dir) != 0)) {
        fclose(f);
        return 0;
    }
    while (n < max && fgets(line, sizeof(line), f) != NULL) {
        struct game *g = &list[n];
        char *p = line;

        memset(g, 0, sizeof(*g));
        field(&p, g->rel, sizeof(g->rel));
        field(&p, num, sizeof(num));
        g->size = strtoull(num, NULL, 10);
        field(&p, num, sizeof(num));
        g->mtime = strtoll(num, NULL, 10);
        field(&p, g->hash, sizeof(g->hash));
        field(&p, g->serial, sizeof(g->serial));
        field(&p, num, sizeof(num));
        g->layer1 = (unsigned)strtoul(num, NULL, 10);
        field(&p, num, sizeof(num));
        g->dvd = atoi(num);
        field(&p, num, sizeof(num));
        g->game_id = (unsigned)strtoul(num, NULL, 10);
        field(&p, g->title, sizeof(g->title));
        field(&p, g->icon, sizeof(g->icon));
        if (g->rel[0] != '\0')
            n++;
    }
    fclose(f);
    return n;
}

/* ---- RetroAchievements: hash to game, game to title ---------------------- */

struct hash_row
{
    char hash[33];
    uint32_t id;
};

static int hash_cmp(const void *a, const void *b)
{
    return strcmp(((const struct hash_row *)a)->hash, ((const struct hash_row *)b)->hash);
}

static int server_call(const rc_api_request_t *req, struct http_response *res)
{
    memset(res, 0, sizeof(*res));
    if (http_request(req->url, req->post_data, req->content_type, ra_user_agent(), res) != 0)
        return 0;
    return res->body != NULL;
}

/* Every PS2 hash on the server, sorted. Returns the count, 0 when the
   server could not be reached. */
static int fetch_hashes(struct hash_row **rows)
{
    rc_api_fetch_hash_library_request_t params;
    rc_api_fetch_hash_library_response_t resp;
    rc_api_server_response_t sr;
    rc_api_request_t req;
    struct http_response res;
    uint32_t i;
    int n = 0;

    *rows = NULL;
    memset(&params, 0, sizeof(params));
    params.console_id = RC_CONSOLE_PLAYSTATION_2;
    if (rc_api_init_fetch_hash_library_request(&req, &params) != RC_OK)
        return 0;
    if (!server_call(&req, &res)) {
        rc_api_destroy_request(&req);
        return 0;
    }
    rc_api_destroy_request(&req);

    memset(&sr, 0, sizeof(sr));
    sr.body = res.body;
    sr.body_length = res.length;
    sr.http_status_code = res.status;
    if (rc_api_process_fetch_hash_library_server_response(&resp, &sr) == RC_OK && resp.response.succeeded) {
        *rows = malloc(sizeof(**rows) * (resp.num_entries > 0 ? resp.num_entries : 1));
        for (i = 0; *rows != NULL && i < resp.num_entries; i++) {
            size_t k;

            snprintf((*rows)[n].hash, sizeof((*rows)[n].hash), "%s", resp.entries[i].hash);
            for (k = 0; (*rows)[n].hash[k] != '\0'; k++)
                if ((*rows)[n].hash[k] >= 'A' && (*rows)[n].hash[k] <= 'F')
                    (*rows)[n].hash[k] = (char)((*rows)[n].hash[k] - 'A' + 'a');
            (*rows)[n].id = resp.entries[i].game_id;
            n++;
        }
        if (*rows != NULL)
            qsort(*rows, (size_t)n, sizeof(**rows), hash_cmp);
    } else {
        log_warn("games: the server answered the hash list with %d", res.status);
    }
    rc_api_destroy_fetch_hash_library_response(&resp);
    free(res.body);
    return n;
}

/* Titles and icons for the matched games still without them. */
static void fetch_titles(struct game *list, int count)
{
    uint32_t ids[TITLE_BATCH];
    int i = 0;

    while (i < count) {
        rc_api_fetch_game_titles_request_t params;
        rc_api_fetch_game_titles_response_t resp;
        rc_api_server_response_t sr;
        rc_api_request_t req;
        struct http_response res;
        uint32_t n = 0, k;
        int j;

        for (; i < count && n < TITLE_BATCH; i++) {
            if (list[i].game_id == 0 || list[i].title[0] != '\0')
                continue;
            for (k = 0; k < n && ids[k] != list[i].game_id; k++)
                ;
            if (k == n)
                ids[n++] = list[i].game_id;
        }
        if (n == 0)
            break;

        params.game_ids = ids;
        params.num_game_ids = n;
        if (rc_api_init_fetch_game_titles_request(&req, &params) != RC_OK)
            return;
        if (!server_call(&req, &res)) {
            rc_api_destroy_request(&req);
            return;
        }
        rc_api_destroy_request(&req);
        memset(&sr, 0, sizeof(sr));
        sr.body = res.body;
        sr.body_length = res.length;
        sr.http_status_code = res.status;
        if (rc_api_process_fetch_game_titles_server_response(&resp, &sr) == RC_OK && resp.response.succeeded) {
            for (k = 0; k < resp.num_entries; k++) {
                for (j = 0; j < count; j++) {
                    if (list[j].game_id != resp.entries[k].id)
                        continue;
                    snprintf(list[j].title, sizeof(list[j].title), "%s",
                             resp.entries[k].title != NULL ? resp.entries[k].title : "");
                    snprintf(list[j].icon, sizeof(list[j].icon), "%s",
                             resp.entries[k].image_url != NULL ? resp.entries[k].image_url : "");
                }
            }
        }
        rc_api_destroy_fetch_game_titles_response(&resp);
        free(res.body);
    }
}

/* ---- The scan ------------------------------------------------------------ */

struct walk
{
    struct game *list;
    int count, max;
    const struct game *old;
    int old_count;
    char rel[512];
    int depth;
};

static int has_iso_ext(const char *name)
{
    size_t n = strlen(name);
    const char *e = name + n - 4;

    return n > 4 && e[0] == '.' && (e[1] | 0x20) == 'i' && (e[2] | 0x20) == 's' && (e[3] | 0x20) == 'o';
}

static void walk_dir(struct walk *w);

static void walk_entry(const char *name, void *arg)
{
    struct walk *w = (struct walk *)arg;
    char rel[512], path[1100];
    int is_dir = 0, i;
    unsigned long long size = 0;
    long long mtime = 0;
    struct game *g;

    if (name[0] == '.' || w->count >= w->max)
        return;
    if (strlen(w->rel) + strlen(name) + 2 > sizeof(rel))
        return;
    memcpy(rel, w->rel, strlen(w->rel) + 1);
    if (rel[0] != '\0')
        strcat(rel, "/");
    strcat(rel, name);
    snprintf(path, sizeof(path), "%s/%s", g_scan_dir, rel);
    if (!platform_stat(path, &is_dir, &size, &mtime))
        return;

    if (is_dir) {
        struct walk sub = *w;

        if (w->depth + 1 >= SCAN_DEPTH)
            return;
        snprintf(sub.rel, sizeof(sub.rel), "%s", rel);
        sub.depth = w->depth + 1;
        walk_dir(&sub);
        w->count = sub.count;
        return;
    }
    if (!has_iso_ext(name))
        return;

    g = &w->list[w->count];
    for (i = 0; i < w->old_count; i++) {
        if (strcmp(w->old[i].rel, rel) == 0 && w->old[i].size == size && w->old[i].mtime == mtime) {
            *g = w->old[i];
            g->seen = 1;
            w->count++;
            return;
        }
    }

    memset(g, 0, sizeof(*g));
    snprintf(g->rel, sizeof(g->rel), "%s", rel);
    g->size = size;
    g->mtime = mtime;
    g->dvd = is_dvd(rel, size);
    g->seen = 1;
    if (!probe_iso(path, g)) {
        log_warn("games: %s is not a PS2 disc image", rel);
        return;
    }
    if (!rc_hash_generate_from_file(g->hash, RC_CONSOLE_PLAYSTATION_2, path))
        g->hash[0] = '\0';
    log_info("games: %s, %s, hash %s", rel, g->serial, g->hash[0] != '\0' ? g->hash : "none");
    w->count++;
}

static void walk_dir(struct walk *w)
{
    char path[1100];

    snprintf(path, sizeof(path), "%s%s%s", g_scan_dir, w->rel[0] != '\0' ? "/" : "", w->rel);
    platform_list_dir(path, walk_entry, w);
}

static int game_cmp(const void *a, const void *b)
{
    const struct game *x = (const struct game *)a, *y = (const struct game *)b;
    const char *tx = x->title[0] != '\0' ? x->title : x->rel;
    const char *ty = y->title[0] != '\0' ? y->title : y->rel;

    return strcmp(tx, ty);
}

static void publish(struct game *list, int count)
{
    struct game *old;

    platform_lock(&g_lock);
    old = g_games;
    g_games = list;
    g_count = count;
    platform_unlock(&g_lock);
    free(old);
}

static void scan_once(void)
{
    struct game *list = calloc(MAX_GAMES, sizeof(struct game));
    struct game *old = calloc(MAX_GAMES, sizeof(struct game));
    struct hash_row *hashes = NULL;
    struct walk w;
    int nhash, i, matched = 0;

    if (list == NULL || old == NULL) {
        free(list);
        free(old);
        return;
    }
    memset(&w, 0, sizeof(w));
    w.list = list;
    w.max = MAX_GAMES;
    w.old = old;
    w.old_count = cache_load(old, MAX_GAMES);
    if (w.old_count > 0 && g_count == 0) {
        /* The list from the last run shows while the folder is walked. */
        struct game *shown = malloc(sizeof(struct game) * (size_t)w.old_count);

        if (shown != NULL) {
            memcpy(shown, old, sizeof(struct game) * (size_t)w.old_count);
            publish(shown, w.old_count);
        }
    }
    walk_dir(&w);
    free(old);

    nhash = fetch_hashes(&hashes);
    for (i = 0; i < w.count; i++) {
        struct hash_row key, *hit;

        if (nhash == 0 || list[i].hash[0] == '\0')
            continue;
        memset(&key, 0, sizeof(key));
        snprintf(key.hash, sizeof(key.hash), "%s", list[i].hash);
        hit = bsearch(&key, hashes, (size_t)nhash, sizeof(*hashes), hash_cmp);
        if (hit == NULL) {
            list[i].game_id = 0;
            list[i].title[0] = '\0';
            list[i].icon[0] = '\0';
        } else if (hit->id != list[i].game_id) {
            list[i].game_id = hit->id;
            list[i].title[0] = '\0';
        }
    }
    free(hashes);
    if (nhash > 0)
        fetch_titles(list, w.count);
    for (i = 0; i < w.count; i++)
        if (list[i].game_id != 0)
            matched++;

    qsort(list, (size_t)w.count, sizeof(*list), game_cmp);
    cache_save(list, w.count);
    snprintf(g_scan_note, sizeof(g_scan_note), "%d images, %d found on RetroAchievements%s", w.count, matched,
             nhash == 0 ? "; the server was not reached" : "");
    log_info("games: %s in %s", g_scan_note, g_scan_dir);
    publish(list, w.count);
}

static void scan_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (!g_scan_wanted) {
            platform_sleep_ms(300);
            continue;
        }
        g_scan_wanted = 0;
        g_scanning = 1;
        platform_lock(&g_lock);
        snprintf(g_scan_dir, sizeof(g_scan_dir), "%s", g_dir);
        platform_unlock(&g_lock);
        if (g_scan_dir[0] != '\0')
            scan_once();
        else
            publish(NULL, 0);
        g_scanning = 0;
    }
}

/* ---- Public ---------------------------------------------------------------- */

void games_set_dir(const char *dir)
{
    lock_ready();
    platform_lock(&g_lock);
    snprintf(g_dir, sizeof(g_dir), "%s", dir != NULL ? dir : "");
    platform_unlock(&g_lock);
    if (!g_thread_up && platform_thread_spawn(scan_thread, NULL) == 0)
        g_thread_up = 1;
    g_scan_wanted = 1;
}

const char *games_dir(void)
{
    return g_dir;
}

void games_rescan(void)
{
    lock_ready();
    g_scan_wanted = 1;
}

static char *json_str(char *p, char *end, const char *s)
{
    if (p < end)
        *p++ = '"';
    for (; *s != '\0' && end - p > 8; s++) {
        unsigned char c = (unsigned char)*s;

        if (c == '"' || c == '\\') {
            *p++ = '\\';
            *p++ = (char)c;
        } else if (c < 0x20) {
            p += snprintf(p, (size_t)(end - p), "\\u%04x", c);
        } else {
            *p++ = (char)c;
        }
    }
    if (p < end)
        *p++ = '"';
    return p;
}

/* 1 while the OPL menu is up and takes a launch. */
static int menu_up(void)
{
    return g_menu_at != 0 && time(NULL) - g_menu_at <= MENU_AGO;
}

int games_json(char *out, size_t size)
{
    char *p = out, *end = out + size - 16;
    int i;

    lock_ready();
    p += snprintf(p, (size_t)(end - p), "{\"dir\":");
    p = json_str(p, end, g_dir);
    p += snprintf(p, (size_t)(end - p), ",\"scanning\":%s,\"note\":", g_scanning || g_scan_wanted ? "true" : "false");
    p = json_str(p, end, g_scan_note);
    p += snprintf(p, (size_t)(end - p), ",\"answer\":");
    p = json_str(p, end, g_answer);
    p += snprintf(p, (size_t)(end - p), ",\"waiting\":%s,\"ready\":%s,\"games\":[", g_pending[0] != '\0' ? "true" : "false",
                  menu_up() ? "true" : "false");

    platform_lock(&g_lock);
    for (i = 0; i < g_count && end - p > 1024; i++) {
        const struct game *g = &g_games[i];
        char sz[24];

        p += snprintf(p, (size_t)(end - p), "%s{\"rel\":", i > 0 ? "," : "");
        p = json_str(p, end, g->rel);
        p += snprintf(p, (size_t)(end - p), ",\"serial\":");
        p = json_str(p, end, g->serial);
        p += snprintf(p, (size_t)(end - p), ",\"hash\":");
        p = json_str(p, end, g->hash);
        p += snprintf(p, (size_t)(end - p), ",\"id\":%u,\"title\":", g->game_id);
        p = json_str(p, end, g->title);
        p += snprintf(p, (size_t)(end - p), ",\"icon\":");
        p = json_str(p, end, g->icon);
        p += snprintf(p, (size_t)(end - p), ",\"size\":%s,\"dvd\":%s,\"layers\":%d}", u64s(sz, g->size),
                      g->dvd ? "true" : "false", g->layer1 != 0 ? 2 : 1);
    }
    platform_unlock(&g_lock);
    p += snprintf(p, (size_t)(end - p), "]}");
    return (int)(p - out);
}

/* ---- Launch ----------------------------------------------------------------- */

void games_note_telemetry(void)
{
    /* A game runs: the menu is gone. */
    g_menu_at = 0;
}

static void send_pending(void)
{
    if (g_pending[0] == '\0')
        return;
    if (console_send_text(g_pending))
        log_info("launch sent: %s", g_pending);
}

int games_launch(const char *rel, const char **why)
{
    struct game g;
    unsigned long long size = 0;
    int i, found = 0, handle;

    *why = "";
    lock_ready();
    platform_lock(&g_lock);
    for (i = 0; i < g_count; i++) {
        if (strcmp(g_games[i].rel, rel) == 0) {
            g = g_games[i];
            found = 1;
            break;
        }
    }
    platform_unlock(&g_lock);
    if (!found || g.serial[0] == '\0') {
        *why = "no such image in the games folder";
        return 0;
    }
    if (!menu_up()) {
        *why = "the console is not in the OPL menu";
        return 0;
    }
    handle = udpfs_pin(g.rel, &size);
    if (handle < 0) {
        *why = "the image could not be opened";
        return 0;
    }

    /* RAL1 <handle> <sectors> <layer1> <media> <boot file> <hash>: the
       console starts the boot file from the image the client holds open
       as <handle>. */
    snprintf(g_pending, sizeof(g_pending), "RAL1 %d %u %u %s %s %s", handle, (unsigned)(size / SECTOR), g.layer1,
             g.dvd ? "dvd" : "cd", g.serial, g.hash[0] != '\0' ? g.hash : "-");
    g_pending_at = time(NULL);
    snprintf(g_answer, sizeof(g_answer), "starting %.140s", g.title[0] != '\0' ? g.title : g.rel);

    send_pending();
    return 1;
}

void games_console_in_menu(void)
{
    /* The menu repeats RAM1 every two seconds; the launch goes out with
       each until the console answers. */
    g_menu_at = time(NULL);
    send_pending();
}

void games_launch_answer(const char *text)
{
    snprintf(g_answer, sizeof(g_answer), "%s", text);
    log_info("the console answered the launch: %s", text);
    g_pending[0] = '\0';
    /* The menu is on its way out with the game. */
    if (strstr(text, " OK") != NULL)
        g_menu_at = 0;
}

void games_tick(void)
{
    if (g_pending[0] != '\0' && time(NULL) - g_pending_at > LAUNCH_WAIT) {
        log_warn("the console never answered the launch");
        snprintf(g_answer, sizeof(g_answer), "the console did not answer");
        g_pending[0] = '\0';
    }
}
