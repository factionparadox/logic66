# LOGIC 66

LOGIC 66 is the language of Mondas. It does three jobs with one set of words:

1. **Describes** a system: its packages, services and settings.
2. **Decides**, while the machine is running, by keeping rules true.
3. **Does** things: ordinary programs, such as cybrpk, init, Mondas WC and the compiler itself.

Its look comes from CORAL 66 (quoted capitals) and its approach from Forth (a small core, with everything else defined from it). It is compatible with neither.

Sections marked **Planned** are designed but not built. Section 9 lists the state of each part.

## 1. How it looks

```
-- A comment runs from two dashes to the end of the line.

'PROGRAM' HELLO;
'BEGIN'
  PRINT("Hello, world.");
'END'
```

- **Keywords** are capitals in single quotes: `'IF'`, `'BEGIN'`.
- **Names** are capitals, digits and underscores, starting with a letter: `SCREEN_RATE`.
- **Text** goes in double quotes: `"foot"`. A backslash escapes: `\"`, `\\`, `\n`, `\t`. `\(` puts a value in it: see below. Text of several lines goes between `"""` and `"""`.
- **Numbers** are plain: `66`. Underscores may split long ones: `1_000_000`. After `0x` they are hexadecimal: `0x0A1A6B`.
- **Assignment** is `:=`. **Comparison** is `=`, `<>`, `<`, `>`, `<=`, `>=`.
- **Statements end with a semicolon.** One is not needed after `'END'`, and there must be none before `'ELSE'`. Line breaks and spaces mean nothing.
- Files end in `.l66` and are UTF-8.

**A value inside text** goes between `\(` and `)`:

```
PRINT("port \(PORT), and \(COUNT(NAMES) - 1) more");
```

It can be anything that gives text, a number, a truth or a switch. In a `"""` text it works in the same way. Where the two characters themselves are wanted, `\\(` gives them.

**Text of several lines** starts on the line after `"""`, and is taken exactly as written, with no escapes but `\(`. The closing `"""` is on a line of its own. However far it is indented is taken off every line:

```
'LET' SETTINGS := """
    [main]
    font="Mondas Anchor"
    """;
```

**Text from a file.** `'FILE' "notes.txt"` is what that file held when the program was made. The name is taken from where the source is. The program then carries the text itself, and doesn't need the file again.

**The plain form.** Quotes and capitals are optional when typing. `if`, `If` and `'IF'` all mean `'IF'`, and `screen_rate` means `SCREEN_RATE`. `l66 tidy` rewrites a file in the proper form. The compiler accepts both.

**Reserved words.** A keyword can't be used as a name. The exception is the words that only belong to packages and systems, such as `CONTAINS`, `FILE` and `VERSION`: without quotes, these are ordinary names.

**One name, one value.** The name of a value can't be reused while the first is still in sight. It may match the name of a procedure, function or record, because only those are followed by brackets.

## 2. Kinds of value

| Kind | What it holds |
|---|---|
| `'TRUTH'` | `'TRUE'` or `'FALSE'`, and nothing else |
| `'NUMBER'` | A whole number, 64 bits, signed |
| `'TEXT'` | UTF-8 text |
| `'LIST' 'OF'` kind | Any number of one kind, counted from 1 |
| `'TABLE' 'OF'` kind | Any number of one kind, each found by its name |
| `'RECORD'` | Named fields, each with its own kind |
| `'SWITCH'` | One of a few named positions |
| `'PROCEDURE'(...)`, `'FUNCTION'(...) :` kind | Something to call |
| `'BYTES'` | Raw data |

- **No empty value.** There is no null. Something that might be missing refuses (section 5).
- **No silent conversion.** A number is never treated as a truth, or a text as a number.
- **No silent overflow.** A sum too big for 64 bits refuses. It does not wrap round.
- **Copies behave like copies.** Changing one never changes another. Underneath, copies share memory until one of them changes, and memory is handed back as soon as nothing holds it. There is no garbage collector to wake the processor.

### Lists

```
'LET' NAMES := ["foot", "fcft"];
'LET' NONE  := 'LIST' 'OF' 'TEXT';      -- a new empty list needs its kind

'ADD' "pixman" 'TO' NAMES;
NAMES[1] := "firefox";
PRINT(NAMES[3]);

'TAKE' 1 'FROM' NAMES;                  -- those after it move up
'IF' "fcft" 'IN' NAMES 'THEN' ...
NAMES := NAMES + ["wayland"];           -- two lists as one
NAMES := SLICE(NAMES, 2, 1);            -- one item, from place 2
NAMES := [];                            -- and none, of the kind it already is
NAMES := SORTED(NAMES);
```

A place that doesn't exist refuses: `List. No such place`.

`SORTED` puts numbers from lowest to highest, text and bytes in the order of their bytes, and switches in the order of their positions. For anything else, or any other order, give it a function that says whether the first of two goes before the second: `SORTED(UNITS, SMALLER)`. Items that are equal stay in the order they were in.

### Lists from lists

`'EACH'` in the place of a value makes a new list, or a table, out of what there is:

```
'EACH' N 'IN' NAMES 'GIVES' N + "-dev"                    -- something for every item
'EACH' N 'IN' NAMES 'WHERE' LENGTH(N) > 3                 -- only some of them
'EACH' U 'IN' UNITS 'WHERE' U.SIZE > 9 'GIVES' U.NAME     -- both
'EACH' U 'IN' UNITS 'GIVES' U.NAME : U.VERSION            -- a table
'EACH' U 'IN' UNITS 'EACH' N 'IN' U.NEEDS 'GIVES' N       -- every need of every unit, in one list
```

