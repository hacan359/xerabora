/*
  Requests from the console: discovery, image lookup, watch list chunks.
  Also the table mapping game serials to image hashes, persisted in the
  config directory so a client restart mid-game needs no new image check.
*/
#ifndef XERABORA_CONSOLE_H
#define XERABORA_CONSOLE_H

#include <stddef.h>

#include "platform.h"
#include "rc_client.h"

/* Loads the saved serial-to-hash table. */
void console_load_games(void);

/* Remember that <serial> runs the image with <hash>. */
void console_remember_game(const char *serial, const char *hash);
const char *console_hash_for(const char *serial);

/* Handles a request packet if it is one. Returns 0 when the packet is
   telemetry, 1 for a handled or ignored request, 2 for a discovery
   request (the console has just found this PC). */
int console_serve(sock_t sock, const char *pkt, size_t len,
                  const struct sockaddr_in *from, rc_client_t *client);

/* The set for an image hash, for the game the console is running.
   Returns 1 when its watch list is ready (rc_client holds that game),
   0 when a load is in flight or was just started, -1 when the hash
   failed recently; *reason then says why. Never blocks. */
int console_request_set(rc_client_t *client, const char *hash, const char **reason);

/* True while the worker loads a set. The main loop then leaves rc_client
   and the watch list alone: no frames, no idle, no page state from it. */
int console_ident_busy(void);

/* Forgets the list built for the console; the next request builds it
   again. */
void console_forget_set(void);

/* True from an OK answer until the console has taken the last chunk of
   the watch list, at most ten seconds. */
int console_transfer_active(void);

/* Picks up a finished load: returns 1 once per job with its hash and
   outcome, 0 when nothing finished. Call from the main loop; the
   worker's results are visible only after this. */
int console_ident_collect(char *hash, size_t hash_size, int *ok, char *reason, size_t reason_size);

/* Tell the console an achievement unlocked, so it can show a notice over
   the game. Goes to the address discovery recorded; returns 0 when no
   console has been discovered yet. */
int console_notify_unlock(unsigned id, unsigned points);
/* The TV notice switch: off keeps every unlock on the page only. */
void console_set_notice(int on);
int console_notice(void);
/* Asks the console to leave the game for the loader menu, the way the
   in-game reset combo does. 1 when sent, 0 with no console address. */
int console_send_reset(void);

/* Sends the console a request for a whole snapshot: see snapshot_needs_whole(). */
void console_send_whole(void);

/* Tries the list for a console with the other number of pointer chains
   when a snapshot's size, bytes, does not match. 1 when that one fits. */
int console_refit(rc_client_t *client, unsigned int bytes);

/* 1 once a console has named its address. */
int console_known(void);
/* Sends one text line to the console's address and its subnet. 1 when
   sent. */
int console_send_text(const char *text);

/* The console started a game: the proof of the last one is dropped. */
void console_game_started(void);

/* 1 once after the state of the console's proof changed. */
int console_take_mode_change(void);
/* Sends one gamepad state to the console: buttons in libpad bit order,
   set bit = pressed, and four stick axes, 0x80 at rest. 1 when sent, 0
   with no console address. */
int console_send_pad(unsigned seq, unsigned buttons, const unsigned char axes[4]);
int console_send_badge_chunk(const unsigned char *px, int idx);

/* Any packet from the console names its address: a client started while
   the game already runs sees no discovery, only telemetry. */
void console_learn(sock_t sock, const struct sockaddr_in *from);

#endif
