# LibreMaterials for scripts and AI agents

The open window is driven with `librematerials-cli --remote COMMAND [arguments]`. Without a window,
`LibreMaterials SAMPLE.lmproj|SAMPLE.lmsample|--example --export FILE.json|FILE.txt` writes the result of a sample.

The window listens on a local socket from the start (same user, same computer only). Every button, menu entry, box and table has its
command, and what a command does is seen in the window. Answers are JSON: `"ok":true` with the result, or `"ok":false` with `error` and,
where there is a question, `choices`. Exit code: 0 done, 1 refused, 2 no window. The window opened first has the socket.
`LIBREMATERIALS_REMOTE` sets another socket name for both.

    librematerials-cli --remote help                      # all commands, arguments, examples
    librematerials-cli --remote open example              # the simulated example sample
    librematerials-cli --remote new "powder" chemistry=LFP
    librematerials-cli --remote add scan.xy tga/run.txt   # files for the sample shown; part=NAME for a file with several samples
    librematerials-cli --remote import data/batch1        # a new sample from a folder, as the dialog suggests it
    librematerials-cli --remote table                     # the table on the page shown, as in the window
    librematerials-cli --remote select 2                  # a row; the answer is the panel at the right
    librematerials-cli --remote method 3 XRD              # right-click ▸ This is…; also move, gas, remove, field, openfile
    librematerials-cli --remote made heated done="heated in air"
    librematerials-cli --remote view compounds            # data, compounds, compare
    librematerials-cli --remote results                   # all methods together, as File ▸ Export results
    librematerials-cli --remote save sample.lmproj        # an existing file is a question: add --replace
    librematerials-cli --remote search LiFePO4 --online   # goes online only with --online; then search list, search add N
    librematerials-cli --remote picture window.png

- `state`: `example` is true for the example and for a saved copy of it (simulated data); `not_shown` lists what a newer version wrote that this one does not show (kept and saved unchanged).
- Unsaved changes are a question: `save`, or the same command with `--discard`.
- Rows are counted from 1, as shown; `table` first. Files folded away below the table come with `silent show`.
- In `results`, read `all_methods_valid`, `all_methods_why` and `all_methods_notes` before the amounts; an amount can hold only under a condition ("if no carbon black").
- The commands are listed once, in `src/gui/remote.cpp`. A new control needs its `commands` property; the test `window-remote` fails without it.
- `quit` answers `"closing":true`; until the window has closed every command but `state` and `help` is refused with `closing`. If the
  close is dropped (a dialog opened, or the sample changed in the window), `state` says why in `quit`.
- After `close` has closed a dialog, commands are refused with `busy` until the window action that showed it has returned; ask again.
- A file is written new: if one appeared meanwhile, or the name is a link, it is refused. `--replace` writes over it in one step.
- At most 8 connections at once; a command not complete within 10 s drops its connection.

## Known limits

- Unix: the socket's private folder is checked once; a folder above it that another account may change could swap it before the socket is made (the same in all our programs).
- Windows: the CLI does not check who serves the pipe; another account that made the pipe first would receive the commands (the same in all our programs).