Of a table, it goes through the names. If a table is given the same name twice, the later one stays. The value after `'GIVES'` goes on as far as it can, so in the middle of something longer the whole needs brackets.

### Tables

```
'LET' SIZES := ["foot" : 12, "fcft" : 7];
'LET' EMPTY := 'TABLE' 'OF' 'NUMBER';

SIZES["pixman"] := 30;                  -- adds it, or replaces it
'TAKE' "foot" 'FROM' SIZES;
'IF' "fcft" 'IN' SIZES 'THEN' PRINT(TEXT_OF(SIZES["fcft"]));

'FOR' 'EACH' NAME 'IN' SIZES 'DO' PRINT(NAME);
```

The names are text. They are always kept in order, so a table that holds the same things always gives them in the same order. Asking for a name that isn't there refuses.

### Records

```
'RECORD' UNIT;
  NAME    : 'TEXT';
  VERSION : 'TEXT';
  NEEDS   : 'LIST' 'OF' 'TEXT';
'END'

'LET' U := UNIT(NAME := "foot", VERSION := "1.24", NEEDS := ["wayland", "fcft"]);
U.VERSION := "1.25";
'ADD' "pixman" 'TO' U.NEEDS;
```

`'WITH'` gives a copy with some of it changed, and leaves the first as it was:

```
'LET' NEWER := U 'WITH' (VERSION := "1.26", NEEDS := U.NEEDS + ["utf8proc"]);
```

Every field must be given when a record is made, in any order. A record can hold a list of its own kind, but not itself directly, since that would never end.

### Switches

```
'SWITCH' LAMP := RED, AMBER, GREEN;

'LET' NOW := LAMP.RED;
PRINT(TEXT_OF(NOW));                    -- RED
```

A switch is always in one of its positions and is never mixed up with a number, some text or another switch. That is what makes it better than text for keeping track of a state: a misspelt position is rejected, and a `'CASE'` that forgets one is too.

### Procedures as values

A procedure or function named without brackets is a value. It can be handed over, kept, and called wherever it ends up:

```
'RECORD' BUTTON;
  LABEL : 'TEXT';
  DOES  : 'PROCEDURE'('TEXT');
'END'

'LET' B := BUTTON(LABEL := "Suspend", DOES := SUSPEND);
B.DOES("now");

'FUNCTION' APPLIED(F : 'FUNCTION'('NUMBER') : 'NUMBER', N : 'NUMBER') : 'NUMBER';
'BEGIN' 'ANSWER' F(N); 'END'
```

It has to take and give exactly what its kind says. Something that is part of the language, such as `PRINT`, can't be handed over by itself, but a procedure that uses it can.

### Functions made on the spot

One can also be written where it is wanted, without a name:

```
'LET' LATER := 'FUNCTION'(N : 'NUMBER') 'GIVES' N + HOURS;

UNITS := SORTED(UNITS, 'FUNCTION'(A : UNIT, B : UNIT) 'GIVES' A.SIZE < B.SIZE);

BUTTON(LABEL := "Open", DOES := 'PROCEDURE'(T : 'TEXT') 'BEGIN' OPEN(FOLDER, T); 'END')
```

- After `'GIVES'` comes the answer, and its kind follows from that. For more than one step, give the kind, and then a block: `'FUNCTION'(A : 'TEXT') : 'NUMBER' 'BEGIN' ... 'END'`.
- **It remembers what is around it.** `HOURS` and `FOLDER` are kept as they are when it is made, wherever it goes. What changes afterwards doesn't change it, and it can't change them.
- A function can make and answer with another: `ADDER(5)(1)`.
- Two are equal if they are from the same place in the program and remember the same.
- C can be given one. It is then kept until the program ends, since C may call it at any time.

### Any kind

A function that does the same for every kind of value says so with `'ANY'` and a name for the kind:

```
'FUNCTION' REVERSED(L : 'LIST' 'OF' 'ANY' ITEM) : 'LIST' 'OF' ITEM;
'BEGIN'
  'LET' OUT := 'LIST' 'OF' ITEM;
  'FOR' I := 1 'TO' COUNT(L) 'DO' 'ADD' L[COUNT(L) + 1 - I] 'TO' OUT;
  'ANSWER' OUT;
'END'
```

- **What it is given says what `ITEM` is,** each time it is called. Everything else that is an `ITEM` has to fit: `REVERSED([1, 2])` is a list of numbers.
- It can use more than one: `'FUNCTION' FOLDED(L : 'LIST' 'OF' 'ANY' A, FIRST : 'ANY' B, F : 'FUNCTION'(B, A) : B) : B;`
- It is checked for the kinds that it is used with, and not before. A report then says what they were.
- It can't be handed over by itself, since nothing would say which kind is meant.

`mondas/lists.l66` has the usual ones.

## 3. Logic and sums

`'NOT'`, `'AND'` and `'OR'` work on truths only. `'AND'` and `'OR'` stop as soon as the answer is known.

**Mixing `'AND'` with `'OR'` needs brackets.** The compiler rejects the first of these and accepts the second:

```
A 'AND' B 'OR' C          -- rejected: it could mean two things
(A 'AND' B) 'OR' C        -- accepted
```

A choice between two values:

```
RATE := 'IF' ON_BATTERY 'THEN' 60 'ELSE' 120;
```

Sums use `+`, `-`, `*`, `/` and `'MOD'` (the remainder). Division drops the fraction, so `-7 / 2` is `-3`. Dividing by zero refuses. `+` also joins two texts, or two lots of bytes.

