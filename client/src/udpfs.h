/* Serves disc images to the console over UDPFS, a block protocol on a
   reliable transport over UDP. Read only, one console at a time, on
   its own thread. */
#ifndef XERABORA_UDPFS_H
#define XERABORA_UDPFS_H

/* The folder served to the console. Call before udpfs_start. */
void udpfs_set_root(const char *dir);
const char *udpfs_root(void);

/* Starts the server thread. Returns 0, or -1 without a free port. The
   folder may be set or changed later. */
int udpfs_start(void);

/* Opens an image by its path inside the folder and closes the one
   opened before. Returns the handle the console requests it by, or -1;
   *size gets the size in bytes. */
int udpfs_pin(const char *rel, unsigned long long *size);

/* Packets sent ahead of the console's last confirmation, 1 to 60. */
void udpfs_set_window(int n);
int udpfs_window(void);
/* Writes the stats lines within a second, whatever their period. */
void udpfs_flush_stats(void);

/* Counters since the start, for the log and the page. */
void udpfs_stats(unsigned long long *bytes, unsigned *reads, unsigned *resent);

#endif
