#ifndef TARN_CONFIG_H
#define TARN_CONFIG_H

/** The config file in the machine-state place; it holds one line, `root <folder>`, the root `--root` last gave. */
#define TARN_CONFIG_FILE "config"

/** Reads the remembered root into a new string the caller frees; returns 0, or -1 when none is remembered. */
int tarn_config_read_root(const char *state_folder, char **root);
/** Remembers root, creating the state folder when it is missing; returns 0 when it was written. */
int tarn_config_write_root(const char *state_folder, const char *root);

#endif
