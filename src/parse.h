#ifndef PARSE_H
#define PARSE_H

#define MAX_LINE 1024
#define MAX_ARGS 64
#define MAX_CMDS 16

struct command {
    char *argv[MAX_ARGS + 1];   /* NULL-terminated for execvp */
    int argc;
    char *infile;               /* < file */
    char *outfile;              /* > file or >> file */
    int append;                 /* 1 if >> */
};

struct pipeline {
    struct command cmds[MAX_CMDS];
    int ncmds;
    int background;             /* line ended with & */
    char buf[MAX_LINE * 2];     /* token text lives here */
};

/* Parse one input line into a pipeline.
 * Returns 0 on success, 1 for an empty line, -1 on a syntax error
 * (an error message has already been printed). */
int parse_line(const char *line, struct pipeline *pl);

#endif
