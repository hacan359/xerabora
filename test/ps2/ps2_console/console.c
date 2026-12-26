/*
  A stand-in PS2 made of our OPL's own code: the loader's list
  (src/rawatch.c), the reader inside the game (ee_core/src/ra.c) and the
  network module (raudp.c, the build for a game over UDPFS), compiled for a
  little-endian MIPS and run under qemu-mipsel. So the addresses are a PS2's
  and an unaligned read faults as it does there. What it cannot show is how
  long things take on a PS2.

      console LIST SERIAL CLIENT_PORT TIMELINE

  LIST: the watch list as the client served it. TIMELINE: what the game does,
  lines of "<frame> <address> <32-bit value>", decimal; "end" as address stops.
  Environment: LOSE=n leaves out every nth telemetry packet; DEAF=1 hears no
  request for a whole snapshot; QUIET=n frames before the first snapshot.
*/
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "ee.h"
#include "coreconfig.h"
#include "ra.h"
#include "ra_snap.h"
#include "rawatch.h"
#include "mstack.h"

struct EECoreConfig_t g_ee_core_config;
unsigned int ra_snap_iop, ra_snap_slots = 1, ra_snap_stride;
int _start_raudp(int argc, char *argv[]);

static int g_sock, g_lose, g_deaf, g_packets, g_whole, g_changes, g_lost, g_asked;
static struct sockaddr_in g_client;
static udp_port_handler g_handler;
static const unsigned char *g_fifo;

/* ---- the game ---- */
struct step { int frame; unsigned addr, value; };
static struct step *g_steps;
static int g_nsteps, g_at, g_frame = -1;

static void die(const char *what) { perror(what); exit(2); }

static void read_timeline(const char *path)
{
    FILE *f = fopen(path, "r");
    char a[32];
    int frame, cap = 0;
    unsigned v;

    if (!f) die(path);
    while (fscanf(f, "%d %31s %u", &frame, a, &v) == 3) {
        if (g_nsteps == cap) {
            void *more = realloc(g_steps, (cap = cap * 2 + 1024) * sizeof(*g_steps));

            if (!more) die("realloc");
            g_steps = more;
        }
        g_steps[g_nsteps++] = (struct step){frame, strcmp(a, "end") ? strtoul(a, NULL, 10) : 0, v};
    }
    fclose(f);
}

static void finish(void)
{
    printf("packets %d whole %d changes %d lost %d asked %d slots %u\n", g_packets, g_whole, g_changes, g_lost, g_asked, ra_snap_slots);
    fflush(stdout);
    _exit(0);
}

static void frame(void)
{
    g_frame++;
    for (; g_at < g_nsteps && g_steps[g_at].frame <= g_frame; g_at++) {
        if (g_steps[g_at].addr == 0) finish();
        *(volatile unsigned *)g_steps[g_at].addr = g_steps[g_at].value;
    }
    RA_OnVblank();
}

/* ---- the clock: raudp's thread is the only one, so all else happens while it sleeps ---- */
static long long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static int g_running;

int DelayThread(int us)
{
    static long long next;
    long long until = now_us() + us;

    do {
        unsigned char pkt[2048];
        int n;

        if (g_running && now_us() >= next) {
            next = (next ? next : now_us()) + 16667;
            frame();
        }
        while ((n = recv(g_sock, pkt + 42, sizeof(pkt) - 42, MSG_DONTWAIT)) > 0) {
            pkt[38] = (n + 8) >> 8; pkt[39] = n + 8;
            memcpy(pkt + 26, &g_client.sin_addr, 4);
            if (!memcmp(pkt + 42, "RAF1", 4)) { g_asked++; if (g_deaf) continue; }
            g_fifo = pkt;
            if (n < 240) g_handler(NULL, NULL, pkt, 44);
        }
        usleep(500);
    } while (now_us() < until);
    return 0;
}

/* ---- the network card ---- */
static udp_socket_t g_ms;
udp_socket_t *udp_bind(uint16_t port, udp_port_handler h, void *arg) { (void)port; (void)arg; g_handler = h; return &g_ms; }
void udp_packet_init(udp_packet_t *p, uint32_t ip, uint16_t port) { (void)p; (void)ip; (void)port; }
void smap_fifo_read(int at, void *to, unsigned n) { memcpy(to, g_fifo + at, n); }
int udp_packet_send_ll(udp_socket_t *s, udp_packet_t *p, uint16_t n, const void *d, uint16_t dn)
{
    const char *text = (const char *)p + 42;

    (void)s; (void)d; (void)dn;
    if (!memcmp(text, "RA1", 3)) {
        g_packets++;
        if (text[3] == 'D') g_changes++;
        else if (strstr(text, " pt=0")) g_whole++;
        if (g_lose && g_packets % g_lose == 0) { g_lost++; return 0; }
    }
    sendto(g_sock, text, n, 0, (struct sockaddr *)&g_client, sizeof(g_client));
    return 0;
}

