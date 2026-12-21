# myshell

A lightweight POSIX Unix shell written in C11, built to practice Linux systems programming (`fork`, `execvp`, `waitpid`, `pipe`, `dup2`, `open`, and `sigaction`).

## Features
- **Interactive REPL:** `myshell> ` prompt with clean `Ctrl+D` (EOF) exit
- **Built-in Commands:**
  - `cd [dir]` — changes working directory via `chdir()` (defaults to `$HOME` when no directory is given)
  - `pwd` — prints current working directory via `getcwd()`
  - `help` — displays supported commands
  - `exit` — terminates the shell
- **External Commands:** Launches programs on `$PATH` using `fork()`, `execvp()`, and `waitpid()`
- **I/O Redirection:** Supports `<` (input) and `>` (output, truncated/created with `0644`), including combining both on the same command
- **Pipes:** Connects two commands (`cmd1 | cmd2`) via `pipe()` and `dup2()` (also works alongside `<` and `>`)
- **Signal Handling:** Uses POSIX `sigaction()` so the shell ignores `SIGINT` (`Ctrl+C`) while foreground child processes receive default termination behavior

## Build & Run
```bash
make
./myshell
```

Or compile manually:
```bash
gcc -Wall -Wextra -g -O0 -std=c11 myshell.c -o myshell
```

Clean build artifacts:
```bash
make clean
```

## Example Usage
```text
myshell> pwd
myshell> cd
myshell> ls -la > out.txt
myshell> wc -l < myshell.c
myshell> grep int < myshell.c > hits.txt
myshell> cat hits.txt
myshell> ls -la | grep myshell.c
myshell> sleep 10   # press Ctrl+C: kills sleep, keeps myshell alive
myshell> exit
```
*(Note: Keep spaces around `|`, `<`, and `>` tokens.)*
