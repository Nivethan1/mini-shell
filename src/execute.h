#ifndef EXECUTE_H
#define EXECUTE_H

#include "parse.h"

/* Run a parsed pipeline. Returns the exit status of the last command. */
int run_pipeline(struct pipeline *pl);

/* Collect finished background jobs and report them. Call before each prompt. */
void reap_background(void);

/* Returns 1 if the shell should exit (after the exit built-in). */
int shell_should_exit(void);
int shell_exit_code(void);

#endif