`=` and `<>` compare any two values of the same kind. Lists, tables and records are compared all the way through. `<`, `>`, `<=` and `>=` work on numbers, and on text and bytes, which go in the order of their bytes.

`'IN'` says whether a list holds a value, or a table a name.

### Cases

```
'CASE' NOW
  'OF' LAMP.RED              'THEN' STOP_ALL();
  'OF' LAMP.AMBER, LAMP.GREEN 'THEN' CARRY_ON();
'END'

'LET' WORDS := 'CASE' COUNT(NAMES) 'OF' 0 'THEN' "none" 'OF' 1, 2 'THEN' "a few" 'OTHERWISE' "many" 'END';
```

- The first form does something and the second gives a value. The values after `'OF'` are looked at in order, and what follows the first that is the same is used.
- **For a switch or a truth, every possibility has to be dealt with,** or there has to be an `'OTHERWISE'`. The compiler names any that are missing. Adding a position to a switch therefore finds every `'CASE'` that has to change.
- For anything else, a `'CASE'` that gives a value needs an `'OTHERWISE'`. One that does something does nothing if none of its values is the same.
- The same value twice is rejected.

## 4. Facts, rules and events

These say what follows from what is known. In a `'SYSTEM'` they go to init, which follows them while the machine runs. In a `'PROGRAM'`, the program follows them itself: see the end of this section.

A **fact** comes from outside: hardware, the network, a person. It is a truth or a number.

A **rule** is worked out from facts and other rules. Nothing can set it directly.

```
'FACT' QUIET : 'TRUTH';

'RULE' SAVING      := ON_BATTERY 'AND' BATTERY_LEVEL < 30;
'RULE' SCREEN_RATE := 'IF' SAVING 'THEN' 60 'ELSE' 120;
```

A service can run only while something is so:

```
'SERVICE' BACKUP;
  'RUN'   "backup-everything";
  'WHILE' 'NOT' ON_BATTERY 'AND' ONLINE;
'END'
```

- **A rule can use** other facts and rules, `'AND'`, `'OR'`, `'NOT'`, `'IF'`, comparisons and sums. Anything in it that depends on no fact, such as a function's answer or an option, is worked out when the system is built.
- **A fact can't decide what a system contains,** because it isn't known until the machine runs. The compiler says so.
- **When a fact changes,** only the rules that depend on it are worked out again. Otherwise init sleeps.
- **Rules may not depend on themselves,** directly or in a circle. The compiler finds the circle and prints it.

`'USE' "mondas/facts.l66";` gives the facts init finds by itself:

| Fact | What it is |
|---|---|
| `ON_BATTERY` | Whether the machine is running on its battery |
| `BATTERY_LEVEL` | How full the battery is, from 0 to 100; 100 if there is none |
| `ONLINE` | Whether there is a way out to other networks |

The kernel tells init when any of these may have changed. Not every battery says when its level does, so if something depends on `BATTERY_LEVEL` and there is a battery, init looks once a minute.

Any other fact is set by hand. It begins as `'FALSE'` or 0, unless it is given something else to begin as: `'FACT' QUIET := 'TRUE';`. Inside Mondas:

| Command | What it does |
|---|---|
| `mondas facts` | Lists the facts and rules, and what each is now |
| `mondas why NAME` | Says why a rule, a fact or a service is as it is |
| `mondas set NAME VALUE` | Sets a fact by hand, whatever the hardware says |
| `mondas release NAME` | Lets the hardware decide it again |

```
> mondas why saving

 SAVING
 ------

    Value.     False, for 6 s
    Rule.      ON_BATTERY 'AND' (BATTERY_LEVEL < 30)
    Analysis.
               BATTERY_LEVEL is 50
```

### Events

An **event** acts once, at the moment something becomes true, or each time a fact or rule changes:

```
'SYSTEM' MONDAS;
  'WHEN' SAVING 'RUN' "notify", "Saving power";
  'WHEN' 'CHANGED' SCREEN_RATE 'RUN' "set-rate", SCREEN_RATE;
'END'
```

- `'RUN'` takes the same words as a service's. A word that depends on a fact is worked out at that moment.
- An event acts again only after its truth has stopped holding. If it holds when the machine starts, it acts then.
- `'CHANGED'` doesn't count the first time a value is found.
- `mondas log events` shows what they have printed, and any that couldn't be run.

### In a program

A `'PROGRAM'` can keep facts, rules and events of its own. It changes a fact by setting it, and everything that follows is done before the next statement:

```
'FACT' SCREEN, INPUT : 'TRUTH';
'FACT' WINDOWS := 'LIST' 'OF' 'TEXT';

'RULE' READY := SCREEN 'AND' INPUT;
'RULE' BAR   := JOINED(WINDOWS, " | ");

'WHEN' READY           'DO' PRINT("Operational");
'WHEN' 'CHANGED' BAR   'DO' DRAW(BAR);

'PROGRAM' EXAMPLE;
'BEGIN'
  SCREEN := 'TRUE';
  INPUT  := 'TRUE';                     -- prints Operational
  'ADD' "foot" 'TO' WINDOWS;            -- draws the bar
'END'
```

- Here facts and rules can be any kind of value, and rules can call functions. A fact that is a list, a table, a record or a switch has to be given its first value.
- **All rules settle before any event acts,** so an event never sees a half-changed state. Events act in the order they are written.
- An event can change facts. The rules settle again and the events look again, until nothing changes. If that never happens, the program refuses: `Events. They never settle`.
- Setting a fact to what it is already does nothing.

## 5. Programs

