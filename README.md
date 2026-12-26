<p align="center"><img src="logo/mondas.svg" width="340" alt="The mark of Mondas: a chip with LOGIC 66 on it in 1s and 0s"></p>

# Mondas

"You belong to us. You shall be like us."

An operating system in which one file says what the computer is, and everything that reads that file is written in one language, LOGIC 66.

```
'USE' "mondas/desktop.l66";

'SYSTEM' MONDAS;
  MACHINE.ENABLE := 'TRUE';
  MACHINE.USER   := "kit";
  DESKTOP.ENABLE := 'TRUE';

  'CONTAINS' FIREFOX;
'END'
```

| Part | What it is |
|---|---|
| [LOGIC 66](LANGUAGE.md) | The language, and `l66`, its compiler, which is written in it and compiles itself. It makes small programs that need nothing else. [Example.l66](Example.l66) is a long one to read |
| [cybrpk](cybrpk/README.md) | The package manager. It reads the file above, fetches what it asks for from nixpkgs, proves it is what was signed, and keeps every earlier system to go back to |
| [start](boot/start.c) | What the computer's firmware runs. It loads the kernel, and nothing else |
| [init](init/init.l66) | The first program. It starts services when what they wait for is true, and stops them when it isn't |
| [Mondas WC](wc/README.md) | The desktop: a Wayland compositor on wlroots, with one endless line of numbered columns |
| [Programs](apps/README.md) | Krail, the terminal; Talon, the shell; Shav, what the machine is doing; Gern, which finds anything; files, an editor and networks |
| [kernel](kernel/README.md) | Linux, made with what one file in LOGIC 66 says |
| [keepers](keepers/README.md) | What starts services with only what they need in reach, and answers programs that ask for systemd. Also what finds out what is plugged in, and who may have the screen and the keys, if a system asks for those |
| [tunnel](net/tunnel.l66) | A private network by WireGuard, from the file that Proton VPN and others give |
| [modules](modules) | Ready parts of a system: the desktop, sound, networks, power |

## To try it

On Debian 13, MX 25 and the like:

```
git clone https://github.com/factionparadox/logic66 && cd logic66
make needs && make desktop
cybrpk/cybrpk begin desktop && cybrpk/cybrpk switch && cybrpk/cybrpk vm
```

That opens it in a window, as a virtual machine. `cybrpk/cybrpk image mondas.img` makes a disk image of the same thing for a USB stick, which starts a real computer: see [cybrpk](cybrpk/README.md#a-disk-that-starts-a-computer). `cybrpk/cybrpk iso mondas.iso` makes [an ISO](cybrpk/README.md#an-iso) for any computer. The file is `~/mondas/system.l66`, everything it asks for goes in `~/cybrpk`, and nothing else on the computer is changed, apart from the packages that `make needs` installs.
