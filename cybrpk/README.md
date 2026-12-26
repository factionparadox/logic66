# cybrpk

The package manager of Mondas, written in LOGIC 66.

It takes units from nixpkgs, proves them, and builds whole systems from a description written in LOGIC 66. Everything stays in a folder of its own: nothing else on the computer is changed, and Nix is not needed.

| Command | What it does |
|---|---|
| `cybrpk begin` | Writes a first system file, `~/mondas/system.l66` |
| `cybrpk begin desktop` | Writes one for a machine with a desktop. A file that is there already is kept under another name |
| `cybrpk switch` | Makes the system match its file, after asking |
| `cybrpk update` | The same, with the newest version of everything |
| `cybrpk back [NUMBER]` | Returns to the system before, or to that one |
| `cybrpk options` | Lists what can be set in the modules the file uses |
| `cybrpk systems` | Lists every system there is |
| `cybrpk vm [here]` | Starts the system in a virtual machine, in a window or in this terminal |
| `cybrpk shell [NAME ...]` | Opens a shell with the system's programs, and any units named |
| `cybrpk try NAME ...` | Runs one program shut off from everything, handing it any words that follow |
| `cybrpk build NAME` | Builds one package from its source, and changes nothing else |
| `cybrpk fetch NAME` | Gets one unit, outside any system |
| `cybrpk names` | Gets the newest list of names |

`switch` and `update` ask one question, answered with a single key. Only `y` and `n` are answers, and keys typed before the question don't count. `cybrpk switch yes` doesn't ask.

A unit's name can be given as a name (`hello`), a name and version (`hello-2.12.3`), or a full store name. nixpkgs keeps the programs of some units in a part of their own, such as `curl-8.23.0-bin`, and cybrpk finds that part by itself. If a name has more than one version, cybrpk takes the newest and says so; ask for another by its version.

## Systems

```
'SYSTEM' MONDAS;
  'CONTAINS' FIGLET, FISH;
  'CONTAINS' "hello-2.12.3";
'END'
```

Section 6 of `LANGUAGE.md` says what can go in the file, including settings for programs and modules with options. When it changes, `cybrpk switch`:

1. compiles it, and stops at any mistake, with its line;
2. runs it sealed off, to learn what the system contains;
3. settles which exact unit each name means;
4. shows which units and settings files would be added, changed and removed, and asks;
5. fetches and proves whatever is missing;
6. builds the new system beside the old one, then switches to it in a single step.

If any of this fails, the system in use stays exactly as it was.

**The lock.** The exact unit behind each name is kept in `system.lock`, beside the system file. `switch` keeps to it, so versions only move with `cybrpk update`. The file and its lock together are enough to make the same system on another computer.

**Going back.** Every system is kept. `cybrpk back` returns to an earlier one without downloading anything. It doesn't change the system file, so the next `switch` follows the file again.

**Which unit a name means.** The list from nixpkgs has only names, and many things share one. cybrpk takes a program over a module for some language, then the newest version, and always the build for this processor and the usual C library. Where nixpkgs made the same version several times, it passes by any that would bring more than twice what the smallest does, such as Firefox with AMD's libraries for machine learning in it. Some share a name and a version and still aren't the same: there is a coreutils with `gdate` in it and no `date`. For the programs that every system is made of, [marks.l66](marks.l66) says what each has to have in it, and cybrpk looks. If a lock holds one that hasn't, `switch` says so and chooses again. To say more exactly, give the version (`two-2.0`), the part (`tzdata=out`) or the whole store name.

**Checking.** Every `switch` ends by seeing that all that the system needs is in the store, and that each of its programs is there and has what starts it. Whatever isn't is named, and its unit is fetched and proved again. `cybrpk check` does only that.

**Clearing.** `cybrpk clear` removes the units that no system needs, after asking. `cybrpk clear old` removes the earlier systems first, so there is then nothing to go back to.

If two units have a program of the same name, the one asked for first is used, and cybrpk says so.

## Services from nixpkgs

A unit often holds a file that tells systemd how to run its service. `'ASSIMILATE'` in a system's description takes that file, and `switch` turns it into words for Mondas's own init and for `enclose`, which starts the service: see `keepers/README.md`. LANGUAGE.md, section 6, has how it is written.