/* ---- the DMA between the two processors ---- */
int isceSifSetDma(SifDmaTransfer_t *d, int n) { (void)n; memcpy(d->dest, d->src, d->size); return 1; }
int isceSifDmaStat(int id) { (void)id; return -1; }
int sceSifSetDma(SifDmaTransfer_t *d, int n) { (void)d; (void)n; return 1; }
void RA_OverlayOnVblank(unsigned int f) { (void)f; }
void iFlushCache(int k) { (void)k; }
unsigned host_ticks(void) { return (unsigned)now_us() * 295u; }
int StartThread(int t, void *a) { (void)t; (void)a; return 0; }
void (*g_thread)(void *);
int CreateThread(iop_thread_t *t) { g_thread = t->thread; return 1; }
int RegisterLibraryEntries(void *t) { (void)t; return 0; }
int _exp_raudp;

static void map(unsigned at, unsigned n)
{
    if (mmap((void *)at, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) die("mmap");
}

int main(int argc, char **argv)
{
    static unsigned char list[65536];
    static char args[256];
    char *av[5] = {"raudp", args, "127.0.0.1", "255.255.255.0", "127.0.0.1"};
    struct EECoreConfig_t *c = &g_ee_core_config;
    struct sockaddr_in me = {.sin_family = AF_INET, .sin_port = htons(18195)};
    FILE *f;
    int n, i, one = 1;
    unsigned bound;

    if (argc != 5) return 2;
    map(0x00090000, 0x01F70000);
    map(0x70000000, 0x4000);
    if (!(f = fopen(argv[1], "rb"))) die(argv[1]);
    n = fread(list, 1, sizeof(list), f);
    fclose(f);
    read_timeline(argv[4]);
    g_lose = atoi(getenv("LOSE") ?: "0");
    g_deaf = atoi(getenv("DEAF") ?: "0");

    /* The loader: takes the list, places it behind the modules (200 KB). */
    n = SetWatchList(list, n, argv[2]);
    if (n <= 0) { printf("list refused: %d\n", n); return 2; }
    PlaceWatchBlock((void *)(getenv("MODULES_END") ? strtoul(getenv("MODULES_END"), NULL, 0) : 0x000C9010));
    c->raWatchList = GetWatchBlockList(); c->raWatchCount = GetWatchCount(); c->raSnapBytes = GetWatchBytes();
    c->raNodeList = GetWatchBlockNodes(); c->raNodeCount = GetNodeCount(); c->raSnapBuf = GetWatchBlockSnap();
    strncpy(c->GameID, argv[2], sizeof(c->GameID));
    printf("list %d entries %d chains, block %p to %p\n", n, GetNodeCount(), (void *)c->raWatchList,
           (void *)((char *)c->raSnapBuf + RA_SNAP_TOTAL_FOR(c->raSnapBytes + c->raNodeCount * 8)));

    /* iopmgr.c: the buffer in the other processor's memory. */
    bound = c->raSnapBytes + c->raNodeCount * RA_NODE_PAIR_BYTES;
    ra_snap_stride = RA_SNAP_TOTAL_FOR(bound);
    for (ra_snap_slots = RA_SNAP_SLOTS; ra_snap_slots > 2 && ra_snap_stride * ra_snap_slots > RA_SNAP_SLOTS_BYTES;) ra_snap_slots--;
    ra_snap_iop = (unsigned)aligned_alloc(64, ra_snap_stride * ra_snap_slots);
    memset((void *)ra_snap_iop, 0xEE, ra_snap_stride * ra_snap_slots);
    RA_SetupWatchList();

    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(g_sock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (bind(g_sock, (struct sockaddr *)&me, sizeof(me))) die("port 18195");
    g_client.sin_family = AF_INET; g_client.sin_port = htons(atoi(argv[3])); g_client.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    /* The module's argument, laid out as iopmgr.c does. */
    for (i = 0; i < RA_ARG_ID; i++) args[i] = '0';
    for (i = 0; i < 8; i++) args[RA_ARG_SNAP + i] = "0123456789abcdef"[ra_snap_iop >> (28 - 4 * i) & 15];
    args[RA_ARG_EVENT - 1] = args[RA_ARG_RX - 1] = args[RA_ARG_PC - 1] = args[RA_ARG_HASH - 1] = args[RA_ARG_MODS - 1] =
        args[RA_ARG_PROOF - 1] = args[RA_ARG_MARKS - 1] = args[RA_ARG_ID - 1] = ',';
    args[RA_ARG_RX] = '1';
    memcpy(&args[RA_ARG_HASH], "0123456789abcdef0123456789abcdef", 32);
    strcpy(&args[RA_ARG_ID], argv[2]);
    _start_raudp(5, av);
    g_running = 1;
    g_thread(NULL);
    return 0;
}