A file that can be run has one `'PROGRAM'`, which is where it starts. Procedures do something. Functions give an answer. Definitions can be written in any order.

```
'PROCEDURE' INSTALL(WANTED : 'TEXT');
'BEGIN'
  'LET' U := FIND_UNIT(WANTED);
  'FOR' 'EACH' PART 'IN' U.NEEDS 'DO' INSTALL(PART);
  FETCH(U);
  'IF' 'NOT' VERIFIED(U) 'THEN' 'REFUSE' "Checksum. False";
  STORE(U);
'END'

'FUNCTION' DOUBLE(N : 'NUMBER') : 'NUMBER';
'BEGIN'
  'ANSWER' N * 2;
'END'
```

- `'LET'` makes a new name. Its kind is worked out from the value.
- `'WHILE' ... 'DO'`, `'FOR' 'EACH' ... 'IN' ... 'DO'` and `'FOR' I := 1 'TO' 10 'DO'` are the loops. `'FOR' 'EACH'` goes through a list, or the names in a table, as it was when the loop began.
- `'BEGIN' ... 'END'` groups several statements into one.
- `'LEAVE'` ends a procedure early, and a program too.
- Every path through a function must reach an `'ANSWER'`, and an answer can't be ignored. The compiler checks both.

### Shared names

A `'LET'` outside everything else makes a name that the whole program can use and nothing can change:

```
'LET' LIMIT := 5 * 60;
```

These are worked out once, before the program starts, in the order they are written. Those in a file brought in by `'USE'` come first. Using one too early is rejected, or refuses if it happens inside a function.

### Refusing

`'REFUSE'` is how anything fails. It stops the procedure, and the one that called it, and so on upwards, until something handles it:

```
'ATTEMPT' FETCH(U)
'REFUSED' REASON 'DO' PRINT("Source. " + REASON);
```

If nothing handles it, the program ends, prints the reason and the line, and reports failure. Nothing fails silently.

### Several files

```
'USE' "../lib/text.l66";
```

The name is taken from where the file that says it is. Each file is brought in only once, however many others use it.

### Part of the language

| Name | What it does |
|---|---|
| `PRINT(text)` | Prints a line |
| `SAY(text)` | Prints without ending the line |
| `KEY()` | Waits for one key, without Enter, and gives its number |
| `FORGET_KEYS()` | Throws away keys typed before now, so that the next `KEY` is a fresh one |
| `KEYS(milliseconds)` | Everything typed since last time, as bytes, waiting that long for something; below 0 means for ever. Gives none if the time runs out or the terminal changes size |
| `TAKE_TERMINAL()` | Gives the program the whole terminal: keys come one by one, unseen, and so do presses of the pointer. What was there comes back when the program ends, however it ends |
| `GIVE_TERMINAL_BACK()` | Gives it back sooner, so that another program can use it |
| `TERMINAL_SIZE()` | Two numbers: how many lines the terminal has, and how many characters in each |
| `TEXT_OF(value)` | Turns a number, a truth or a switch into text. Bytes become text too, if they are UTF-8, and refuse if not |
| `WRITTEN_OUT(value)` | Any value at all, as it would be written in LOGIC 66, for looking at |
| `BYTES_OF(text)` | The bytes that make up a text |
| `COUNT(list)` | How many items a list or table holds |
| `SORTED(list)` | The list in order: see section 2 |
| `LENGTH(data)` | The length of text or bytes, in bytes |
| `SLICE(data, first, count)` | Part of text, bytes or a list. Refuses to cut a character of text in half |
| `BYTE_AT(data, place)` | One byte of text or bytes, as a number |
| `BYTE(number)` | The single byte with that number, from 0 to 255 |
| `CHARACTER(number)` | The character with that number, from 0 to 127, as text |
| `READ_FILE(name)` | The whole of a file, as text |
| `READ_BYTES(name)` | The whole of a file, as bytes |
| `READ_PART(name, from, count)` | Some of it: that many bytes, the first of the file being number 1, or fewer if it ends before that. A disk can be read so |
| `WRITE_FILE(name, data)` | Replaces a file, or makes it, from text or bytes |
| `MAKE_FOLDER(name)` | Makes a folder |
| `MAKE_LINK(name, target)` | Makes a link called `name` that leads to `target` |
| `MAKE_RUNNABLE(name)` | Lets a file be run as a program |
| `MOVE(name, new name)` | Moves or renames, in one step |
| `REMOVE(name)` | Removes a file, a link, or a folder with nothing in it |
| `EXISTS(name)` | Whether anything has that name |
| `NAMES_IN(folder)` | A list of the names in a folder, as bytes, in no particular order |
| `ABOUT(name)` | Five numbers: 1 for a file, 2 for a folder, 3 for a link to nowhere, 4 for anything else; its size in bytes; when it last changed, in seconds since 1970; who may use it, as `chmod` counts; and 1 if it is a link |
| `SETTING(name)` | Something from the program's surroundings, such as `HOME` |
| `ARGUMENTS()` | The words given to the program when it was started |
| `COMMAND(list of text)` | Runs another program, waits, and gives its exit code |
| `OUTPUT_OF(list of text)` | The same, but gives what the program printed, and refuses unless it ended with 0 |
| `PROGRAM_PLACE()` | The full name of the file this program is in |
| `STOP(number)` | Ends the program at once, with that exit code |

A program that fills the terminal should begin with `lib/screen.l66`, which says what was pressed by name, draws everything at once and measures text in characters. `apps/files.l66` and `apps/edit.l66` are made with it.

File names may be text or bytes, because Linux allows names that are not UTF-8.

