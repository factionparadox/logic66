# What nixpkgs' own steps are written with, that is needed both when a source is fetched and when it is built.

# In place of a text in a file, another. --replace-fail has to find it.
substituteInPlace() {
    local files=() f text from to how
    while [ $# -gt 0 ] && [[ "$1" != --* ]]; do files+=("$1"); shift; done
    for f in "${files[@]}"; do
        [ -f "$f" ] || { echo "substituteInPlace: $f isn't there"; return 1; }
        text=$(cat "$f"; echo x); text=${text%x}
        set -- "$@" --end
        while [ "$1" != --end ]; do
            how=$1; shift
            case "$how" in
                --replace|--replace-fail|--replace-warn|--replace-quiet) from=$1 to=$2; set -- "${@:3}" "$how" "$from" "$to";;
                --subst-var) from="@$1@" to=${!1}; set -- "${@:2}" "$how" "$1";;
                --subst-var-by) from="@$1@" to=$2; set -- "${@:3}" "$how" "$1" "$2";;
                *) echo "substituteInPlace: $how isn't known"; return 1;;
            esac
            if [[ "$text" == *"$from"* ]]; then text=${text//"$from"/"$to"}
            elif [ "$how" = --replace-fail ]; then echo "substituteInPlace: $f has no $from"; return 1
            fi
        done
        shift                               # --end
        printf '%s' "$text" > "$f"
    done
}
