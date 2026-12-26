# Programs

Programs written in LOGIC 66. `make` builds all but Krail, music and view, and `make wc` or `make desktop` builds those. Krail works on any Wayland desktop, and the rest in any terminal, except that view needs one that shows pictures as Krail does.

| Program | What it is | In Mondas WC, Alt and then |
|---|---|---|
| Krail | The terminal | T |
| Talon | The shell | It is what Krail opens |
| Shav | What the machine is doing, and what that costs | C |
| Gern | Finds anything: windows, programs, orders, settings, files and what they say | / |
| files | Files, side by side | E |
| edit | An editor | I |
| link | Networks | N |
| sound | Where sound comes out, and how loud each program is | O |
| music | Plays your music, by album | M |
| player | Holds and goes on with whatever plays, in any program | The keyboard's own keys |
| light | How bright the screen and the keys are | The keyboard's own keys |
| ask | LOGIC 66 a line at a time | |
| view | Pictures, and documents such as PDF | Files opens them in it |
| guide | The manuals, in columns | G |
| tool | Small jobs, such as copying | |
| readout | What the machine is, beside the mark of Mondas | |

## Krail

It has the name of the Cyberman who does the explaining in *The Tenth Planet*.

`apps/krail [--name=NAME] [--title=TITLE] [--folder=FOLDER] [program [words]]`

Without a program it runs Talon. `KRAIL_SHELL=bash` has it run that instead, and `KRAIL_SHELL=` your usual shell. If a program was given and ends with a fault, its window stays until Enter, so that what it said can be read.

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

## Talon

`apps/talon [file [words]]`, or `apps/talon -c "line"`

Each line is LOGIC 66, or an ordinary command:

```
for each f in files("*.txt") do $ mv {f} old/{f}
= 2880 * 1920 / 1024
let count := $ ls | wc -l
ls -l | grep txt > found && echo Done
```

**LOGIC 66** is a line that begins with one of its words, such as `let`, `if` or `for`, or that sets or calls something. `=` before anything has it worked out. Quotes and capitals are optional, and so are kinds. It is done at once, without the compiler, and leaves out records, switches, rules, systems, and functions made on the spot. A line that isn't finished goes on to the next.

- `$` and a command is a statement, up to the end of the line or a semicolon. After `:=` it gives what the command wrote.
- `FILES("*.txt")` gives the names that fit, `ASK("Name?")` a line from the keyboard, `CODE()` how the last command ended, and `SET("NAME", value)` sets something for programs to see. `LINES`, `ADD_TO_FILE` and most of what is in section 5 of [LANGUAGE.md](../LANGUAGE.md) are there too.
- A procedure is also an order: after `procedure hello(who) print("Hello " + who)`, so is `hello Krail`.

**Ordinary commands** are as in other shells: `|`, `&&`, `||`, `;`, `&`, `<`, `>`, `>>`, `2>`, `2>&1`, `~`, `*`, `**`, `?`, `[a-z]`, `{a,b}`, `$NAME`, `$(command)` and `NAME=value`. Two things differ:

- `{name}` puts in a value of LOGIC 66. A list makes a word of each thing in it.
- What a `$NAME` or a `{name}` holds is never cut up at its spaces, so a file with one in its name is no danger.

What sh has for `if`, loops and functions isn't there, as LOGIC 66 does that. Scripts that begin with `#!/bin/sh` run as they always have, and `SHELL` still says your usual one, for programs that count on it.

| Keys | What they do |
|---|---|
| Tab | Finishes a word, or shows what it could be |
| Right, End | At the end of the line, take the hint: what was typed before and began like this |
| Up, Down | What was typed before, if it begins like this |
| Ctrl R | Finds anything typed before, by any part of it |
| Ctrl W, Ctrl U, Ctrl K, Ctrl Y | Cut a word, or to the beginning or the end, and put it back |
| Ctrl Z | Holds what runs. `fg` goes on with it, `bg` behind, and `jobs` lists them |

`help` lists the rest. `~/.config/mondas/talon` is done first, so `alias`, `export` and your own procedures go there. A function there called `PROMPT` says what comes before the mark. A line that begins with a space isn't remembered.

`logic.l66` reads and does LOGIC 66, `commands.l66` does ordinary commands, `talon.l66` is the prompt, and `talon.h` is the C that starts programs.

## Tool

`apps/tool ORDER words`. In Talon each order works by itself: `list`, `copy`, `move`, `remove`, `show`, `search`, `sizes`, `running` and `count`. `tool` alone says what each takes. They have names of their own because scripts count on `ls` and `cp` being just as they always were.

`copy` and `move` never write over anything without asking, and `remove` uses the trash.

## Sound

`apps/sound`

