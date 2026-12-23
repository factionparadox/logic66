# Mondas WC

A Wayland compositor with a fixed board, written in LOGIC 66 on wlroots 0.18. Everything it shows is text, in the BBC's Anchor lettering, as it looked on a tube.

```
make needs
make
make wc
wc/mondas-wc
```

`make desktop` does the middle two at once, ready for `cybrpk begin desktop`, which puts all of this in a system of its own.

`make needs` installs everything it is built with and uses, on Debian 13, MX 25 and the like. It only has to be done once.

Started from a text console it has the whole screen, and its key is Super. Ctrl Alt F1 and so on still change to other consoles. Started from another desktop it opens in a window there, and its key is Alt. That window has no bar or buttons of the other desktop's round it. On Xfce, hold Alt and drag to move it, or drag with the right button to change its size. The keys below are written with Alt.

The board is six columns and never moves. Those are divisions of one screen, not six screens: a window holds as many of them as it needs, next to each other, or is suspended and holds none. Six divides into halves, thirds and sixths. `COLUMNS`, at the top of `board.l66`, changes it.

| Keys | What they do |
|---|---|
| Alt Return | Opens a terminal (`foot`) |
| Alt F | Opens the files, in `apps/files.l66` |
| Alt E | Opens the editor, in `apps/edit.l66` |
| Alt R | Asks what to run. Tab completes the name |
| Alt Left, Alt Right | Makes the next window along the active one |
| Alt 1 to Alt 6 | Makes the window holding that column the active one |
| Alt Shift Left, Alt Shift Right | Moves the active window a column, or past the window in the way |
| Alt =, Alt - | Gives the active window a column more, or fewer |
| Alt Down | Suspends the active window |
| Alt Up | Brings back the one suspended the longest |
| Alt W | Gives the active window the whole screen, and takes it back |
| Alt Q | Closes the active window |
| Alt Shift Q | Ends the compositor |

At the end of a window's name are its controls, drawn as a circuit diagram would have them. All three are one valve, and what is inside says what becomes of the current. Pointing at one says what it does, and its key.

| Control | Drawn as | What it does |
|---|---|---|
| Held | Two plates with a gap between them: the charge stays, and nothing flows | Suspends |
| Open | A core that has driven the envelope apart, out to every corner | Whole screen |
| Cut | The supply comes in where the envelope is broken, and goes to earth | Off |

They are three characters of Mondas Anchor, U+E660 to U+E662, and each is as wide as two letters.

The brightness keys need `brightnessctl`, and the volume keys `wpctl`.

On a fine screen everything is enlarged to suit. `ENLARGE`, at the top of `mondas-wc.l66`, sets it by hand. With several screens, the board is on the first, and the others are blank.

A new window takes the largest free run of columns, up to three. If there are none free, it takes half of the active window's. If that has only one, the new window waits, suspended. A dialog doesn't take columns: it sits in front of the window it belongs to. When a window closes, its columns are left free and nothing else moves.

## Programs with windows

They are ordinary Wayland programs, and are told exactly how large to be. One that can't be made that small is given more columns if there are any free. Full screen, as a video player asks for, is allowed. Menus are kept on the screen.

Programs that only know X11 work too, if `xwayland` is installed. It is started the first time one of them needs it, and not before.

The strip along the top says how much of the board is in use, what is suspended, the battery and the time.

Programs started from it get the same lettering, and a look to match: GTK 3 and 4, libadwaita and Qt 5 and 6. That all comes from `share/`. Nothing is installed or written to anyone's settings, so the same programs look as they always did on another desktop.

The Qt part has to be built, with `make qt`. It needs `qt6-base-dev` for Qt 6 and `qtbase5-dev` for Qt 5, and leaves out whichever isn't there.

- `board.l66` holds these rules, and nothing about drawing.
- `mondas-wc.l66` is the compositor: what is known, what follows from it, and what each key does. Colours, the terminal and the modifier are at the top.
- `wlroots.l66` declares what is used from C, and `wlroots.h` is the C that has to sit beside wlroots. `lettering.h` draws the text.
