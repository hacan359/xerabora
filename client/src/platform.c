#include "platform.h"

#include <stdio.h>
#ifndef _WIN32
#include <fcntl.h>
#endif
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#include <shlobj.h>
#include <process.h>
#else
#include <pthread.h>
#include <errno.h>
#include <signal.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <termios.h>
#include <time.h>
#endif

static volatile int *g_stop_flag = NULL;

#ifdef _WIN32
static BOOL WINAPI on_ctrl(DWORD type)
{
    (void)type;
    if (g_stop_flag != NULL)
        *g_stop_flag = 1;
    return TRUE;
}
#else
static void on_signal(int sig)
{
    (void)sig;
    if (g_stop_flag != NULL)
        *g_stop_flag = 1;
}
#endif

void platform_on_stop(volatile int *flag)
{
    g_stop_flag = flag;
#ifdef _WIN32
    SetConsoleCtrlHandler(on_ctrl, TRUE);
#else
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
#endif
}

void platform_console_init(void)
{
#ifdef _WIN32
    /* Game titles from the server are UTF-8. */
    SetConsoleOutputCP(CP_UTF8);
#endif
}

#ifdef _WIN32
static int std_redirected(DWORD which)
{
    DWORD type = GetFileType(GetStdHandle(which));

    return type == FILE_TYPE_DISK || type == FILE_TYPE_PIPE;
}
#endif

void platform_attach_console(int force)
{
#ifdef _WIN32
    /* A stream sent to a file or a pipe stays there: "> survey.tsv"
       keeps the table, and the errors still reach the console. */
    int out_kept = std_redirected(STD_OUTPUT_HANDLE);
    int err_kept = std_redirected(STD_ERROR_HANDLE);

    if (out_kept && err_kept)
        return;
    if (AttachConsole(ATTACH_PARENT_PROCESS) || (force && AllocConsole())) {
        if (!out_kept && freopen("CONOUT$", "w", stdout) == NULL)
            return;
        if (!err_kept && freopen("CONOUT$", "w", stderr) == NULL)
            return;
        if (!std_redirected(STD_INPUT_HANDLE))
            (void)freopen("CONIN$", "r", stdin);
    }
#else
    (void)force;
#endif
}

int platform_net_init(void)
{
#ifdef _WIN32
    WSADATA wsa;

    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0 ? 0 : -1;
#else
    /* A page closed by the browser is found out at the next write;
       without this that write ends the process. */
    signal(SIGPIPE, SIG_IGN);
    return 0;
#endif
}

void platform_net_shutdown(void)
{
#ifdef _WIN32
    WSACleanup();
#endif
}

unsigned long long platform_usec(void)
{
#ifdef _WIN32
    LARGE_INTEGER now, freq;

    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    return (unsigned long long)(now.QuadPart / freq.QuadPart) * 1000000ULL +
           (unsigned long long)(now.QuadPart % freq.QuadPart) * 1000000ULL / (unsigned long long)freq.QuadPart;
#else
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000ULL + (unsigned long long)ts.tv_nsec / 1000ULL;
#endif
}

void platform_sleep_ms(unsigned int ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

static int make_dir(const char *path)
{
#ifdef _WIN32
    return (_mkdir(path) == 0 || GetLastError() == ERROR_ALREADY_EXISTS) ? 0 : -1;
#else
    return (mkdir(path, 0700) == 0 || errno == EEXIST) ? 0 : -1;
#endif
}

int platform_config_dir(char *out, size_t size)
{
#ifdef _WIN32
    /* Local, not Roaming: the token should not replicate between machines. */
    const char *base = getenv("LOCALAPPDATA");

    if (base == NULL || base[0] == '\0')
        base = getenv("APPDATA");
    if (base == NULL || base[0] == '\0')
        return -1;
    snprintf(out, size, "%s\\xerabora", base);
    return make_dir(out);
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    char parent[512];

    if (xdg != NULL && xdg[0] != '\0') {
        snprintf(parent, sizeof(parent), "%s", xdg);
    } else if (home != NULL && home[0] != '\0') {
        snprintf(parent, sizeof(parent), "%s/.config", home);
    } else {
        return -1;
    }

    if (make_dir(parent) != 0)
        return -1;
    snprintf(out, size, "%s/xerabora", parent);
    return make_dir(out);
#endif
}

int platform_read_password(char *out, size_t size)
{
    int ok;

#ifdef _WIN32
    HANDLE h = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode = 0;
    int had_mode = GetConsoleMode(h, &mode);

    if (had_mode)
        SetConsoleMode(h, mode & ~ENABLE_ECHO_INPUT);
    ok = fgets(out, (int)size, stdin) != NULL;
    if (had_mode)
        SetConsoleMode(h, mode);
#else
    struct termios old, quiet;
    int have_tty = tcgetattr(0, &old) == 0;

    if (have_tty) {
        quiet = old;
        quiet.c_lflag &= ~(tcflag_t)ECHO;
        tcsetattr(0, TCSANOW, &quiet);
    }
    ok = fgets(out, (int)size, stdin) != NULL;
    if (have_tty)
        tcsetattr(0, TCSANOW, &old);
#endif

    putchar('\n');
    if (!ok)
        return -1;
    out[strcspn(out, "\r\n")] = '\0';
    return 0;
}

int platform_wait_readable(sock_t sock, int timeout_ms)
{
    fd_set set;
    struct timeval tv;
    int r;

    FD_ZERO(&set);
    FD_SET(sock, &set);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    r = select((int)sock + 1, &set, NULL, NULL, &tv);
    if (r < 0)
        return -1;
    return r > 0 ? 1 : 0;
}

int platform_wait_writable(sock_t sock, int timeout_ms)
{
    fd_set set;
    struct timeval tv;
    int r;

    FD_ZERO(&set);
    FD_SET(sock, &set);
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    r = select((int)sock + 1, NULL, &set, NULL, &tv);
    if (r < 0)
        return -1;
    return r > 0 ? 1 : 0;
}

void platform_set_nonblocking(sock_t sock)
{
#ifdef _WIN32
    u_long on = 1;

    ioctlsocket(sock, FIONBIO, &on);
#else
    int flags = fcntl(sock, F_GETFL, 0);

    if (flags != -1)
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);
#endif
}