```
'USE' "mondas/bus.l66";

'SYSTEM' MONDAS;
  SYSTEM_BUS.ENABLE := 'TRUE';
  'ASSIMILATE' "upower.service" 'FROM' UPOWER;
'END'
```

**This isn't NixOS.** What NixOS calls `services.NAME.enable` is written in the Nix language and isn't in the unit, so cybrpk can't use it. Those modules also write a service's settings and make up a file for it if the unit has none. Here you give the settings, as a `'FILE'`, and each folder of those is found in `/etc` too: `'PROGRAM' BLUETOOTH; 'FILE' "main.conf"` is `/etc/bluetooth/main.conf`.

**What becomes of each setting:**

| | |
|---|---|
| Done | `Type` with all its sorts, the `Exec` lines, `Restart`, sockets that the service names, `User`, `Group`, `DynamicUser`, the `...Directory` settings, `Environment`, `EnvironmentFile`, limits (`MemoryMax`, `CPUQuota`, `TasksMax`, `Limit...`, `Nice`), `WatchdogSec`, `ConditionPath...` |
| Done, for safety | `Protect...`, `Private...` except `PrivateUsers`, `ReadOnlyPaths` and its like, `Restrict...`, `CapabilityBoundingSet`, `AmbientCapabilities`, `NoNewPrivileges`, `MemoryDenyWriteExecute`, `SystemCallFilter` |
| Waited for | Other services in the system that it names, the bus, the network, and devices |
| Passed over | Anything else that could matter, such as `PrivateUsers`, `IPAddressDeny`, `NoExecPaths`, and `RestrictNamespaces` with only some of them. `switch` names each one, and so does `mondas why NAME` |
| Refused | What the service can't be right without: `RootDirectory`, `LoadCredential`, sockets with `Accept=yes`. Also anything that you ask for yourself and that isn't done |

Two things are done differently. `SystemCallFilter` refuses the calls that do harm, by the same groups, but lets through harmless ones that aren't on a service's list. And sockets are opened as the service starts, which is with the machine, and not when somebody first calls.

**Whom services run as.** Each gets a number from 200 to 899, and the lock keeps it, since what a service has stored belongs to that number. A few services start as the administrator and then become someone else by themselves. If the unit doesn't say whom, `'SETTING' "Person" := "avahi";` makes that person. It is the one setting that is Mondas's own.

**What services store** is in `/var`. In Mondas that is kept in `/home/.mondas/var`, beside people's files, and isn't part of any system, so going back to an earlier one leaves it as it is.

## Settings files

Files given in a `'PROGRAM'` block are kept in the system itself, so they change and go back with it. In `cybrpk shell` and `cybrpk try` they are in `/system/config`, and `XDG_CONFIG_DIRS` leads programs there.

- Programs that follow `XDG_CONFIG_DIRS` find their settings by themselves: foot, kitty and fastfetch, for example. Others have to be told, such as `-c /system/config/NAME/FILE`.
- A file that begins with `#!` can be run as a script.
- A program's own file in `~/.config` comes first, if there is one. cybrpk never changes anything there.

## The shell

`cybrpk shell` opens the usual shell (`SHELL`), with the system's programs ahead of the computer's own. `cybrpk shell git python3` adds those units for as long as it is open, without changing the system. They stay in the store, so the next time is quick.

`cybrpk shell NAME ... -- COMMAND ...` runs one command instead, and ends with its exit code.

Everything else works as usual: files, the network and the screen. So a program run here can do anything the user can; `cybrpk try` is the one that shuts a program off. Some things differ:

- The prompt begins with `(mondas)`, in bash. `exit` closes the shell.
- `sudo` doesn't work inside, because `bwrap` doesn't let programs gain rights.
- Programs that draw with the graphics card may be slow or refuse to start, because units from nixpkgs look for its drivers where NixOS keeps them.

## A virtual machine

`cybrpk vm` starts the system in use as a machine of its own, with `init/init.l66` as its first program. The system has to be made for one:

```
'USE' "mondas/machine.l66";

'SYSTEM' MONDAS;
  MACHINE.ENABLE := 'TRUE';
'END'
```

