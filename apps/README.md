# Files, edit and link

Three programs for the terminal, written in LOGIC 66. `make` builds them. In Mondas WC they are Super F, Super E and Super N, or Alt in a window. They also work in any other terminal.

## Files

`apps/files [folder [folder]]` shows two folders side by side.

| Keys | What they do |
|---|---|
| Enter | Opens a folder here, text in the editor, and anything else with whatever program is for it |
| Backspace | Goes to the folder outside, or out of what was found |
| Tab | Goes to the other side |
| F2 | Finds names below this folder |
| F3 | Finds what files below this folder say. Enter then opens one at that line |
| F4 | Edits |
| F5, F6 | Copies or moves to the other side, or to whatever is typed. F6 also renames |
| F7 | Makes a folder |
| F8 | Puts things in the trash |
| Space | Marks one, so that the keys above mean everything marked |
| Dot | Shows names that begin with a dot, and searches them too |
| A letter | Goes to the next name beginning with it |
| F10 | Off |

Escape stops a search and keeps what it has found. Files over 4 MiB are not searched inside. Nothing is deleted for good: what is removed or replaced goes to the usual trash, where other programs can put it back.

## Edit

`apps/edit [file [line]]`

The keys are along the bottom, and are the ones most editors have. Shift with a key that moves selects. F9 saves a LOGIC 66 file, checks it, and goes to the first mistake.

- Saving replaces the file in one step, so there is never half of one. If another program has changed it since, it asks first.
- What isn't saved is kept aside after two seconds without typing. If the window is closed or the machine stops, it is offered back the next time.
- Copying reaches other programs too, if the terminal allows it. Pasting from them is the terminal's own key: Ctrl Shift V in `foot`.
- It edits UTF-8 text only. Wide characters, as in Chinese, are counted as one place, so lines with them are drawn askew.

## Link

`apps/link`

Finds networks without a cable, strongest first, and joins them. It asks `wpa_supplicant` for everything, through `wpa_cli`, and that has to be running: in Mondas, `WIRELESS.ENABLE` sees to it. Elsewhere, whatever already looks after the network should be left to it.

| Keys | What they do |
|---|---|
| Enter | Joins one, asking for its password the first time. It is remembered |
| F5 | Looks again |
| F6 | Leaves the network it is on |
| F8 | Forgets one |
| F10 | Off |

It can't join the sort that wants a name as well as a password, as a university's does.

`tests/run.py` works them as somebody at the keys would.
