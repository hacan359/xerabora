#include "ra.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "console.h"
#include "diag.h"
#include "hardcore.h"
#include "discord.h"
#include "rc_client_internal.h"
#include "http.h"
#include "log.h"
#include "platform.h"
#include "sound.h"
#include "webui.h"
#include "version.h"
#include "watchlist.h"

static char g_user_agent[96];
/* The same line for the log, the agent's name left out. */
static char g_user_agent_shown[96];

/* ---- Server transport ---------------------------------------------- */

static int g_dry_run = 0;

void ra_set_dry_run(int on)
{
    g_dry_run = on;
}

/* Copies a post body with the token and the password starred out. */
static void masked_post(const char *post, char *out, size_t size)
{
    size_t n = 0;

    while (post != NULL && *post != '\0' && n + 5 < size) {
        const char *amp = strchr(post, '&');
        size_t len = amp != NULL ? (size_t)(amp - post) : strlen(post);

        if (strncmp(post, "t=", 2) == 0 || strncmp(post, "p=", 2) == 0) {
            n += (size_t)snprintf(out + n, size - n, "%.2s***", post);
        } else {
            if (len > size - n - 2)
                len = size - n - 2;
            memcpy(out + n, post, len);
            n += len;
        }
        if (amp == NULL)
            break;
        out[n++] = '&';
        post = amp + 1;
    }
    out[n] = '\0';
}

/* The number after "<name>=" in a post body, 0 when it is not there. */
static unsigned post_number(const char *post, const char *name)
{
    size_t len = strlen(name);

    while (post != NULL && *post != '\0') {
        if (strncmp(post, name, len) == 0 && post[len] == '=')
            return (unsigned)strtoul(post + len + 1, NULL, 10);
        post = strchr(post, '&');
        if (post != NULL)
            post++;
    }
    return 0;
}

/* A dry run answers an unlock or a leaderboard entry here instead of
   sending it. Returns 1 when the request was answered. */
static int dry_answer(const rc_api_request_t *request, const char *shown, rc_client_server_callback_t callback,
                      void *callback_data)
{
    rc_api_server_response_t resp;
    char body[400];
    const char *post = request->post_data != NULL ? request->post_data : "";

    if (strncmp(post, "r=awardachievement", 18) == 0) {
        snprintf(body, sizeof(body),
                 "{\"Success\":true,\"Score\":0,\"SoftcoreScore\":0,\"AchievementID\":%u,\"AchievementsRemaining\":0}",
                 post_number(post, "a"));
    } else if (strncmp(post, "r=submitlbentry", 15) == 0) {
        snprintf(body, sizeof(body),
                 "{\"Success\":true,\"Response\":{\"Score\":%u,\"BestScore\":%u,"
                 "\"RankInfo\":{\"Rank\":1,\"NumEntries\":\"1\"},\"TopEntries\":[]}}",
                 post_number(post, "s"), post_number(post, "s"));
    } else {
        return 0;
    }

    log_info("dry run, not sent: %s", shown);
    log_info("dry run, User-Agent: %s", g_user_agent_shown);
    memset(&resp, 0, sizeof(resp));
    resp.body = body;
    resp.body_length = strlen(body);
    resp.http_status_code = 200;
    callback(&resp, callback_data);
    return 1;
}

/* The last answer of the RA server with a game's set, as received. */
static char *g_set_raw = NULL;
static size_t g_set_raw_len = 0;

const char *ra_set_raw(size_t *length)
{
    *length = g_set_raw_len;
    return g_set_raw;
}

void ra_set_forget(void)
{
    free(g_set_raw);
    g_set_raw = NULL;
    g_set_raw_len = 0;
}

/* Returns 1 when the request names this API call. */
static int request_is(const rc_api_request_t *request, const char *call)
{
    const char *p = request->post_data != NULL ? request->post_data : "";
    size_t n = strlen(call);

    for (; (p = strstr(p, "r=")) != NULL; p += 2) {
        if ((p == request->post_data || p[-1] == '&') && strncmp(p + 2, call, n) == 0 &&
            (p[2 + n] == '&' || p[2 + n] == '\0'))
            return 1;
    }
    return 0;
}

/* Keeps a copy of the answer to a request for a game's set. */
static void keep_set(const rc_api_request_t *request, const struct http_response *r)
{
    if (r->status != 200 || r->length == 0)
        return;
    if (!request_is(request, "achievementsets") && !request_is(request, "patch"))
        return;
    ra_set_forget();
    g_set_raw = (char *)malloc(r->length);
    if (g_set_raw == NULL)
        return;
    memcpy(g_set_raw, r->body, r->length);
    g_set_raw_len = r->length;
}