- **The kernel is borrowed** from the computer cybrpk runs on, with the few modules it needs to read the store. It is only read.
- **The store and the system are lent** to the machine as folders it can read and not change. Everything else in it, apart from people's files, is in memory, and gone when it is turned off.
- **`mondas off`** turns it off and `mondas restart` restarts it. Closing the window ends it at once, which does no harm.
- **For a desktop,** `cybrpk begin desktop` writes the whole description. It uses `mondas/desktop.l66`, which says what a compositor needs underneath, and starts Mondas WC as the person named by `MACHINE.USER`. The window is three quarters of the size of the screen. While the pointer is over it, every key goes to the machine, even Super.
- **People's files are kept** in `home`, in cybrpk's folder, which is `/home` in the machine. It is the only thing there that the machine can change. Copying a file into it from outside works; one made inside can only be read here by whoever runs the machine, and a link is an ordinary file here.
- **`cybrpk vm here`** uses the terminal in place of a window. Ctrl-A, then X, ends it at once.

It needs QEMU: the packages `qemu-system-x86` and, for the window, `qemu-system-gui`. Without the right to use `/dev/kvm` it still works, but slowly.

With `NETWORK.ENABLE`, from `mondas/network.l66`, it gets a network through QEMU: it can reach out, and nothing outside can reach in. Certificates for secure addresses (`https`) come with it.

Services only run there. `cybrpk shell` doesn't start them.

Sound goes to this computer's PipeWire or PulseAudio, if one of them is running. The window has no 3D of its own, so the processor draws the desktop there.

## A disk that starts a computer

`cybrpk image FILE` makes a disk image of the system in use, with 4 GiB free, or as many as a number after it says. Put it on a USB stick with any program that writes images, and start the computer from that.

- **It only ever makes a new file.** It refuses a device, and a file that is already there. Nothing on this computer's own disk is changed.
- **It starts by UEFI,** with `boot/start.efi`, which is part of Mondas. It isn't signed, so Secure Boot has to be off.
- **It carries this computer's kernel,** or [Mondas's own](../kernel/README.md) if the system asks for that, all its modules, and the firmware that the hardware here asks for. `CYBRPK_ALSO` names more modules, for a computer with other hardware.
- **Files on it are kept,** the ones in `/home` and the system itself. It begins with an empty home, but for a copy of `~/mondas`.
- **It can change itself.** With `CYBRPK.ENABLE`, from `mondas/cybrpk.l66`, edit `~/mondas/system.l66` there, run `cybrpk switch`, and then `mondas restart`. `mondas-wc`, `mondas-mesa` and `mondas-cybrpk` stay as they are, since they are made from this folder.
- **Every system can be started.** If there is more than one, a menu lists them, and goes on with the one in use after 3 seconds.
- **Whoever is named by `MACHINE.USER` looks after it,** and can change any system on it, including what runs as the administrator.

It needs `mtools`, `fdisk`, `e2fsprogs` and `kmod`, which `make needs` installs.

## An ISO

`cybrpk iso FILE` makes an ISO of the system in use. The same file does as a USB stick and as the disc of a virtual machine.

- **It is for any computer.** It has whatever firmware any part of the kernel asks for, as far as this computer has it in `/lib/firmware`, and not only what the hardware here does.
- **It keeps nothing.** What is changed while it runs, by `cybrpk switch` as well, is in memory, and is gone once it is off. A disk made by `cybrpk image` keeps things.
- **It leaves the computer's own disk alone.** Nothing on that is used, and there is nothing here that installs.
- **Whoever has the ISO can read all of it.** That takes in everything in `~/mondas`, but for names that begin with a dot. Look through that before giving it to anyone.
- **It only ever makes a new file,** and it starts by UEFI with Secure Boot off, as an image does.

It needs `squashfs-tools` and `xorriso` as well.

## Units made here

`mondas-wc` isn't fetched. cybrpk makes it from the folder it is in: Mondas WC, files and edit, with the lettering, the names of the keys, and every library they need, copied from this computer. The compositor is linked again to look for those in the store and nowhere else, so nothing in the unit depends on where it runs. `make desktop` builds what it is made from.

Its 32 letters stand for everything it was made from, so changing any of that and running `cybrpk switch` makes a new one. It doesn't follow the lock, and another computer may make a slightly different one.

