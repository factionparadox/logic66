# Keepers

Two programs that run underneath the desktop, for as long as the machine is on. They do what eudev and seatd do, and other programs can't tell the difference.

They are new, and a machine whose keys don't work is hard to put right, so the others are what a system gets unless it asks:

```
DESKTOP.OWN_DEVICES := 'TRUE';
DESKTOP.OWN_SEATS   := 'TRUE';
```

Either can be asked for without the other. Try it in `cybrpk vm` first. If the desktop doesn't come up on the real machine, choose the system before it in the menu at the start, take the lines out, and everything is as it was.

## devices

The kernel says that something is there, and little more. For each device, this:

- has the part of the kernel loaded that drives it
- says who may use it: keyboards and mice for the group `input`, sound for `audio`, and so on
- finds out what it is. A touchpad, a mouse, a tablet and a game's buttons all look much alike to the kernel, and are told apart by what they can send
- corrects single keyboards and touchpads that are known to be wrong about themselves, from the files that systemd and eudev share. Those still come from the unit in `DESKTOP.DEVICES`
- writes it all down in `/run/udev/data`, and tells every program that listens, in the way that libudev expects

| Order | What it does |
|---|---|
| `devices keep [FOLDER]` | What init runs. The folder is the one with those files |
| `devices wait` | Waits until everything that was there at the start is ready |
| `devices about NAME` | Shows what it makes of one, such as `/dev/input/event3`. Anyone can ask |

What udev does and this doesn't: names for disks by label or number in `/dev/disk`, new names for network cards (`wlan0` stays `wlan0`), makers' names for things on the PCI bus, and rules from other files.

## seats

Whoever can read a keyboard can read everything that is typed on it, so programs can't open one themselves. The compositor asks this instead. It gives out only keyboards and the like, and graphics cards, and only while the console that asked is on the screen. When another is shown, with Ctrl-Alt-F2, everything is taken back until its own is there again.

`seats [GROUP]` is all there is to it: who may come to it. It speaks as seatd does, at `/run/seatd.sock`.

## Tests

`keepers/tests/run.py` tries whatever doesn't need devices of its own. The rest was compared in a virtual machine: for a keyboard, a mouse, a tablet, two sound cards, a disc drive and a network card, `devices` writes down what eudev does.
