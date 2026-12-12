// Sonic Advance 2 Redux - asset extractor
// Rebuilds every asset of the original game into the source tree, from the player's own ROM.
// The repository only has the list of what goes where (data/manifest.txt, data/fields.bin, data/templates/).
#ifndef REDUX_EXTRACT_H
#define REDUX_EXTRACT_H

// SHA1 of the only ROM accepted: Sonic Advance 2 (USA)
#define RX_ROM_SHA1 "7bcd6a07af7c894746fa28073fe0c0e34408022d"

// called while extracting: done/total steps, and a short description of the current step
typedef void (*rx_progress_fn)(int done, int total, const char *what, void *user);

// returns 1 when the file is the right ROM (and fills sha1_out, 41 chars, if given)
int rx_check_rom(const char *rom_path, char *sha1_out);

// rom_path: the player's ROM. data_dir: tools/redux_extract/data. tree_dir: root of the source tree.
// returns 0 on success; otherwise writes a message into err.
int rx_extract(const char *rom_path, const char *data_dir, const char *tree_dir, rx_progress_fn progress, void *user, char *err,
               int err_len);

#endif