`mondas-cybrpk` is cybrpk itself, with `l66` and the modules. `mondas-keepers` is `enclose`, `scribe` and `envoy`, and comes along when a service needs them.

`mondas-kernel` is the [kernel](../kernel/README.md) that `make kernel` made, for a system with `KERNEL.ENABLE`. `cybrpk vm`, `image` and `iso` all use the kernel of the system they start.

`mondas-mesa` is made in the same way, from this computer's Mesa: the graphics drivers that Mondas WC draws with. Programs from nixpkgs use the Mesa of nixpkgs, which suits their libraries. Both are only for graphics that Mesa drives, such as Intel's and AMD's, and not NVIDIA's own driver.

## Packages

A `'PACKAGE'` in the system's file is built here, from its source: LANGUAGE.md, section 6, has how it is written. `switch` builds whatever the system asks for and hasn't got. `cybrpk build NAME` builds one and changes nothing else, and then `cybrpk try NAME` runs it. If the file has no package called that, it builds nixpkgs' own from its recipe, which shows whether that can be done.

**It is shut off while it is built.** There is no network, nothing of yours, and no unit but those it asked for and the usual tools: nixpkgs' own compiler, make, and what goes with them. So it can't come to depend on something by accident. The first build fetches those tools, which is a few hundred megabytes.

What it finds:

| | |
|---|---|
| `$OUT` | The folder to put it in. It is there, and empty |
| `$SOURCE_1`, `$SOURCE_2` and so on | Each source, as it came. The first is unpacked already, and that is where the steps begin |
| `$NAME`, `$VERSION`, `$CORES` | Its name, its version, and how many things to do at once |
| `PATH`, `PKG_CONFIG_PATH` and their like | All that it needs, with the parts that nixpkgs keeps for building with |

**Without a `'BUILD'`** it goes by what is in the source: `meson.build`, `CMakeLists.txt`, `Cargo.toml`, `go.mod`, `configure`, a `Makefile`, or programs in LOGIC 66. The first four need `MESON, NINJA`, `CMAKE`, `RUST` or `GO` in `'NEEDS'`.

If what is to be built is in a folder of the source, `'WITH' "FOLDER=its/name"` begins there.

**Rust and Go.** Such a program is made of many libraries, and says which in `Cargo.lock` or `go.sum`, with a checksum for each. cybrpk unpacks the source, reads that, and fetches them from `static.crates.io` or `proxy.golang.org`. Only then does the building begin, still with no network. cybrpk proves each crate, and go proves each module, by the checksums in that file. They are there for steps of your own as well.

- If the source comes without its `Cargo.lock`, give it as another `'SOURCE'`, called that.
- Some libraries in Rust come straight from a project in git, at one commit. The name of a commit is a checksum of all that is in it, so git proves what it is given. Only that commit is fetched, with the projects inside it, and cargo takes it from there once it is shut off.
- Programs in Go are built without C. `'WITH' "CGO_ENABLED=1"` allows it.

**Changing a program that nixpkgs has.** `'PACKAGE' FOOT 'FROM' FOOT;` begins with nixpkgs' own recipe, and changes only what is said after it. A package with the same name takes its place everywhere, in the ready modules too.

