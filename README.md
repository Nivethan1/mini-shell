# mini-shell

A small Unix shell written in C. It runs programs, connects them with pipes,
redirects input and output to files, runs jobs in the background, and handles
Ctrl-C without dying.

I wanted to understand what actually happens between typing a command and
seeing its output, and the only real way to find out was to write the part in
the middle myself.

```
mini-shell> cat notes.txt | grep todo | wc -l > count.txt
mini-shell> cat count.txt
4
mini-shell> sleep 10 &
[4821]
mini-shell> cd ..
```

## Features

- Runs any program on the `PATH`, with arguments
- Single and double quotes (`echo "a | b"` prints `a | b`)
- Pipes with any number of stages: `a | b | c`
- Redirection: `<`, `>`, `>>`, including inside pipelines
- Background jobs with `&`; finished jobs are reported before the next prompt
- Built-ins: `cd [dir | -]` (no argument goes to `$HOME`, `cd -` goes back; keeps `$PWD` and `$OLDPWD` up to date and
  resolves `..` by name like other shells), `pwd [-L | -P]` and `exit [code]`
- Ctrl-C kills the running command, not the shell; Ctrl-D exits
- Clear messages for syntax errors (`ls |`, `echo >`, unclosed quotes)

## Building and running

Needs Linux or macOS (on Windows, use WSL) with gcc and make.

```
make
./mini-shell
make test
```

## How it works

The code is split into three files:

- `src/parse.c` turns a line into tokens (words, `|`, `<`, `>`, `>>`, `&`),
  then groups them into a pipeline of commands, each with its own arguments
  and redirect files. Quotes are removed during tokenizing, which is why
  `"a | b"` stays one word instead of becoming a pipe.
- `src/execute.c` runs the pipeline. For each command it calls `fork()`. The
  child uses `dup2()` to point its stdin/stdout at the right pipe ends or
  files, then `execvp()` replaces it with the real program. The parent closes
  its copies of the pipe ends and waits with `waitpid()`.
- `src/main.c` is the read-parse-run loop and the Ctrl-C handler.

Things that took some thought:

- **Closing pipe ends.** If any process keeps the write end of a pipe open,
  the reader never sees end-of-file and the pipeline hangs forever. `yes | head`
  is the test for this: it only finishes if every unused end is closed.
- **Built-ins can't be forked.** `cd` has to run in the shell process itself.
  In a child it would only change the child's directory, which disappears.
- **Ctrl-C.** The terminal sends SIGINT to every process in the foreground
  process group. The shell catches it and keeps going, and children reset it
  to the default so they die. Background jobs get their own process group with
  `setpgid()`, so Ctrl-C doesn't kill them.
- **Zombies.** A finished child stays in the process table until its parent
  waits for it. Background jobs are collected with `waitpid(-1, ..., WNOHANG)`
  before every prompt.

## Testing

`tests/run_tests.sh` pipes commands into the shell and compares the output
(35 cases: quoting, built-ins, redirects, pipes, background jobs and syntax
errors). I also checked it with Valgrind (`--leak-check=full --track-fds=yes`):
no memory errors, nothing leaked, and only the three standard file descriptors
open at exit, which means no pipe ends were left open.

## Limitations

- No variables (`$HOME`, `$?`), globbing (`*.txt`), `&&`/`||`, or `;`
- No job control commands (`jobs`, `fg`, `bg`) and no Ctrl-Z
- Built-ins can't be used inside a pipeline, and ignore `<`/`>` (a redirected `pwd` runs `/bin/pwd` instead)
- Lines are limited to 1023 characters, 64 arguments and 16 piped commands

## Licence

MIT. See [LICENSE](LICENSE).
