/* The disc images in the games folder: a scan hashes every ISO and
   matches it to a RetroAchievements game; a launch opens an image for
   the console and sends the command to start it. */
#ifndef XERABORA_GAMES_H
#define XERABORA_GAMES_H

#include <stddef.h>

/* Sets the folder and starts a scan of it. An empty path clears the
   list. */
void games_set_dir(const char *dir);
const char *games_dir(void);

/* Starts a new scan of the folder. */
void games_rescan(void);

/* Writes the list as JSON: the folder, whether a scan runs, and one
   object per image. Returns the length. */
int games_json(char *out, size_t size);

/* Starts the image at rel (its path inside the folder) on the console.
   Returns 1 when the command went out, 0 when the image is missing or
   the console is not in the menu; *why then holds the reason. */
int games_launch(const char *rel, const char **why);

/* The main loop calls these: a telemetry packet arrived; the console
   sits in the loader menu; the console answered a launch; and once per
   pass. */
void games_note_telemetry(void);
void games_console_in_menu(void);
void games_launch_answer(const char *text);
void games_tick(void);

#endif