- **Where the recipe comes from.** It is fetched from nixpkgs' source on GitHub, at the commit that the list of names was made of. The lock keeps the commit, and a checksum of every file that was used. `cybrpk update` moves on to the newest.
- **How it is read.** `nix.l66` reads the language that nixpkgs is written in, as far as recipes for programs need it. Nothing of Nix has to be installed, and a recipe is never run: it is only worked out.
- **What is taken from it:** the version, the source and its checksum, patches, anything else that it fetches, what it is built with, the options, and the steps before, in place of and after the usual ones. What it needs to run is taken from nixpkgs' finished unit, as `'LIKE'` does.
- **How the source is proved.** For most, nixpkgs' checksum is of what an archive holds and not of the archive, since a site can press the same files differently each time. It is worked out here in the same way.
- **Patches from elsewhere.** A site can write around a patch what it likes, so nixpkgs keeps a checksum of only the changes, in order. `patches.l66` tidies one to the same bytes, and that is what is proved and kept.
- **Sources that take more than a download.** Some come from git at one commit, with other projects inside them, or only some of their folders. Others are changed after they arrive, or are several archives beside each other. `trees.l66` and `fetch.sh` do as nixpkgs does: git copies with the network and nothing else, and what is changed is changed without a network. What comes of it still has to match nixpkgs' checksum. A project's own scripts and your git settings are never used for this.
- **Files that a recipe keeps beside it.** In nixpkgs a finished program can go on using one. Here it is copied into the program's own unit, under `share/lent`, and what leads to it is changed.
- **Several programs in one recipe.** Some make others for themselves first, such as the pages that a server shows. Each of those is built as a package of its own, called after both: `adguardhome.adguardhome-dashboard`. Files that a recipe brings in from beside it are fetched and read too.
- **Programs in JavaScript.** npm and yarn name every library in a file beside the source. All of them are fetched and laid out just as nixpkgs does it, so its one checksum proves the lot: each library, the file that names them, and that none is missing. `javascript.l66` does that. They are then put in place and built with no network, by the same steps as in nixpkgs. Those that a newer sort of yarn fetches can't be got yet.
- **What is fetched by a program of its own.** pnpm lays its libraries out in a way that only pnpm knows, and some recipes fetch with a tool of theirs. Such a part is made by itself, and it alone has the network, but nothing of yours. All that comes of it has to match nixpkgs' checksum, or it is thrown away.
- **Programs that come ready made.** Many are only given out finished, for a system that has its loader and its libraries in the usual places. `finished.l66` finds each program and library among the files, looks up what it asks for in the units that the recipe names, and writes into it where those are. A library that is nowhere is refused, by name, unless the recipe says that it can be done without.
- **Programs made with .NET.** nixpkgs has a list of every library, each with a checksum, and one of what comes with each version of .NET. They are fetched and proved one by one, and dotnet is told to look among those and nowhere else. The packs for programs that need no .NET to run are large, and are only fetched for one that mentions them.
- **Programs made with Maven.** That finds out what it needs while it builds. So the program is built once with the network, and what Maven had to fetch has to match nixpkgs' checksum. Then it is built again from that, shut off. This takes twice as long.
- **AppImages, and others that expect a usual system.** Such a program is started in a view of the computer that has everything in the usual places, by links in `/usr` to the units that its recipe names. An AppImage is taken out of its file first, so nothing is unpacked each time. Your files, settings, screen and network are as they are outside: this makes it run, and doesn't shut it off. The first one brings about a hundred units of libraries along, which the rest then share. Those that need libraries of 32 bits, such as Steam, can't be done yet.
- **Small things made in passing.** A script, a file of settings, a changed source, or several programs in one place by links. nixpkgs has a function for each. `helpers.nix` says what they come to, in nixpkgs' own language.
- **Programs with windows.** One made with GTK or Qt has to be told where its settings, pictures and parts are. As in nixpkgs, it is started by a script that says so, and the program itself is beside that, under a name that begins with a dot.
- **Programs in Python.** They are built by the same steps as in nixpkgs. A program is told where its own libraries are and sees no others. Before it counts as built, every library that it says it needs has to be there, in a version that will do, and the parts that its recipe names have to load.
- **What things are called.** A recipe's name for a library isn't always its unit's: `gtk3` is in `gtk+3`. `theirs.txt` has those. Names that nixpkgs gives to one version of several, such as `python3`, are read from nixpkgs itself.
- **What can't be followed is refused, all of it at once,** with the reasons. That is so for those in Python that need another version of a library than nixpkgs has, for patches that are undone and not made, and for languages whose libraries can't be fetched here yet. Of the recipes in nixpkgs' main collection, more than four in five can be followed all the way. That isn't a promise that each of them builds.
- **Anything can be said here instead.** With a `'BUILD'` of its own, only the version, the source and what it needs are taken from the recipe. A `'VERSION'` and a `'SOURCE'` make another version.

If nixpkgs has no unit under a name that the recipe uses, that is passed over, and said. If it turns out to be needed, add it to `'NEEDS'` under the name that `cybrpk` knows.

