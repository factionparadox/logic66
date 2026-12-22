# cybrpk

The package manager of Mondas, written in LOGIC 66.

It takes units from nixpkgs, proves them, and builds whole systems from a description written in LOGIC 66. Everything stays in a folder of its own: nothing else on the computer is changed, and Nix is not needed.

| Command | What it does |
|---|---|
| `cybrpk begin` | Writes a first system file, `~/mondas/system.l66` |
| `cybrpk switch` | Makes the system match its file, after asking |
| `cybrpk update` | The same, with the newest version of everything |
| `cybrpk back [NUMBER]` | Returns to the system before, or to that one |
| `cybrpk systems` | Lists every system there is |
| `cybrpk try NAME ...` | Runs something from the system, handing it any words that follow |
| `cybrpk fetch NAME` | Gets one unit, outside any system |
| `cybrpk names` | Gets the newest list of names |

`switch` and `update` ask one question, answered with a single key. Only `y` means yes. `cybrpk switch yes` doesn't ask.

A unit's name can be given as a name (`hello`), a name and version (`hello-2.12.3`), or a full store name. If a name has more than one version, cybrpk lists them and stops.

## Systems

```
'SYSTEM' MONDAS;
  'CONTAINS' FIGLET, FISH;
  'CONTAINS' "hello-2.12.3";
'END'
```

Section 6 of `LANGUAGE.md` says what can go in the file. When it changes, `cybrpk switch`:

1. compiles it, and stops at any mistake, with its line;
2. runs it sealed off, to learn what the system contains;
3. settles which exact unit each name means;
4. shows what would be added, changed and removed, and asks;
5. fetches and proves whatever is missing;
6. builds the new system beside the old one, then switches to it in a single step.

If any of this fails, the system in use stays exactly as it was.

**The lock.** The exact unit behind each name is kept in `system.lock`, beside the system file. `switch` keeps to it, so versions only move with `cybrpk update`. The file and its lock together are enough to make the same system on another computer.

**Going back.** Every system is kept. `cybrpk back` returns to an earlier one without downloading anything. It doesn't change the system file, so the next `switch` follows the file again.

If two units have a program of the same name, the one asked for first is used, and cybrpk says so.

## What it needs

`curl`, `openssl` (version 3), `xz`, `zstd`, and `sha256sum`. Systems and `cybrpk try` also need `bwrap`, from the bubblewrap package, and `l66`, which is looked for beside cybrpk, in the folder above it, and then along `PATH`.

## What is proved, and how

nixpkgs' cache holds a page about each unit, signed with the cache's key. The page gives the unit's checksum, its size, and everything it needs.

1. The page must be about the unit that was asked for.
2. The signature must be from the expected key. Nothing on the page is acted on before that, and nothing it needs is looked up.
3. The archive must match the signed checksum and size.
4. The archive is unpacked to one side. Names that would lead outside the folder, names out of order, and anything left over are refused.
5. The finished unit is moved into the store in one step, so the store never holds half a unit.

The list that turns names into store names is not signed. It arrives over a secure connection, and every unit it leads to must still pass every check above. A false list could offer the wrong unit, but not an altered one.

## Where things are kept

The system file and its lock are in `~/mondas`. Everything else is in `~/cybrpk`, and can be made again from those two.

| Folder | What it holds |
|---|---|
| `nix/store` | The units |
| `systems` | Every system, by number: its units, and a link to each program |
| `current` | A link to the system in use |
| `complete` | Which units have everything they need |
| `units` | Which store name each fetched name led to |
| `names` | The list of names |
| `work` | Files in use while fetching |

## Running a unit

Units from nixpkgs expect to live in `/nix/store`. `cybrpk try` uses `bwrap` to give the program a private view of the computer with that folder in place. The program can't see the user's files, the network or other programs.

## Settings

| Setting | Usual value |
|---|---|
| `CYBRPK_ROOT` | `~/cybrpk` |
| `CYBRPK_SYSTEM` | `~/mondas/system.l66` |
| `CYBRPK_CACHE` | `https://cache.nixos.org` |
| `CYBRPK_NAMES` | `https://channels.nixos.org/nixos-unstable/store-paths.xz` |
| `CYBRPK_KEY` | The public key of `cache.nixos.org` |

## Tests

`cybrpk/tests/run.sh` makes a small signed cache, with a real program in it, and fetches and runs that. It then offers units that are forged, spoiled, cut short or built to escape their folder, and checks that each is refused for the right reason. It also builds, changes, updates and goes back through a series of systems, and checks that a description can't see outside itself. Nothing is downloaded.

## Still to come

- Settings for programs, and modules with options.
- A temporary shell holding chosen units.
- Building units from recipes, and changing how they are built.
- Removing systems and units that are no longer wanted.
- Users, services and starting the machine, which wait for Mondas to have its own init.