These are for programs that look after others, such as init:

| Name | What it does |
|---|---|
| `START(list of text, surroundings, terminal)` | Starts another program and carries on. Gives its number. The surroundings are texts such as `"HOME=/root"`, and it gets no others. The terminal can be `""`, or a file for what the program prints |
| `FOR_USER(number, list of numbers)` | Has the next `START` run as that user, in those groups, the first being the main one |
| `NEXT_EVENT(milliseconds)` | Sleeps until something happens, or that long; below 0 means for ever. Gives a list: a program's number and its exit code when one ends, 0 and a signal's number when this program is sent one, or nothing if the time ran out |
| `HEAR_HARDWARE()` | From then on, `NEXT_EVENT` also gives 0 and 29 when the kernel has news of a device or the network |
| `HEAR_FOLDER(name)` | The same, when something is put in that folder |
| `GIVE(name, user, group)` | Makes a file or folder theirs, by their numbers |
| `ALLOW(name, number)` | Says who may use a file, as `chmod` does: 448 is its 700 |
| `SEND(number, signal)` | Sends a signal to a program, or to all of them for -1 |
| `MOUNT(what, where, sort, options)` | Brings in a disk or a folder. Options that begin with `ro` make it read-only. The sort `bind` shows a folder in a second place, and `change` gives a place other options |
| `MOVE_ROOT(folder)` | Has what is mounted on that folder be the root of everything, for this program and those it starts |
| `LOAD_MODULE(name)` | Gives the kernel a part of itself from a file |
| `HOST_NAME(text)` | Names the computer |
| `SET_LIMIT(limit, amount)` | The most of something that this program and those it starts may have, by the kernel's number: 7 is open files, 14 real time |
| `TAKE_RESTART_KEYS()` | Has Ctrl-Alt-Delete send a signal to the first program |
| `POWER_OFF()`, `RESTART()` | Puts everything on its disk, then ends or restarts the machine |

`COMMAND`, `OUTPUT_OF` and `START` hand over each word exactly as it is. No shell is involved, so nothing in a word can be mistaken for an instruction.

`lib/text.l66` adds `FIND`, `STARTS`, `ENDS`, `SPLIT`, `JOINED`, `CAPITALS`, `SMALL_LETTERS`, `TRIM`, `BLANK` and `NUMBER_OF`. It is written in LOGIC 66.

### Calling C

A library written in C is declared, and then used like any procedure:

```
'EXTERNAL' "wayland-server";
  'HEADER' "wayland-server-core.h", "helpers.h";
  'HANDLE' DISPLAY 'AS' "struct wl_display";
  'FUNCTION' NEW_DISPLAY : DISPLAY 'AS' "wl_display_create";
  'PROCEDURE' STOP(D : DISPLAY, CODE : 'NUMBER' 'AS' "int") 'AS' "helpers_stop";
  'FUNCTION' SERIAL(D : DISPLAY) : 'NUMBER' 'AS' "wl_display_get_serial(D)";
'END'
```

- After `'EXTERNAL'` come the libraries, by the names `pkg-config` knows them by. There need not be any: C's own functions are always there.
- `'HEADER'` names what C has to include. One of the program's own is looked for beside the file that names it.
- `'HANDLE'` is something of C's that is only kept, compared with `=` and passed on. `'AS'` says what it points to. No handle is mixed up with another, or with a number.
- The last `'AS'` is what C has to do. If it is only a name, that function is called with everything given. Otherwise it is any value in C, where what was given goes by its own name: `"S->width"`, `"set_scale(S, N / 1000.0)"`. Without an `'AS'`, it is the function of the same name in small letters.
- A number can say which kind of number C wants. One that doesn't fit refuses.

| Kind | In C | Given | Answered |
|---|---|---|---|
| number | `long` | yes | yes |
| truth | `long`, 0 or 1 | yes | yes |
| switch | `long`, counting positions from 0. C can write `l66_LAMP_RED` | yes | yes, and refuses if there is no such position |
| text | `const char *` | yes, but refuses if it holds a zero byte | copied, and refuses if it is null or not UTF-8 |
| bytes `B` | `const void *B, long B_length` | yes | copied, from a `struct l66_bytes`, which has `data` and `length` |
| handle | a pointer | yes | yes, and refuses if it is null |
| procedure | `void *` | if it takes and answers only plain values | no |

C can be given up to six values, and bytes count as two. Text and bytes are only lent: C has to copy what it wants to keep.

C calls a procedure it was given with `l66_call(code, count, values)`, where the values are an array of `long`. It refuses with `l66_refuse("Why")`. C can't be stopped half-way, so when something refuses while C is running, C first finishes what it was doing. `l66_call` gives 0 meanwhile, and does nothing more. Then the refusal carries on from where C was called.

C's own compiler checks every declaration against the library's headers, and its messages give the line in the LOGIC 66 file. What it can't check is whether C keeps its own rules, such as not using something after it has gone. These declarations are therefore best kept in files of their own.

A program that declares anything `'EXTERNAL'` needs `cc` to be built, and uses the C library. A `'SYSTEM'` can't use them.

## 6. Packages and systems

### Systems

A **system** is a whole machine, described in one file and whatever that file uses. It takes the place of `'PROGRAM'`, and everything else in the language works inside it:

```
'USE' "desk.l66";

'LET' LAPTOP := 'TRUE';
'LET' FONTS  := ["eb-garamond", "dejavu-fonts"];

'SYSTEM' MONDAS;
  'CONTAINS' FIREFOX, FISH, GNOME_THEMES;
  'CONTAINS' FONTS;
  'IF' LAPTOP 'THEN' 'CONTAINS' POWERTOP;
  DESK();                       -- a procedure in desk.l66
'END'
```

