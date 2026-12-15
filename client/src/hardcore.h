/*
  Hardcore needs a release client and a release console that runs the
  game unmodified. Both builds carry the same key, "<name>:<secret>";
  the console sends a proof per game.
*/
#ifndef XERABORA_HARDCORE_H
#define XERABORA_HARDCORE_H

/* Loads the switch. Call once at startup. */
void hardcore_init(void);

/* 1 when this build carries a key. */
int hardcore_available(void);

/* The switch from the settings page. Off by default. */
int hardcore_wanted(void);
void hardcore_set_wanted(int on);

/* What the console sent with the running game: RA_MOD_* bits as two
   hex digits, its proof and its version, all NULL from a console that
   sends none.
   Returns 1 when the outcome changed. */
int hardcore_console(const char *serial, const char *hash, const char *mods, const char *proof, const char *version);

/* The console started a game: the earlier proof is dropped. */
void hardcore_console_reset(void);

/* 1 once the proof of the running game has arrived. */
int hardcore_console_seen(void);

/* 1 when the console's proof for the running game holds. */
int hardcore_console_ok(void);

/* 1 when the next frames count as hardcore. */
int hardcore_active(void);

/* Why hardcore is not active: "", "build", "off", "console", "mods". */
const char *hardcore_why(void);

/* The first word of the User-Agent: "<name>/<version>", the key's name
   and the agent's version, when the console's proof holds; "" otherwise. */
const char *hardcore_agent_word(void);

#endif