static void server_call(const rc_api_request_t *request, rc_client_server_callback_t callback,
                        void *callback_data, rc_client_t *client)
{
    struct http_response r;
    rc_api_server_response_t resp;
    char shown[700] = "";

    (void)client;
    memset(&resp, 0, sizeof(resp));

    if (log_trace_enabled() || g_dry_run)
        masked_post(request->post_data, shown, sizeof(shown));
    if (g_dry_run && dry_answer(request, shown, callback, callback_data))
        return;
    if (log_trace_enabled()) {
        log_trace("-> %s %s", request->url, shown);
        log_trace("   User-Agent: %s", g_user_agent_shown);
    }

    if (http_request(request->url, request->post_data, request->content_type, g_user_agent, &r) != 0) {
        log_trace("<- transport failure");
        resp.http_status_code = -1;
        resp.body = "";
        resp.body_length = 0;
        callback(&resp, callback_data);
        free(r.body);
        return;
    }

    log_trace("<- HTTP %d, %u bytes", r.status, (unsigned)r.length);
    /* Short bodies are shown, except the login reply, which carries the token. */
    if (log_trace_enabled() && r.length > 0 && r.length < 400 && strstr(r.body, "\"Token\"") == NULL)
        log_trace("   %s", r.body);

    keep_set(request, &r);
    resp.body = r.body;
    resp.body_length = r.length;
    resp.http_status_code = r.status;
    callback(&resp, callback_data);
    free(r.body);
}

/* ---- Events ---------------------------------------------------------- */

static void on_log(const char *message, const rc_client_t *client)
{
    (void)client;
    log_trace("rc: %s", message);
}

/* The last unlock, for the small icon of the Discord presence. */
static char g_unlock_badge[192];
static char g_unlock_title[128];
static time_t g_unlock_at;

static void on_event(const rc_client_event_t *event, rc_client_t *client)
{
    (void)client;

    switch (event->type) {
        case RC_CLIENT_EVENT_ACHIEVEMENT_TRIGGERED:
            if (event->achievement->id >= WEBUI_WARNING_ACH_ID) {
                log_warn("%s: %s", event->achievement->title,
                         event->achievement->description);
                break;
            }
            log_info("");
            log_info("Achievement unlocked: %s (%u points)",
                     event->achievement->title, event->achievement->points);
            log_info("    %s", event->achievement->description);
            log_info("");
            diag_report_unlock(client, event->achievement->id);
            diag_note_unlock(client, event->achievement->id);
            if (rc_client_achievement_get_image_url(event->achievement, RC_CLIENT_ACHIEVEMENT_STATE_UNLOCKED,
                                                    g_unlock_badge, sizeof(g_unlock_badge)) != RC_OK)
                g_unlock_badge[0] = '\0';
            snprintf(g_unlock_title, sizeof(g_unlock_title), "%s", event->achievement->title);
            g_unlock_at = time(NULL);
            sound_play(SOUND_ACHIEVEMENT);
            console_notify_unlock(event->achievement->id, event->achievement->points);
            webui_note_unlock(event->achievement->id, event->achievement->title,
                              event->achievement->badge_name, event->achievement->points);
            webui_write_obs(client);
            break;
        case RC_CLIENT_EVENT_GAME_COMPLETED:
            log_info("All achievements of this game unlocked");
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_STARTED:
            log_info("leaderboard attempt: %s", event->leaderboard->title);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_FAILED:
            log_info("leaderboard attempt dropped: %s", event->leaderboard->title);
            break;
        case RC_CLIENT_EVENT_LEADERBOARD_SUBMITTED:
            log_info("leaderboard result %s: %s (softcore, not posted to the site)",
                     event->leaderboard->tracker_value, event->leaderboard->title);
            break;
        case RC_CLIENT_EVENT_SERVER_ERROR:
            log_error("server: %s", event->server_error->error_message);
            break;
        case RC_CLIENT_EVENT_DISCONNECTED:
            log_warn("connection to the server lost, unlocks are queued and retried");
            sound_play(SOUND_DISCONNECT);
            break;
        case RC_CLIENT_EVENT_RESET:
            log_info("hardcore is on: achievements start over");
            break;
        case RC_CLIENT_EVENT_RECONNECTED:
            log_info("connection restored, queued unlocks sent");
            break;
        default:
            break;
    }
}

/* "<name>/<version> (Windows) xerabora/2.6.0" when the console's proof
   holds: the agent, the system, the client. "xerabora/2.6.0 (Windows)"
   otherwise. The log gets the agent masked. */