- **`'CONTAINS'` adds units**, and can be used any number of times, in any file. Asking for the same unit twice is not a mistake.
- **A bare name is a unit**, in small letters with dashes for underscores: `GNOME_THEMES` is `gnome-themes`. If a value has that name, the value is used instead: text, or a list of text.
- **Any other name goes in double quotes**: `'CONTAINS' "hello-2.12.3";`
- **`'CONTAINS'` can be in a procedure or function**, so one file can offer parts for another to call. A program that is not a system can't use it.

### Settings for programs

`'PROGRAM' ... 'END'` inside a system holds the settings files of one program:

```
'SYSTEM' MONDAS;
  'CONTAINS' FOOT;

  'PROGRAM' FOOT;
    'FILE' "foot.ini" := """
        [main]
        font=Mondas Anchor:size=12
        """;
    'IF' LAPTOP 'THEN' 'FILE' "extra/laptop.ini" := LAPTOP_SETTINGS();
  'END'
'END'
```

- The program's name is the folder its settings go in: `foot/foot.ini`. It follows the same rule as a unit's name, or can be given as text. It doesn't add the unit: `'CONTAINS'` does that.
- `PLACE_OF("name")` gives the full name of a unit's folder, for settings that need one: `PLACE_OF("nss-cacert") + "/etc/ssl/certs/ca-bundle.crt"`. The unit comes with the system. It works in the words of a service too.
- What a file holds is any text, so it can be worked out, chosen, or come from a function. It can be kept beside the system file too: `'FILE' "foot.ini" := 'FILE' "settings/foot.ini";`
- Any statement can go in the block, and the block can go in a procedure.
- Giving a file twice with the same text is not a mistake. Giving it twice with different text is refused, naming both lines.

`cybrpk/README.md` says how programs find these files.

### Services

A **service** is a program that init keeps running for as long as the machine is on:

```
'SERVICE' NETWORK;
  'FROM' BUSYBOX;
  'RUN'  "busybox", "udhcpc", "-f", "-i", "eth0";
'END'
```

- **`'RUN'`** gives the program and its words: text, or lists of text. No shell is involved.
- **`'FROM'`** names the unit the program is in. The unit comes with the system, but its programs are not put among the ones people use. Without `'FROM'`, the program is one of the system's own.
- **`'WHILE'`** has it run only while something is so: see section 4.
- **It must stay in the foreground.** Most programs that go into the background by themselves have an option not to.
- A service can be in a module, a procedure or an `'IF'`, as anything else can.

After `'RUN'` come any of these, in any order:

| Clause | What it does |
|---|---|
| `'WHILE' truth;` | Runs it only while that is so |
| `'AS' "name";` | Runs it as that person, in their own folder, and not as the administrator |
| `'WITH' "NAME=value", ...;` | Adds to its surroundings, in place of anything usual with the same name |
| `'MAKES' "/run/file";` | It isn't ready until it has made this file |
| `'ONCE';` | It has one thing to do, and is ready when it has done it |
| `'EVERY' 6 'HOURS';` | The same, but it is done again that long after. `'SECONDS'`, `'MINUTES'` and `'DAYS'` work too |
| `'MEMORY' 512;` | It gets no more than so many megabytes. What goes over is ended |
| `'PROCESSOR' 50;` | It gets no more than so many hundredths of one processor. 200 is two whole ones |
| `'HIDES' "/home", ...;` | It can't look in these |
| `'OFFLINE';` | It has no network |
| `'SETTING' "Name" := "value";` | Anything else that systemd has a name for and `cybrpk/README.md` lists, such as `"ProtectSystem" := "strict"` |

**A service that needs another says so as logic.** `'READY'` and a service's name is a truth, which can be used wherever a fact can:

```
'SERVICE' SEATS;
  'FROM'  SEATD;
  'RUN'   "seatd", "-g", "seat";
  'MAKES' "/run/seatd.sock";
'END'

'SERVICE' DESKTOP;
  'RUN'   "mondas-wc";
  'AS'    "kit";
  'WHILE' 'READY' SEATS 'AND' BATTERY_LEVEL > 5;
'END'
```

There is no other list of what depends on what, and no order to give. A service is ready as soon as it runs, unless it has `'MAKES'`, `'ONCE'` or `'EVERY'`. If it stops being ready, whatever needs it stops too. A task that has been done stays done, and is done again if its `'WHILE'` stops holding and then holds once more. Waiting for a service that the system hasn't got is refused before anything changes.

Everything that a service starts belongs to it. When the service stops or ends, all of that does too.

**Many units already say how their own service is to be run**, in the files that systemd reads. `'ASSIMILATE'` takes one as it is:

```
'ASSIMILATE' "upower.service" 'FROM' UPOWER;

'SERVICE' BROKER;
  'FROM'       MOSQUITTO;
  'ASSIMILATE' "mosquitto.service";
  'MEMORY'     64;                      -- what is said here goes before what the file says
  'SETTING'    "Person" := "mosquitto";
'END'
```

In a line of its own, the service is called what the file is: `UPOWER` here. In a `'SERVICE'` it takes the place of `'RUN'`, and any of the clauses above can follow. If there is a `'RUN'` after it, that is what runs, with everything else as the file says. `cybrpk/README.md` has what becomes of such a file.

If one ends, init starts it again, waiting a little longer each time. If it ends five times in a row within 10 seconds of starting, init leaves it alone and calls it a fault. These commands are for use inside Mondas:

| Command | What it does |
|---|---|
| `mondas services` | Lists the services, and whether each is running |
| `mondas why NAME` | Says why one is or isn't running |
| `mondas log NAME` | Shows what it has printed since the machine started |
| `mondas stop NAME`, `mondas start NAME` | Stops it, or starts it again |
| `mondas off`, `mondas restart` | Turns the machine off, or restarts it |
| `mondas sleep` | Stops everything where it is until the machine is woken |

### Modules

A **module** is a part of a system that can be adjusted without being read. It declares options, then does what they ask:

```
'MODULE' DESK;
  -- Whether to have a desktop.
  'OPTION' ENABLE  := 'FALSE';
  -- How many columns the board has.
  'OPTION' COLUMNS := 6;
  -- Programs to open at the start.
  'OPTION' OPENS   := ["foot"];
  -- The name to show.
  'OPTION' TITLE   : 'TEXT';

  'IF' ENABLE 'THEN' 'BEGIN'
    'CONTAINS' MONDAS_WC, OPENS;
    ...
  'END'
'END'
```

A system sets them:

```
'USE' "desk.l66";

'SYSTEM' MONDAS;
  DESK.ENABLE := 'TRUE';
  DESK.TITLE  := "Mondas";
  'ADD' "firefox" 'TO' DESK.OPENS;
'END'
```

- **An option has a usual value or a kind.** One with only a kind has to be given before anything uses it.
- **Options come first** in a module. Inside it, they go by their own names. Everywhere else, the module's name comes first.
- **Mistakes are found before anything runs:** an option that doesn't exist, or a value of the wrong kind.
- **Setting an option twice** is refused unless both values are the same, and the report names both lines. To build a list from several places, use `'ADD'`.
- **`'OVERRIDE'` settles it.** `'OVERRIDE' DESK.COLUMNS := 8;` wins over every ordinary setting and `'ADD'`, wherever they are. Two overrides that differ are refused.
- **An option can't change once it has been used,** so the order of a file never changes what it means.

A module can set another's options. The system runs first, then the modules, with any that sets an option ahead of those that use it. Modules that set each other's options in a circle are rejected.

`l66 options FILE` lists every option a file can set, with the comment above each as its explanation.

**Modules that come with LOGIC 66** are in its `modules` folder. A name that begins with `mondas/` is looked for there: `'USE' "mondas/readout.l66";`.

| Module | What it gives |
|---|---|
| `mondas/facts.l66` | What init knows by itself: the battery and the network |
| `mondas/machine.l66` | What a machine of its own needs: a name, a shell and everyday commands |
| `mondas/cybrpk.l66` | cybrpk in the system itself, so that it can be changed from the inside |
| `mondas/desktop.l66` | Mondas WC and all it stands on: devices, seats, graphics drivers, lettering, the bus that programs talk over |
| `mondas/network.l66` | A network with a cable, or a virtual machine's |
| `mondas/wireless.l66` | Networks without a cable. `link`, or Alt and then N, finds and joins them |
| `mondas/sound.l66` | Sound, by PipeWire |
| `mondas/bus.l66` | The bus that services and programs ask each other for things over, and an answer for those that ask systemd-logind |
| `mondas/bluetooth.l66` | Bluetooth, by BlueZ, as its own unit describes it |
| `mondas/power.l66` | Slower and cooler on the battery, faster on the mains, by a rule |
| `mondas/formats.l66` | Functions for settings files: `INI`, `NAMES_AND_VALUES`, and `JSON_TABLE`, `JSON_LIST`, `JSON_TEXT` and `JSON_TRUTH`. `JSON_FROM` reads JSON, and `JSON_WRITTEN` writes what that gives |
| `mondas/lists.l66` | Functions for lists and tables of any kind: `FOLDED`, `REVERSED`, `WITHOUT`, `ONCE_EACH`, `ALL_ARE`, `ONE_IS`, `BOTH` and `FOUND_OR` |
| `mondas/readout.l66` | A readout of the machine beside the mark of Mondas, printed by fastfetch |

### The description

Compiling and running the file prints its description, one unit or file on each line, with the file and line that asked for it. `PRINT` goes to the error output instead, so notes don't get mixed in.

**Descriptions are sealed.** cybrpk runs a description with no files, network, settings, keyboard or other programs. The same description therefore always means the same thing. Exact versions are kept beside it, in a lock: see `cybrpk/README.md`.

### Packages

A **package** is a unit that is built from its source, when nixpkgs hasn't got it, or not the way it is wanted:

```
'PACKAGE' EXAMPLE;
  'VERSION'  "1.0";
  'SOURCE'   "https://example.org/example-1.0.tar.xz"
             'CHECKSUM' "sha256:...";
  'NEEDS'    ZLIB, "pkg-config-wrapper";
  'BUILD'    "./configure --prefix=$OUT", "make -j$CORES", "make install";
'END'

'SYSTEM' MONDAS;
  'CONTAINS' EXAMPLE;
'END'
```

From then on `EXAMPLE` is that unit, wherever a unit can be named, even if nixpkgs has one called the same. A package can be outside everything else, or anywhere that `'CONTAINS'` can be. One that nothing asks for isn't built.

