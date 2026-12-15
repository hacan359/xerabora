#include "hardcore.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "log.h"
#include "rhash/md5.h"

#ifndef XERABORA_BUILD_KEY
#define XERABORA_BUILD_KEY ""
#endif

static const char g_key[] = XERABORA_BUILD_KEY;
static char g_name[24]; /* the key's part before the colon */
static int g_wanted = 0;
static int g_seen = 0; /* the running game's proof has arrived */
static int g_ok = 0;
static int g_mods = 0;
static char g_agent[56]; /* "<name>/<version>" while the proof holds */

static void md5_hex(const char *a, const char *b, char out[33])
{
    static const char hex[] = "0123456789abcdef";
    md5_state_t md5;
    md5_byte_t digest[16];
    int i;

    md5_init(&md5);
    md5_append(&md5, (const md5_byte_t *)a, (int)strlen(a));
    md5_append(&md5, (const md5_byte_t *)b, (int)strlen(b));
    md5_finish(&md5, digest);
    for (i = 0; i < 16; i++) {
        out[i * 2] = hex[digest[i] >> 4];
        out[i * 2 + 1] = hex[digest[i] & 15];
    }
    out[32] = '\0';
}

void hardcore_init(void)
{
    const char *colon = strchr(g_key, ':');
    size_t n = colon != NULL ? (size_t)(colon - g_key) : 0;

    if (n >= sizeof(g_name))
        n = sizeof(g_name) - 1;
    memcpy(g_name, g_key, n);
    g_name[n] = '\0';
    g_wanted = hardcore_available() && config_load_hardcore();
}

int hardcore_available(void)
{
    return g_key[0] != '\0';
}

int hardcore_wanted(void)
{
    return g_wanted;
}

void hardcore_set_wanted(int on)
{
    g_wanted = hardcore_available() && on;
    config_save_hardcore(g_wanted);
}

/* 1 for a version of 1 to 24 letters, digits, dots and hyphens. */
static int version_ok(const char *v)
{
    size_t n = strlen(v);

    return n >= 1 && n <= 24 && strspn(v, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-") == n;
}

int hardcore_console(const char *serial, const char *hash, const char *mods, const char *proof, const char *version)
{
    char agent[sizeof(g_agent)] = "";
    int ok = 0, m = 0, changed;

    if (hardcore_available() && mods != NULL && proof != NULL && version != NULL && strlen(mods) == 2 &&
        version_ok(version)) {
        char text[160], want[33];

        snprintf(text, sizeof(text), ":%s:%s:%s:%s", serial, hash, mods, version);
        md5_hex(g_key, text, want);
        ok = strcmp(want, proof) == 0;
        m = (int)strtol(mods, NULL, 16);
        if (ok)
            snprintf(agent, sizeof(agent), "%s/%s", g_name, version);
    }
    changed = !g_seen || ok != g_ok || m != g_mods || strcmp(agent, g_agent) != 0;
    if (changed && hardcore_available() && !ok) {
        if (proof == NULL)
            log_info("hardcore: the console sent no proof");
        else
            log_info("hardcore: the console's proof does not match, agent version %s", version != NULL ? version : "none");
    }
    g_seen = 1;
    g_ok = ok;
    g_mods = m;
    snprintf(g_agent, sizeof(g_agent), "%s", agent);
    return changed;
}

void hardcore_console_reset(void)
{
    g_seen = 0;
    g_ok = 0;
    g_mods = 0;
    g_agent[0] = '\0';
}

int hardcore_console_seen(void)
{
    return g_seen;
}

int hardcore_console_ok(void)
{
    return g_ok;
}

int hardcore_active(void)
{
    return g_wanted && g_ok && g_mods == 0;
}

const char *hardcore_why(void)
{
    if (!hardcore_available())
        return "build";
    if (!g_wanted)
        return "off";
    if (!g_ok)
        return "console";
    if (g_mods != 0)
        return "mods";
    return "";
}

const char *hardcore_agent_word(void)
{
    return g_agent;
}
