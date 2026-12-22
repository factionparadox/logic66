# cybrpk

The package manager of Mondas, written in LOGIC 66.

This first version fetches units from nixpkgs into a folder of its own, proves them, and can run them from there. It installs nothing and changes nothing else on the computer. Nix is not needed.

| Command | What it does |
|---|---|
| `cybrpk fetch NAME` | Gets a unit and everything it needs |
| `cybrpk try NAME ...` | Runs a fetched unit, handing it any words that follow |
| `cybrpk names` | Gets the newest list of names |

`NAME` is a name (`hello`), a name and version (`hello-2.12.2`), or a full store name. If a name has more than one version, cybrpk lists them and stops.

## What it needs

`curl`, `openssl` (version 3), `xz`, `zstd`, and `sha256sum`. `cybrpk try` also needs `bwrap`, from the bubblewrap package.

## What is proved, and how

nixpkgs' cache holds a page about each unit, signed with the cache's key. The page gives the unit's checksum, its size, and everything it needs.

1. The page must be about the unit that was asked for.
2. The signature must be from the expected key. Nothing on the page is acted on before that, and nothing it needs is looked up.
3. The archive must match the signed checksum and size.
4. The archive is unpacked to one side. Names that would lead outside the folder, names out of order, and anything left over are refused.
5. The finished unit is moved into the store in one step, so the store never holds half a unit.

The list that turns names into store names is not signed. It arrives over a secure connection, and every unit it leads to must still pass every check above. A false list could offer the wrong unit, but not an altered one.

## Where things are kept

Everything is in `~/cybrpk`. Removing that folder removes every trace.

| Folder | What it holds |
|---|---|
| `nix/store` | The units |
| `units` | Which store name each fetched name led to |
| `names` | The list of names |
| `work` | Files in use while fetching |

## Running a unit

Units from nixpkgs expect to live in `/nix/store`. `cybrpk try` uses `bwrap` to give the program a private view of the computer with that folder in place. The program can't see the user's files, the network or other programs.

## Settings

| Setting | Usual value |
|---|---|
| `CYBRPK_ROOT` | `~/cybrpk` |
| `CYBRPK_CACHE` | `https://cache.nixos.org` |
| `CYBRPK_NAMES` | `https://channels.nixos.org/nixos-unstable/store-paths.xz` |
| `CYBRPK_KEY` | The public key of `cache.nixos.org` |

## Tests

`cybrpk/tests/run.sh` makes a small signed cache, with a real program in it, and fetches and runs that. It then offers units that are forged, spoiled, cut short or built to escape their folder, and checks that each is refused for the right reason. Nothing is downloaded.

## Still to come

Reading what to install from a `'SYSTEM'`, building units from recipes, keeping earlier systems to go back to, and removing what is no longer used.
