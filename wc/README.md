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

Started from a text console it has the whole screen. Ctrl Alt F1 and so on still change to other consoles. Started from another desktop it opens in a window there. That window has no bar or buttons of the other desktop's round it. On Xfce, hold Alt and drag to move it, or drag with the right button to change its size.

The board is a register: a line of columns, numbered from 1, that has no end. The screen shows six at a time to begin with, and as many as 24 if there is room: that is only how closely you look, not how many there are. A window holds up to a screenful of them next to each other, and its first column is its address. It keeps that until it is told to move, whatever else opens or closes.

## Orders

**Tap Alt, then press a key.** Nothing has to be held down. The strip along the top says `Order. |` while it waits. Escape, or Alt again, takes it back. Alt held with another key goes to the program as always, so its own shortcuts still work. Only the left Alt is the order key.

| Key | Order | What it does |
|---|---|---|
| A number | `GO 14` | Goes to that column: 1 and then 4 goes to 14. If nothing holds it, the next window opens there |
| Shift and a number | `MOVE 14` | Sends the active window there |
| T | `TERMINAL` | Opens Krail, the terminal, which is in `apps/krail.l66`. With a program after it, runs that in one |
| / | `SEARCH` | Opens [Gern](../apps/README.md#gern), which finds windows, programs, settings, files and the rest |
| Space | `RUN` | Asks what to run. Tab completes the name. With a program after it, runs that |
| E | `FILES` | Opens the files, in `apps/files.l66` |
| I | `EDIT` | Opens the editor, in `apps/edit.l66` |
| N | `LINK` | Opens the networks, in `apps/link.l66` |
| C | `STATUS` | Opens Shav: what the machine is doing, and what that costs |
| O | `SOUND` | Opens the sound: where it comes out, and how loud each program is |
| M | `MUSIC` | Opens the music |
| G | `GUIDE` | Opens the guide, which has this and every other manual in it |
| P | `TUNNEL` | Turns the private network on and off: see [the tunnel](../modules/tunnel.l66). Outside Mondas it opens Proton VPN's own program |
| W, D, V, A | `RUN firefox` and so on | Firefox, Discord in Firefox, VLC and `ani-cli`, for those that are installed |
| Q | `CLOSE` | Closes the active window |
| F | `WHOLE` | Gives it the whole screen, and takes it back |
| R | `WIDTH NEXT` | A third of the screen, a half, two thirds, all of it, and round again. `WIDTH 4` and `WIDTH ALL` work too |
| =, - | `WIDER`, `NARROWER` | A column more, or fewer |
| H, Shift H | `HOLD`, `RESUME` | Suspends it, and brings back the one suspended last to its old address |
| Shift Left, Shift Right | `MOVE LEFT`, `MOVE RIGHT` | Moves it a column, or past the window in the way |
| Left, Right | `LEFT`, `RIGHT` | Makes the next window along the active one, however far away it is |
| Page Up, Page Down | `BACK`, `ON` | Moves along by a whole screen. Alt held with a wheel, or three fingers on a touchpad, moves along by columns |
| Home, End | `FIRST`, `LAST` | Goes to the beginning, or to the last window |
| Shift =, Shift - | `SEE MORE`, `SEE FEWER` | Shows a column more on the screen, or fewer. `SEE 8` works too |
| Tab | `REGISTER` | Every window, its columns, and how much memory its program has to itself. The arrows and Enter go to one, and Delete closes it. The last notices are under it |
| S, Shift S | `PICTURE`, `PICTURE PART` | Keeps a picture of the screen in `~/Pictures`, with `grim`, or of a part that is dragged across. Print does the first as well |
| L | `LANGUAGE` | Goes on to the keyboard's next layout, if it was given several. In a window the desktop outside decides that |
| X, Z | `LOCK`, `SLEEP` | Locks, or sleeps. The first time, locking asks for a code to lock with |
| : | `ORDER` | Has any order typed in full. Tab completes it |
| ? | `KEYS` | Lists every key, as they are set now |

After a number, an arrow or a change of width it waits a little over a second for another, so `Alt`, `Right`, `Right` goes two along. `OFF`, `RESTART` and `END`, which ends the compositor, have no key, so they have to be typed: `Alt`, then `:end`.

The pointer can do some of it. Drag a window by its name to move it, or with the right button to change how wide it is. An outline and the strip say what will come of it.

A new window opens at the column that was gone to, or in the most room there is on the screen, up to half a screen. If there is less than two columns, it gets the next free half screen further along. A program can also have an address or a width of its own.

## Orders from programs

A program can give any order too. Mondas WC tells those it starts where to write them, in `MONDAS_ORDERS`:

```
echo "GO 14" > $MONDAS_ORDERS
```

`WINDOWS` has it write down every window, in that name with `.windows` after it: a number, the column it is at, or 0 if it is suspended, and its name, with a tab between. `SHOW 3` goes to the one with that number. Only the person whose desktop it is can write there, and nothing is obeyed while it is locked.

## Settings

`~/.config/mondas/wc` has a line for each, and so does the system, in `DESKTOP`:

```
address firefox 7      the column that a program's windows open at
width firefox all      how many columns a program opens with, or the whole screen
enlarge 175            how large everything is, in hundredths, or 0 to go by the screen
see 6                  how many columns the screen shows to begin with
blank 10               minutes with nothing touched before the screen goes off, or 0
chord shift-v RUN mpv  the order that a key stands for after Alt. With no order, it has none
```

With a code to lock with, it also locks before the screen goes off and before the machine sleeps. The code is kept in `~/.config/mondas/code`, as what `crypt` makes of it. Removing that file means there is none.

At the end of a window's name are its controls, drawn as a circuit diagram would have them. All three are one valve, and what is inside says what becomes of the current. Pointing at one says what it does, and its keys.

| Control | Drawn as | What it does |
|---|---|---|
| Held | Two plates with a gap between them: the charge stays, and nothing flows | Suspends |
| Open | A core that has driven the envelope apart, out to every corner | Whole screen |
| Cut | The supply comes in where the envelope is broken, and goes to earth | Off |

They are three characters of Mondas Anchor, U+E660 to U+E662, and each is as wide as two letters.

The brightness keys use [light](../apps/README.md#light), and the volume keys `wpctl`. The keys for music go to whatever plays, by way of [player](../apps/README.md#player).

On a fine screen everything is enlarged to suit. `enlarge` sets it by hand. With several screens, the board is on the first, and the others are blank.

A dialog doesn't take columns: it sits in front of the window it belongs to. When a window closes, its columns are left free and nothing else moves.

## Programs with windows

They are ordinary Wayland programs, and are told exactly how large to be. One that can't be made that small is given more columns if there are any free. Full screen, as a video player asks for, is allowed. Menus are kept on the screen.

Programs that only know X11 work too, if `xwayland` is installed. It is started the first time one of them needs it, and not before.

The strip along the top takes orders, and otherwise says how much of the board is in use, what is suspended, the battery and the time.

Programs started from it get the same lettering, and a look to match: GTK 3 and 4, libadwaita and Qt 5 and 6. That all comes from `share/`. Nothing is installed or written to anyone's settings, so the same programs look as they always did on another desktop.

The Qt part has to be built, with `make qt`. It needs `qt6-base-dev` for Qt 6 and `qtbase5-dev` for Qt 5, and leaves out whichever isn't there.

- `board.l66` holds these rules, and nothing about drawing.
- `orders.l66` has every order, and the key each is on to begin with.
- `mondas-wc.l66` is the compositor: what is known, what follows from it, and what each key does. Colours, the terminal and the order key are at the top.
- `wlroots.l66` declares what is used from C, and `wlroots.h` is the C that has to sit beside wlroots. `lettering.h` draws the text, with the light that `tube.h` gives it.