static void set_user_agent(void)
{
    const char *word = hardcore_agent_word();

    if (word[0] == '\0') {
        snprintf(g_user_agent, sizeof(g_user_agent), "%s/%s (%s)", XERABORA_NAME, XERABORA_VERSION, XERABORA_OS);
        snprintf(g_user_agent_shown, sizeof(g_user_agent_shown), "%s", g_user_agent);
        return;
    }
    snprintf(g_user_agent, sizeof(g_user_agent), "%s (%s) %s/%s", word, XERABORA_OS, XERABORA_NAME, XERABORA_VERSION);
    snprintf(g_user_agent_shown, sizeof(g_user_agent_shown), "*** (%s) %s/%s", XERABORA_OS, XERABORA_NAME,
             XERABORA_VERSION);
}

static int g_hardcore_now = 0;
static int g_said_held = 0;

int ra_hardcore_now(void)
{
    return g_hardcore_now;
}

int ra_apply_mode(rc_client_t *client)
{
    int want = hardcore_active();

    set_user_agent();
    if (!hardcore_console_seen())
        g_said_held = 0;
    if ((rc_client_get_hardcore_enabled(client) != 0) == want) {
        /* Once per game: why the switch is on and the mode is not. */
        if (!want && hardcore_wanted() && hardcore_console_seen() && !g_said_held) {
            g_said_held = 1;
            log_info("hardcore off (%s)", hardcore_why());
        }
        return 0;
    }
    rc_client_set_hardcore_enabled(client, want);
    g_hardcore_now = want;
    g_said_held = !want;
    if (want) {
        /* A loaded game is reset for the new mode. */
        if (rc_client_get_game_info(client) != NULL)
            rc_client_reset(client);
        log_info("hardcore on");
    } else {
        log_info("hardcore off (%s)", hardcore_why());
    }
    return want;
}

/* ---- Client ---------------------------------------------------------- */

rc_client_t *ra_create(void)
{
    rc_client_t *client = rc_client_create(watchlist_read_memory, server_call);

    if (client == NULL)
        return NULL;

    set_user_agent();

#ifdef XERABORA_TESTS
    /* A stand-in server for test/ps2, in a build made with TESTS=1. */
    if (getenv("XERABORA_TEST_HOST") != NULL) {
        rc_client_set_host(client, getenv("XERABORA_TEST_HOST"));
        rc_api_set_host(getenv("XERABORA_TEST_HOST"));  /* for the requests games.c makes */
    }
#endif

    /* Memory arrives in snapshots; rcheevos may read only inside
       do_frame, when a complete snapshot is in place. */
    rc_client_set_allow_background_memory_reads(client, 0);

    /* Softcore until the console's proof arrives: ra_apply_mode. */
    rc_client_set_hardcore_enabled(client, 0);
    /* Softcore normally deactivates leaderboards. Keep them running for
       the live trackers; rc_client still refuses to submit entries in
       softcore, so nothing reaches the site. No public setter in v12.4. */
    client->state.allow_leaderboards_in_softcore = 1;

    rc_client_set_event_handler(client, on_event);
    if (log_trace_enabled())
        rc_client_enable_logging(client, RC_CLIENT_LOG_LEVEL_VERBOSE, on_log);

    return client;
}

void ra_destroy(rc_client_t *client)
{
    rc_client_destroy(client);
}

/* ---- Login ----------------------------------------------------------- */

struct pending
{
    int done;
    int result;
};

static void on_login(int result, const char *error_message, rc_client_t *client, void *ud)
{
    struct pending *w = (struct pending *)ud;

    (void)client;
    w->done = 1;
    w->result = result;
    if (result != RC_OK)
        log_error("login failed: %s", error_message ? error_message : "no details");
}

/* server_call is blocking, so the callback has run by the time
   rc_client_begin_login_* returns. */
static int finish_login(rc_client_t *client, struct pending *w)
{
    if (!w->done)
        return RC_API_FAILURE;
    if (w->result == RC_OK)
        log_info("logged in as %s", rc_client_get_user_info(client)->display_name);
    return w->result;
}

int ra_login_with_token(rc_client_t *client, const char *user, const char *token)
{
    struct pending w = {0, RC_OK};

    rc_client_begin_login_with_token(client, user, token, on_login, &w);
    return finish_login(client, &w);
}

int ra_login_with_password(rc_client_t *client, const char *user, const char *password)
{
    struct pending w = {0, RC_OK};

    rc_client_begin_login_with_password(client, user, password, on_login, &w);
    return finish_login(client, &w);
}

/* ---- Game ------------------------------------------------------------ */

static char g_loaded_hash[33] = "";
static struct pending g_game = {0, RC_NO_GAME_LOADED};

