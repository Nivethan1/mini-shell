#ifndef EXECUTE_H
#define EXECUTE_H

#include "parse.h"

/* Run a parsed pipeline. Returns the exit status of the last command. */
int run_pipeline(struct pipeline *pl);

/* Collect finished background jobs and report them. Call before each prompt. */
void reap_background(void);

/* Set $PWD to the current directory at startup, unless the inherited $PWD
 * already names it (so a logical path through a symlink is kept). */
void shell_init_pwd(void);

/* Returns 1 if the shell should exit (after the exit built-in). */
int shell_should_exit(void);
int shell_exit_code(void);

#endif