Lists where sound comes out and goes in, and every program that makes or takes some. Left and Right set the level of one, Space turns it off and on, and Enter has everything use that output or input. It asks PipeWire, through `wpctl`. It goes no higher than 100, as past that sound is only distorted.

## Music

`apps/music [folder or file]`

Without one it plays from your music folder. The albums are at the left and what is on them at the right. It plays FLAC, Ogg, Opus, MP3, WAV and AIFF, one piece after another without a gap, and works two seconds ahead so that the processor can sleep.

| Keys | What they do |
|---|---|
| Enter | Plays the album, or from that piece on |
| Space | Holds it, and goes on |
| , and . | Ten seconds back, and on |
| P and N | The last one, and the next |
| /  | Finds an album by its name, who it is by, or what is on it |
| F5 | Looks for new files |

What each file says about itself is remembered in `~/.local/state/mondas/music`, so only new ones have to be read. The keyboard's own keys work from any column, and so does any program that controls players by MPRIS.

## Player

`apps/player [toggle, play, hold, stop, next, last, forward or back]`

By itself it prints what plays, in which program, and how far it is. With an order, it gives it to that program: Music, Firefox, or any other that answers to MPRIS. If there are several, it is the one that plays, or else the one that an order last went to. `forward` and `back` are ten seconds each. The keyboard's own keys for music do this.

## ask

`apps/ask [file.l66]`, or `l66 ask [file.l66]`

```
> let names := ["foot", "fcft"]
["foot", "fcft"]
> each n in names gives n : length(n)
["fcft" : 4, "foot" : 4]
> 1 / 0
    Reason.    Division. By zero
```

A value shows what it comes to, and a statement is done. `LET`, procedures, functions, records, switches and `USE` are kept for the lines after, and one of the same name takes the place of the one before. With a file, it begins with everything in that. `kept` lists what is kept, `forget` forgets it, and Ctrl D leaves. What isn't finished goes on to the next line, and an empty line gives up on it.

It is the compiler that answers, by making a program of what was typed, so everything is exactly as in a program. A value kept by `LET` is worked out again each time.

## Light

`apps/light [keys] [up, down, or a number up to 100]`

By itself it says how bright the screen is, and the light under the keys if there is one. A step is smaller the darker it is, as eyes see it, and the screen never goes out altogether. `light keys toggle` turns the keys' light off and on. Outside Mondas it asks systemd-logind, which lets whoever is at the screen do this.

## View

`apps/view file or folder`

Shows PNG, JPEG and WebP, and PDF and SVG if `pdftoppm` and `rsvg-convert` are there. Page Down and Page Up go through the pages, or the rest of the folder. `+` and `-` change the size, and then the arrows move about. In Krail, Ctrl Shift P shows the real colours.

## Guide

`apps/guide [name [heading]]`

Has these manuals and every manual page on the machine, laid out in as many columns as fit. Typing looks for one. While reading, `/` finds words, N the next place, and Tab goes to the next heading. A name can also be a file in Markdown.

## Shav

`apps/shav [seconds between looks]`

The keys along the bottom put the list in order, stop programs, pause them, and show only some. The watts are the battery's own figure, so there are none without a battery.

**Drain** is a guess at who is using the power, as a share of what all programs do. Nothing can measure one program's watts from outside, so it counts the time each had the processor, and how often each woke it, which costs even if nothing is done.

## Gern

`apps/gern [words]`

The search, for all of the machine at once. Type some of what is wanted, in any order. Enter goes to it.

| What it finds | Where it looks | Enter |
|---|---|---|
| Windows | What is open in Mondas WC, or suspended | Goes to it |
| Programs | Their names, what they say they are, and every command | Starts it |
| Orders | Everything that Mondas WC can be told, with its keys | Does it |
| Settings | Everything the system's file can set, and what it is now | Opens the file at that line |
| Files | Names, from home down | Opens it, in edit, view, music or files |
| Inside files | Every line of text in those | Opens it at that line |
| Guide | All of these manuals | Opens it at that heading |
| nixpkgs | The list that cybrpk keeps | Fetches it, and runs it shut off from your files |
| A sum | `12.5*(3+1)` | Copies what it comes to |
| The web | DuckDuckGo, and only if that line is chosen | Opens it in Firefox |

- Five of each sort are shown. Tab goes to one sort at a time, with all that there is of it.
- Ctrl F shows a file where it is, in files.
- It keeps no index. Names are gathered while nothing is pressed, and files are read through once three letters are typed. Nothing runs when it is closed.
- Names that begin with a dot are passed over, as are links, cybrpk's own folder, and folders of what programs made, such as `node_modules`. A file of more than 1 MB isn't read through.
- Outside Mondas WC it works in any terminal, without windows and orders.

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

`tests/run.py` works all but Krail as somebody at the keys would.
