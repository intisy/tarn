#ifndef TARN_TEST_GIT_H
#define TARN_TEST_GIT_H

/** Runs git in folder with the given arguments (ending with NULL) and returns its first output line, or NULL. */
char *git_in(const char *folder, ...);
/** Runs git with up to four arguments, NULL for the unused ones, counting a failure. */
void run_git(const char *folder, const char *first, const char *second, const char *third, const char *fourth);
/** Writes a file below folder, creating its folders. */
void write_file(const char *folder, const char *relative, const char *content);
/** Writes a file and commits everything in folder. */
void commit_file(const char *folder, const char *relative, const char *content, const char *message);

#endif