static void on_game_loaded(int result, const char *error_message, rc_client_t *client, void *ud)
{
    (void)ud;
    g_game.done = 1;
    g_game.result = result;

    if (result == RC_OK) {
        const rc_client_game_t *game = rc_client_get_game_info(client);

        log_info("game identified: %s (id %u)", game->title, game->id);
    } else {
        log_warn("game not identified: %s", error_message ? error_message : "no details");
    }
}

int ra_load_game(rc_client_t *client, const char *hash)
{
    int i;

    if (strcmp(g_loaded_hash, hash) == 0 && g_game.result == RC_OK)
        return 1;

    g_game.done = 0;
    g_game.result = RC_NO_GAME_LOADED;
    g_loaded_hash[0] = '\0';
    watchlist_set_have_values(0);

    log_info("asking RetroAchievements about image %s", hash);
    rc_client_begin_load_game(client, hash, on_game_loaded, NULL);

    /* With background memory reads disabled rcheevos defers activation
       until an idle call, because activation reads memory. Without the
       idle loop the load callback never fires. */
    for (i = 0; i < 200 && !g_game.done; i++) {
        rc_client_idle(client);
        platform_sleep_ms(50);
    }

    if (g_game.result != RC_OK)
        return 0;

    snprintf(g_loaded_hash, sizeof(g_loaded_hash), "%s", hash);
    return 1;
}

void ra_unload_game(rc_client_t *client)
{
    rc_client_unload_game(client);
    g_loaded_hash[0] = '\0';
    g_game.done = 0;
    g_game.result = RC_NO_GAME_LOADED;
    watchlist_set_have_values(0);
}

int ra_last_load_result(void)
{
    return g_game.result;
}

const char *ra_user_agent(void)
{
    if (g_user_agent[0] == '\0')
        set_user_agent();
    return g_user_agent;
}

const char *ra_loaded_hash(void)
{
    return g_loaded_hash;
}

int ra_game_summary(rc_client_t *client, char *title, size_t title_size,
                    unsigned *total, unsigned *unlocked, unsigned *unsupported)
{
    const rc_client_game_t *game = rc_client_get_game_info(client);
    rc_client_user_game_summary_t sum;

    if (game == NULL || g_game.result != RC_OK)
        return 0;
    rc_client_get_user_game_summary(client, &sum);
    snprintf(title, title_size, "%s", game->title ? game->title : "");
    *total = sum.num_core_achievements;
    *unlocked = sum.num_unlocked_achievements;
    /* rcheevos' own count (unreadable static addresses) plus the
       pointer readers, which stay active but cannot unlock here. */
    *unsupported = sum.num_unsupported_achievements + (unsigned)watchlist_indirect_count();
    return 1;
}

/* How long the last unlock stays on the Discord presence, seconds. */
#define PRESENCE_UNLOCK_HOLD 60

void ra_presence(rc_client_t *client)
{
    const rc_client_game_t *game = rc_client_get_game_info(client);
    const rc_client_user_t *user = rc_client_get_user_info(client);
    rc_client_user_game_summary_t sum;
    struct discord_presence p;
    char line[256] = "", progress[64], game_url[96], profile[192] = "";

    if (game == NULL || g_game.result != RC_OK) {
        discord_set(NULL);
        return;
    }

    memset(&p, 0, sizeof(p));
    rc_client_get_user_game_summary(client, &sum);
    snprintf(progress, sizeof(progress), "%u of %u achievements",
             (unsigned)sum.num_unlocked_achievements, (unsigned)sum.num_core_achievements);
    rc_client_get_rich_presence_message(client, line, sizeof(line));
    snprintf(game_url, sizeof(game_url), "https://retroachievements.org/game/%u", (unsigned)game->id);
    if (user != NULL && user->display_name != NULL)
        snprintf(profile, sizeof(profile), "https://retroachievements.org/user/%s", user->display_name);

    p.title = game->title;
    p.state = line[0] != '\0' ? line : progress;
    p.game_url = game_url;
    p.icon_url = game->badge_url;
    p.icon_text = progress;
    p.profile_url = profile;
    if (g_unlock_badge[0] != '\0' && time(NULL) - g_unlock_at < PRESENCE_UNLOCK_HOLD) {
        p.badge_url = g_unlock_badge;
        p.badge_text = g_unlock_title;
    }
    discord_set(&p);
}

void ra_log_summary(rc_client_t *client)
{
    rc_client_user_game_summary_t sum;

    rc_client_get_user_game_summary(client, &sum);
    log_info("achievements: %u total, %u unlocked, %u cannot unlock here (pointer chains)",
             sum.num_core_achievements, sum.num_unlocked_achievements,
             sum.num_unsupported_achievements + (unsigned)watchlist_indirect_count());
}
