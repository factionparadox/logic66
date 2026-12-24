# Krail, files, edit and link

Programs written in LOGIC 66. In Mondas WC, tap Alt and then T, E, I or N. `make` builds the last three, which work in any terminal. `make wc` or `make desktop` builds Krail, the terminal, which works on any Wayland desktop.

## Krail

It has the name of the Cyberman who does the explaining in *The Tenth Planet*.

`apps/krail [--name=NAME] [--title=TITLE] [--folder=FOLDER] [program [words]]`

Without a program it runs your shell. If a program was given and ends with a fault, its window stays until Enter, so that what it said can be read.

| Keys | What they do |
|---|---|
| Ctrl Shift C, Ctrl Shift V | Copies what is selected, and pastes |
| Shift Insert, the middle button | Pastes what is selected, here or anywhere |
| Shift Page Up, Shift Page Down, the wheel | Looks back. Shift Home and Shift End go all the way. It keeps 10,000 lines |
| Ctrl Shift F | Finds something in all of that. Up and Down go to the one before and the one after |
| Ctrl Shift K | Forgets what is behind |
| Ctrl =, Ctrl -, Ctrl 0 | Larger letters, smaller, or as they were |
| Ctrl Shift T, Ctrl Shift W | Opens a tab, in the same folder, and closes one. It asks first if something is running there |
| Ctrl Tab, Ctrl Shift Tab | The next tab, and the one before |
| Ctrl Shift 1 to 8, Ctrl Shift 9 | That tab, and the last one |
| Ctrl Shift Page Up, Ctrl Shift Page Down | Moves the tab along |
| Ctrl Shift P | Shows pictures in their own colours, or in blue again |
| Ctrl Shift L | Shows `->` as two marks, or as an arrow again |

- Drag to select. Pressing twice takes a word, and three times a whole line, however many it was cut into. The right button takes the selection on to where it is pressed.
- Ctrl and a click open an address.
- With Shift held, the pointer is the terminal's even in a program that uses it.
- When the window changes width, long lines are joined up and cut again. Nothing is lost at the edge.
- There is one hue. The 16 colours that go by a number are shades of blue, and any other colour is as bright as it would have been.
- The names of the tabs are over the page when there is more than one. A name is what the program there calls itself, or else what is running, and `Bell` if it rang while it wasn't looked at. A click goes to one, and the middle button closes it.
- Pictures can come as sixels or by kitty's orders, as files, through shared memory or in the text itself. They are shown in blue, as bright as they were. Those by kitty's orders that move, and those that take the place of letters, are refused. Pictures are forgotten, the oldest first, when they all take more than 256 MB.
- Marks that belong together are drawn as one: `->` `<-` `=>` `==` `!=` `<=` `>=` `:=` `::` `|>` `<|` `||` and `-->` `<--` `<->` `==>` `<==` `<=>` `===` `!==` `...` `::=`. It is only how they look, and not while the mark for typing is on them or they are selected.
- Programs are told that it is `xterm-256color`. None can read the clipboard through it, though they can put something on it.
- What is pasted can only ever be typed. Anything in it that would do more is taken out.

`cells.l66` is the page: what each thing that a program sends does to it, with nothing about windows, so it can be tested by itself. `pictures.l66` is what becomes of pictures and where they go. `krail.l66` is the keys, tabs, the pointer, looking back, finding and copying. `window.h` is the C it needs for Wayland, the keyboard and the fonts, `shapes.h` draws lines and boxes so that they meet, and `pictures.h` keeps the dots of pictures and makes them the size they are shown at. `widths.l66` says which characters take two places.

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
- Copying reaches other programs too, if the terminal allows it. Pasting from them is the terminal's own key: Ctrl Shift V in Mondas's.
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

`tests/run.py` works the last three as somebody at the keys would.