int platform_wait_readable2(sock_t a, sock_t b, int timeout_ms)
{
    fd_set set;
    struct timeval tv;
    sock_t high = a;
    int r, mask = 0;

    FD_ZERO(&set);
    if (a != SOCK_INVALID)
        FD_SET(a, &set);
    if (b != SOCK_INVALID) {
        FD_SET(b, &set);
        if (b > high)
            high = b;
    }

    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    r = select((int)high + 1, &set, NULL, NULL, &tv);
    if (r < 0)
        return -1;
    if (r == 0)
        return 0;

    if (a != SOCK_INVALID && FD_ISSET(a, &set))
        mask |= 1;
    if (b != SOCK_INVALID && FD_ISSET(b, &set))
        mask |= 2;
    return mask;
}

const char *platform_sock_error(void)
{
#ifdef _WIN32
    static char buf[64];

    snprintf(buf, sizeof(buf), "winsock error %d", WSAGetLastError());
    return buf;
#else
    return strerror(errno);
#endif
}

/* ---- Worker thread ---------------------------------------------------- */

struct thread_job
{
    platform_thread_fn fn;
    void *arg;
};

static struct thread_job g_job;

#ifdef _WIN32
static HANDLE g_thread = NULL;

static unsigned __stdcall thread_main(void *p)
{
    struct thread_job *j = (struct thread_job *)p;

    j->fn(j->arg);
    return 0;
}

int platform_thread_start(platform_thread_fn fn, void *arg)
{
    if (g_thread != NULL)
        return -1;
    g_job.fn = fn;
    g_job.arg = arg;
    g_thread = (HANDLE)_beginthreadex(NULL, 0, thread_main, &g_job, 0, NULL);
    return g_thread != NULL ? 0 : -1;
}

void platform_thread_join(void)
{
    if (g_thread == NULL)
        return;
    WaitForSingleObject(g_thread, INFINITE);
    CloseHandle(g_thread);
    g_thread = NULL;
}
#else
static pthread_t g_thread;
static int g_thread_up = 0;

static void *thread_main(void *p)
{
    struct thread_job *j = (struct thread_job *)p;

    j->fn(j->arg);
    return NULL;
}

int platform_thread_start(platform_thread_fn fn, void *arg)
{
    if (g_thread_up)
        return -1;
    g_job.fn = fn;
    g_job.arg = arg;
    if (pthread_create(&g_thread, NULL, thread_main, &g_job) != 0)
        return -1;
    g_thread_up = 1;
    return 0;
}

void platform_thread_join(void)
{
    if (!g_thread_up)
        return;
    pthread_join(g_thread, NULL);
    g_thread_up = 0;
}
#endif

/* ---- Long-lived threads and locks -------------------------------------- */

struct spawn_job
{
    platform_thread_fn fn;
    void *arg;
};

#ifdef _WIN32
static unsigned __stdcall spawn_main(void *p)
{
    struct spawn_job j = *(struct spawn_job *)p;

    free(p);
    j.fn(j.arg);
    return 0;
}

int platform_thread_spawn(platform_thread_fn fn, void *arg)
{
    struct spawn_job *j = malloc(sizeof(*j));
    HANDLE h;

    if (j == NULL)
        return -1;
    j->fn = fn;
    j->arg = arg;
    h = (HANDLE)_beginthreadex(NULL, 0, spawn_main, j, 0, NULL);
    if (h == NULL) {
        free(j);
        return -1;
    }
    CloseHandle(h);
    return 0;
}

void platform_lock_init(struct platform_lock *l)
{
    CRITICAL_SECTION *cs = malloc(sizeof(*cs));

    if (cs != NULL)
        InitializeCriticalSection(cs);
    l->impl = cs;
}