| Clause | What it says |
|---|---|
| `'VERSION'` text | Its version, which begins with a digit |
| `'SOURCE'` text | Where the source is: an address, or a file or folder on this computer, found from the system's file. The first is what is built. Any others are there as well |
| `'CHECKSUM'` text | What a download has to be, right after its `'SOURCE'` or `'PATCH'`. It is a SHA-256, in any of the usual ways of writing one |
| `'PATCH'` text | A change to make to the source before anything else, as `diff -u` and `git diff` write them. It is found as a source is |
| `'NEEDS'` unit, ... | Units that it is built with, or that it uses when it runs. Other packages can be among them |
| `'LIKE'` unit, ... | Whatever nixpkgs' own unit of that name needs, this needs too |
| `'BUILD'` text, ... | The steps, one after another, in one shell. Without any, the usual ones for its sort of source are taken |
| `'WITH'` `"NAME=value"`, ... | Adds to the surroundings that it is built in |
| `'ENABLE'` flag, ... and `'DISABLE'` flag, ... | Switches parts of a program that nixpkgs has. Only for a package made `'FROM'` one of those |

- **Every download needs a checksum**, or it is rejected. `cybrpk` then says what the checksum of the download is.
- **Only `'VERSION'` and `'SOURCE'` have to be there.** A program in LOGIC 66 needs nothing more: `'SOURCE' "hello.l66"`.
- **Rust and Go** are `'NEEDS' RUST` and `'NEEDS' GO`. The libraries such a program is made of are fetched for it, and need nothing written about them.

**One package can be made from another**, saying only what is different:

```
'PACKAGE' EXAMPLE_FAST 'FROM' EXAMPLE;
  'PATCH'  "faster.patch";
  'WITH'   "CFLAGS=-O3";
'END'
```

A `'VERSION'`, a `'SOURCE'` or a `'BUILD'` takes the place of the other's. A `'PATCH'`, `'NEEDS'`, `'LIKE'` or `'WITH'` is added to them. If only the version changes, but the other's source names its own version, that is refused, as it would build the old one.

**A program that nixpkgs has** can be the other one. Its name is enough:

```
'PACKAGE' FOOT 'FROM' FOOT;
  'PATCH' "larger.patch";
'END'
```

`cybrpk` finds nixpkgs' own recipe for it, and takes from that where the source is, its checksum, what it is built with, its patches and its steps. With the same name, it takes the place of nixpkgs' own wherever that is asked for. Not every recipe can be followed: `cybrpk/README.md` says which can, and any clause given here is used in place of the recipe's.

**Flags.** Many of those programs can be built with a part or without it, and the recipe says which it chooses. A flag is the other choice:

```
'PACKAGE' MPV_UNWRAPPED 'FROM' MPV_UNWRAPPED;
  'ENABLE'  JACKAUDIO;
  'DISABLE' X11, CACA;
'END'

'SYSTEM' MONDAS;
  'DISABLE' X11;
  'CONTAINS' MPV_UNWRAPPED;
'END'
```

Inside a `'SYSTEM'` or a `'MODULE'` they are for every program that the system asks for, and one that a package says itself goes first. `cybrpk flags NAME` lists what a program has. Recipes write `withX11`, `enableX11` and `x11Support` for the same thing, and here all of them are `X11`. The recipe's own name for it will do too. A package can't ask for a flag that its program hasn't got, but a system can, as that is for whichever programs have it.

`cybrpk/README.md` says what a package finds around it while it is built.

## 7. Reports

A mistake found by the compiler:

```
 REJECTED
 --------            network.l66

    Line.      14
    Found.     'ANSWER' WIFI 'AND' ADDRESS 'OR' CABLE;
    Analysis.
               'AND' and 'OR' need brackets when they are mixed
```

A refusal that nothing handled:

```
 REFUSED
 -------             fetch.l66

    Line.      31
    Reason.    Checksum. False
```

## 8. The tool

| Command | What it does |
|---|---|
| `l66 check FILE` | Finds mistakes without building anything |
| `l66 build FILE [AS]` | Makes a program, called `AS` if that is given. For one that uses C, words after that like `-Wl,-rpath,/folder` are for the linker |
| `l66 run FILE ...` | Builds it and runs it, handing it any words that follow |
| `l66 ask [FILE]` | Takes LOGIC 66 a line at a time, and shows what each comes to. With a file, everything in that is there to use: see `apps/README.md` |
| `l66 options FILE` | Lists what can be set in the modules it uses |
| `l66 show FILE` | Shows the assembly it becomes, and any C |
| `l66 tidy FILE` | Puts in the capitals and quotes, and changes nothing else |

The compiler writes x86-64 assembly for Linux, which `as` and `ld` turn into a program. Unless something in them is `'EXTERNAL'`, the programs use no C library.

Building the tool needs a C compiler and `make`. `make` builds it and cybrpk, and `make test` runs every test.

## 9. Stages

| Stage | Result | State |
|---|---|---|
| 1 | A compiler written in C: sections 1 to 3, 5, 7 and 8 | Done |
| 2 | Facts, rules and events: section 4 | Done |
| 3 | Packages and systems: section 6, with cybrpk written in LOGIC 66 | Done: see `cybrpk/README.md` |
| 4 | The compiler rewritten in LOGIC 66, compiled by stage 1: `compiler/` | Done |
| 5 | That compiler compiles itself twice, and the two results match byte for byte | Done: `tests/stages.sh` checks it |

`l66` is the compiler in LOGIC 66. `make` uses the one in C, `stage1/l66.c`, once, to make the first copy of it, so that LOGIC 66 can always be started from nothing but a C compiler. Both make the very same program from the same words. The one in C stays as it is, so it doesn't know what came later, such as `'PACKAGE'`, a value inside text or `'ANY'`.

## 10. Left out on purpose

Classes, inheritance, macros, operator overloading, threads, null, exceptions with types, and more than one way to write the same thing. Fractions are left out of the first version.
