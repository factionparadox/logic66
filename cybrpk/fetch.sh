# Fetch a source that isn't simply a file at an address. trees.l66 runs this, in two parts, with nothing that
# can be written to but the folder it is given:
#
#   git    copies a project out of git, at one commit. This is the only part with a network
#   after  puts that, or an archive that was fetched, in a folder called "source", changes it as nixpkgs
#          says, and presses it into one file
#
# What it is to do is in HOW, one thing to a line: see HOW_FETCHED in upstream.l66. Whatever comes of
# it still has to match the checksum that nixpkgs has.
set -eo pipefail
part=$1 room=$2 address=$3
rev= root= without= after= flat= dotgit= deep= submodules= nocone= sparse=()
# A sign that has a meaning in an address is written as % and its number.
plain() { printf '%b' "${1//%/\\x}"; }
while IFS= read -r line; do
    case "$line" in
        rev=*) rev=$(plain "${line#*=}");; root=*) root=$(plain "${line#*=}");; sparse=*) sparse+=("$(plain "${line#*=}")");;
        then=*) after=$(plain "${line#*=}");; flat|dotgit|deep|submodules|nocone) printf -v "$line" 1;; git|"") ;;
        *) echo "What is to be done to a source isn't known: $line"; exit 1;;
    esac
done <<< "$HOW"
cd "$room"

if [ "$part" = git ]; then
    # None of what this person has set for git, no questions, and nothing run that comes with the project. One
    # can say where the others inside it are: those have to be somewhere far as well.
    export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null GIT_TERMINAL_PROMPT=0 GIT_ASKPASS=true HOME="$room" GIT_ALLOW_PROTOCOL=https:http:git
    case "$address" in file://*) GIT_ALLOW_PROTOCOL=file;; esac
    git init -q --initial-branch=master --template= clone
    cd clone
    git remote add origin "$address"
    if [ ${#sparse[@]} -gt 0 ]; then
        git config remote.origin.partialclonefilter blob:none
        printf '%s\n' "${sparse[@]}" | git sparse-checkout set --stdin ${nocone:+--no-cone}
    fi
    # A tag, or 40 letters that stand for a commit. Of a tag that has its name kept, git can tell the version.
    case "$rev" in HEAD|refs/*) ref=$rev;; *[!0-9a-f]*) ref=refs/tags/$rev;; *) ref=;; esac
    if [ -n "$deep" ]; then
        git fetch -q --tags origin; git checkout -q -b fetchgit "${ref:-$rev}"
    elif [ -n "$ref" ]; then
        case "$ref" in refs/tags/*) want="+$ref:$ref";; *) want=$ref;; esac
        # A site with nothing but files can't pick one commit out, and gives all of it.
        git fetch -q --no-tags --depth 1 origin "$want" || git fetch -q --no-tags origin "$want"
        git checkout -q -b fetchgit FETCH_HEAD
    elif git fetch -q --no-tags --depth 1 origin "$rev"; then git checkout -q -b fetchgit FETCH_HEAD
    else
        # Some sites give out only what has a name.
        git fetch -q --tags origin; git checkout -q -b fetchgit "$rev"
    fi
    [ -z "$submodules" ] || git submodule --quiet update --init --recursive --checkout --depth 1 || git submodule --quiet update --init --recursive --checkout
    exit
fi

if [ -d clone ]; then
    # What git keeps for itself doesn't come along, unless nixpkgs asks it something first.
    [ -n "$dotgit" ] || without=--exclude=.git
    if [ -n "$root" ]; then mv "clone/$root" source; else mv clone source; fi
else
    mkdir unpacked
    case "$NAME" in *.zip) unzip -q archive -d unpacked;; *) tar -xf archive -C unpacked --no-same-owner;; esac
    chmod -R u+rwX unpacked
    all=$(ls -A unpacked)
    if [ -n "$flat" ]; then mv unpacked source
    elif [ "$(wc -l <<< "$all")" -eq 1 ] && [ -d "unpacked/$all" ]; then mv "unpacked/$all" source
    else mv unpacked source
    fi
fi
if [ -n "$after" ]; then
    # In the words of nixpkgs, for which the source is what comes out.
    export out="$room/source" HOME="$room" TMPDIR="$room" GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_SYSTEM=/dev/null
    export rev
    . ./words.sh
    ( eval "$after" )
fi
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@1 $without -cf made source