void platform_lock(struct platform_lock *l)
{
    if (l->impl != NULL)
        EnterCriticalSection((CRITICAL_SECTION *)l->impl);
}

void platform_unlock(struct platform_lock *l)
{
    if (l->impl != NULL)
        LeaveCriticalSection((CRITICAL_SECTION *)l->impl);
}
#else
static void *spawn_main(void *p)
{
    struct spawn_job j = *(struct spawn_job *)p;

    free(p);
    j.fn(j.arg);
    return NULL;
}

int platform_thread_spawn(platform_thread_fn fn, void *arg)
{
    struct spawn_job *j = malloc(sizeof(*j));
    pthread_t t;

    if (j == NULL)
        return -1;
    j->fn = fn;
    j->arg = arg;
    if (pthread_create(&t, NULL, spawn_main, j) != 0) {
        free(j);
        return -1;
    }
    pthread_detach(t);
    return 0;
}

void platform_lock_init(struct platform_lock *l)
{
    pthread_mutex_t *m = malloc(sizeof(*m));

    if (m != NULL)
        pthread_mutex_init(m, NULL);
    l->impl = m;
}

void platform_lock(struct platform_lock *l)
{
    if (l->impl != NULL)
        pthread_mutex_lock((pthread_mutex_t *)l->impl);
}

void platform_unlock(struct platform_lock *l)
{
    if (l->impl != NULL)
        pthread_mutex_unlock((pthread_mutex_t *)l->impl);
}
#endif

/* ---- Files by UTF-8 path ------------------------------------------------ */

#ifdef _WIN32
static wchar_t *wide(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w;

    if (n <= 0)
        return NULL;
    w = malloc(sizeof(wchar_t) * (size_t)n);
    if (w != NULL && MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

FILE *platform_fopen(const char *path, const char *mode)
{
    wchar_t *wp = wide(path), *wm = wide(mode);
    FILE *f = wp != NULL && wm != NULL ? _wfopen(wp, wm) : NULL;

    free(wp);
    free(wm);
    return f;
}

int platform_replace(const char *from, const char *to)
{
    return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING) != 0;
}

/* Stats the open file, not the directory entry: a hard link's entry can
   carry a stale size. */
int platform_stat(const char *path, int *is_dir, unsigned long long *size, long long *mtime)
{
    wchar_t *wp = wide(path);
    BY_HANDLE_FILE_INFORMATION fi;
    HANDLE h;
    int ok;

    if (wp == NULL)
        return 0;
    h = CreateFileW(wp, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS, NULL);
    free(wp);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    ok = GetFileInformationByHandle(h, &fi) != 0;
    CloseHandle(h);
    if (!ok)
        return 0;
    if (is_dir != NULL)
        *is_dir = (fi.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    if (size != NULL)
        *size = ((unsigned long long)fi.nFileSizeHigh << 32) | fi.nFileSizeLow;
    if (mtime != NULL)
        *mtime = (long long)((((unsigned long long)fi.ftLastWriteTime.dwHighDateTime << 32) |
                              fi.ftLastWriteTime.dwLowDateTime) / 10000000ULL);
    return 1;
}

int platform_list_dir(const char *path, platform_dir_fn fn, void *arg)
{
    char pattern[1100], name[1100];
    wchar_t *wp;
    WIN32_FIND_DATAW fd;
    HANDLE find;

    snprintf(pattern, sizeof(pattern), "%s/*", path);
    wp = wide(pattern);
    if (wp == NULL)
        return 0;
    find = FindFirstFileW(wp, &fd);
    free(wp);
    if (find == INVALID_HANDLE_VALUE)
        return 0;
    do {
        if (WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, name, (int)sizeof(name), NULL, NULL) <= 0)
            continue;
        if (strcmp(name, ".") != 0 && strcmp(name, "..") != 0)
            fn(name, arg);
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return 1;
}
#else
#include <dirent.h>

FILE *platform_fopen(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int platform_replace(const char *from, const char *to)
{
    return rename(from, to) == 0;
}

int platform_stat(const char *path, int *is_dir, unsigned long long *size, long long *mtime)
{
    struct stat st;

    if (stat(path, &st) != 0)
        return 0;
    if (is_dir != NULL)
        *is_dir = S_ISDIR(st.st_mode);
    if (size != NULL)
        *size = (unsigned long long)st.st_size;
    if (mtime != NULL)
        *mtime = (long long)st.st_mtime;
    return 1;
}

int platform_list_dir(const char *path, platform_dir_fn fn, void *arg)
{
    DIR *d = opendir(path);
    struct dirent *e;

    if (d == NULL)
        return 0;
    while ((e = readdir(d)) != NULL)
        if (strcmp(e->d_name, ".") != 0 && strcmp(e->d_name, "..") != 0)
            fn(e->d_name, arg);
    closedir(d);
    return 1;
}
#endif
