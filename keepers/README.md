# Keepers

Programs that run underneath the others for as long as the machine is on. Two look after devices and seats, as eudev and seatd do. The other three are for services, and do the parts of systemd that services from nixpkgs count on. init does the rest.

| Program | In place of |
|---|---|
| `devices` | eudev, or systemd-udevd |
| `seats` | seatd |
| `enclose` | what systemd does to a service as it starts it |
| `scribe` | syslog and systemd-journald |
| `envoy` | systemd-logind |

The last three come by themselves when something in a system needs them. The first two don't: they are new, and a machine whose keys don't work is hard to put right, so eudev and seatd are what a system gets unless it asks:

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

## enclose

A service that has anything said of what it may use, see or do is started by this, and so is every one that a unit describes. It reads `/system/enclosed/NAME`, which cybrpk wrote, puts everything in place, and then becomes the service. Nothing of it is left, except while init has to be told when the service is ready.

- **Before:** makes its folders, opens its sockets, waits for the device or the network that it can't do without, and does what is to be done first.
- **What it can see:** a `/tmp` or `/dev` or network of its own, homes that aren't there, everything else only to be looked at.
- **What it can do:** as someone who isn't the administrator, with only the rights it needs, only the sorts of socket it uses, and without the kernel's calls that do most harm.
- **After:** hears from the service that it is ready, or sees its name on the bus. Ends one that was to say regularly that it is well, and stops.

If something that was asked for can't be done, the service isn't started, and `mondas log NAME` says why. The exception is a limit on memory or the like that the kernel here doesn't have, which is written in the log.

## scribe

Listens where programs expect syslog and systemd's journal, and puts what each says with what it printed, for `mondas log NAME`. The kernel says who is speaking. What comes from programs that aren't services is in `mondas log others`.

## envoy

Answers on the system's bus as systemd-logind: who is here, whose screen it is, sleeping, restarting and turning off. Only the machine's own person and the administrator can ask for the last three.

Programs can also ask it to hold something up. One that is given time before the machine sleeps gets it, up to 5 seconds. While something shows a film, the screen stays on. While something must not be interrupted, no other program can turn the machine off or have it sleep. `mondas off` and `mondas sleep` still do, since those are you.

## Tests

`keepers/tests/enclose.py` starts something for each thing that enclose does, and looks at it from the inside. `keepers/tests/envoy.py` asks envoy what programs ask, over a bus with the same rules as a system's. `keepers/tests/scribe.py` speaks to scribe. `keepers/tests/run.py` tries whatever doesn't need devices of its own. The rest was compared in a virtual machine: for a keyboard, a mouse, a tablet, two sound cards, a disc drive and a network card, `devices` writes down what eudev does.