Without a recipe, the source has to be given. `'LIKE'` then asks for what nixpkgs' own unit needs when it runs, with the parts to build with. What that was only built with, such as meson, can't be seen in it, and goes in `'NEEDS'`.

To change only the files of a finished unit there is no need to build it: `'BUILD'` can copy it, from `PLACE_OF(HELLO)`, and alter the copy.

**Afterwards** what is only for finding faults is taken out, scripts are told where their programs are, and what the package leads to is looked up in it. Only that is needed from then on, so the compiler doesn't come along.

**When it is built again.** Its 32 letters stand for its source, its steps, and the exact unit behind everything it was built with, which the lock holds still. Change any of those and `switch` makes a new one. `cybrpk update` moves the tools as well, so everything is built again after it.

If a build fails, `switch` changes nothing. It shows the end of what was said, and says where the rest is.

`cybrpk clear` removes the tools once nothing needs them, and the next build fetches them again.

## What it needs

`curl`, `openssl` (version 3), `xz`, `zstd`, and `sha256sum`. A source that comes from git needs `git`, and so does a library in Rust that does, and only then. Systems and `cybrpk try` also need `bwrap`, from the bubblewrap package, and `l66`, which is looked for beside cybrpk, in the folder above it, and then along `PATH`.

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
| `systems` | Every system, by number: its units, its settings files, and a link to each program |
| `home` | People's files, in a machine started by `cybrpk vm` |
| `made` | What each package was built from, and what it needs |
| `sources` | What was downloaded to build from |
| `logs` | What was said the last time each package was built |
| `current` | A link to the system in use |
| `complete` | Which units have everything they need |
| `units` | Which store name each fetched name led to |
| `names` | The list of names |
| `work` | Files in use while fetching |

## Shutting a program off

Units from nixpkgs expect to live in `/nix/store`. `cybrpk try` uses `bwrap` to give the program a private view of the computer with that folder in place. The program can't see the user's files, the network or other programs.

## Settings

| Setting | Usual value |
|---|---|
| `CYBRPK_ROOT` | `~/cybrpk` |
| `CYBRPK_SYSTEM` | `~/mondas/system.l66` |
| `CYBRPK_HOME` | `home` in that folder; `none` keeps people's files in memory |
| `CYBRPK_KERNEL` | The running kernel, in `/boot` |
| `CYBRPK_MODULES` | Its folder in `/lib/modules` |
| `CYBRPK_OWN_KERNEL` | `kernel/made`, where `make kernel` puts Mondas's own |
| `CYBRPK_ALSO` | More kernel modules for `cybrpk vm`, such as `test_power`, a pretend battery |
| `CYBRPK_SOUND` | How `cybrpk vm` plays sound, in QEMU's words; `none` for not at all |
| `CYBRPK_CACHE` | `https://cache.nixos.org` |
| `CYBRPK_NAMES` | `https://channels.nixos.org/nixos-unstable/store-paths.xz` |
| `CYBRPK_RECIPES` | `https://raw.githubusercontent.com/NixOS/nixpkgs`, where recipes are, under the name of a commit |
| `CYBRPK_NUGET` | `https://api.nuget.org/v3-flatcontainer`, where libraries for .NET are |
| `CYBRPK_TOOLS` | The units that every package is built with: a compiler and the usual commands |
| `CYBRPK_KEY` | The public key of `cache.nixos.org` |

## Tests

`cybrpk/tests/run.sh` makes a small signed cache, with a real program in it, and fetches and runs that. It then offers units that are forged, spoiled, cut short or built to escape their folder, and checks that each is refused for the right reason. It also builds, changes, updates and goes back through a series of systems, and checks that a description can't see outside itself, that settings files can't be put anywhere else, and that the shell holds what it should. Nothing is downloaded.

With `CYBRPK_TEST_KERNEL` and `CYBRPK_TEST_MODULES` naming a kernel and its modules, it also starts a real virtual machine, uses it, restarts it and turns it off.

## Still to come

- Graphics drivers for programs run in the shell.
- What programs in other languages fetch for themselves, such as Ruby and OCaml, and those in Java that are made with Gradle.
- Recipes of nixpkgs for programs in JavaScript whose libraries yarn fetches, from its second version on.
- Installing it on a computer from the ISO.
