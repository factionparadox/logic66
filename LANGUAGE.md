# LOGIC 66: the language

Draft 2. The first part of stage 1 is built. Section 9 says exactly what works and what doesn't yet.

LOGIC 66 does three jobs with one set of words:

1. **Describes** a system: its packages, services and settings.
2. **Decides**, while the machine is running, by keeping rules true.
3. **Does** things: ordinary programs, such as cybrpk, init, Mondas WC and the compiler itself.

It borrows its look from CORAL 66 (quoted capitals) and its attitude from Forth (a small core, everything else defined from it). It is compatible with neither.

## 1. How it looks

```
-- A comment runs from two dashes to the end of the line.

'FACT'  WIFI, ADDRESS : 'TRUTH';

'RULE'  NETWORK := WIFI 'AND' ADDRESS;

'PROCEDURE' REPORT;
'BEGIN'
  'IF' NETWORK 'THEN' PRINT("Network. True")
               'ELSE' PRINT("Network. False");
'END'
```

- **Keywords** are capitals in single quotes: `'IF'`, `'RULE'`.
- **You don't have to type it that way.** `if`, `If` and `'IF'` all mean `'IF'`, and `screen_rate` means `SCREEN_RATE`. `l66 tidy` puts the capitals and quotes in for you. The compiler accepts both forms.
- **Keywords are reserved,** so `RULE` or `TEXT` can't be used as a name.
- **Names** are capitals, digits and underscores, starting with a letter: `SCREEN_RATE`. One name means one thing: a name can't be reused while the first is still in sight.
- **Text** goes in double quotes: `"foot"`. A backslash escapes: `\"`, `\\`, `\n`.
- **Numbers** are plain: `66`. Underscores may split long ones: `1_000_000`.
- **Assignment** is `:=`. **Comparison** is `=`, `<>`, `<`, `>`, `<=`, `>=`.
- **Every statement ends with a semicolon,** except that one isn't needed after `'END'`, and there must be none before `'ELSE'`. Line breaks and spaces mean nothing.
- Files end in `.l66` and are UTF-8.

## 2. Kinds of value

| Kind | What it holds |
|---|---|
| `'TRUTH'` | `'TRUE'` or `'FALSE'`, and nothing else |
| `'NUMBER'` | A whole number, 64 bits, signed |
| `'TEXT'` | UTF-8 text |
| `'BYTES'` | Raw data |
| `'LIST' 'OF'` kind | Any number of one kind, counted from 1 |
| `'RECORD'` | Named fields, each with its own kind |

```
'RECORD' UNIT;
  NAME    : 'TEXT';
  VERSION : 'TEXT';
  NEEDS   : 'LIST' 'OF' 'TEXT';
'END'
```

Rules that apply to all of them:

- **No empty value.** There is no null. Something that might be missing refuses (section 5).
- **No silent conversion.** A number is never treated as a truth, or a text as a number.
- **No silent overflow.** A sum too big for 64 bits refuses. It does not wrap round.
- **Copies behave like copies.** Changing one never changes another. The compiler shares memory underneath and frees it as soon as the last user is done, so there is no garbage collector waking the processor.

## 3. Logic

`'NOT'`, `'AND'` and `'OR'`, on truths only. `'AND'` and `'OR'` stop as soon as the answer is known.

**Mixing `'AND'` with `'OR'` needs brackets.** The compiler rejects the first of these and accepts the second:

```
A 'AND' B 'OR' C          -- rejected: it could mean two things
(A 'AND' B) 'OR' C        -- accepted
```

A choice between two values:

```
RATE := 'IF' ON_BATTERY 'THEN' 60 'ELSE' 120;
```

## 4. Facts, rules and events

This is the part most languages don't have.

A **fact** comes from outside: hardware, the network, the user. Only the program that owns it can change it.

A **rule** is worked out from facts and other rules. Nobody can set it directly.

```
'FACT'  ON_BATTERY, SCREEN, INPUT, FAULT : 'TRUTH';

'RULE'  DESKTOP     := SCREEN 'AND' INPUT 'AND' 'NOT' FAULT;
'RULE'  SCREEN_RATE := 'IF' ON_BATTERY 'THEN' 60 'ELSE' 120;
```

An **event** acts once, at the moment something becomes true:

```
'WHEN' DESKTOP            'DO' START(MONDAS_WC);
'WHEN' 'CHANGED' SCREEN_RATE 'DO' SET_RATE(SCREEN_RATE);
```

How it behaves:

- When a fact changes, only the rules that depend on it are worked out again. Otherwise the program sleeps. There is no polling.
- All rules settle before any event runs, so an event never sees a half-changed system.
- Rules may not depend on themselves, directly or in a circle. The compiler finds the circle and prints it.
- Every rule can explain itself:

```
> why DESKTOP

    Desktop.   False
    Screen.    True
    Input.     False
    Analysis.
               Input is False
```

## 5. Programs

A file that can be run has one `'PROGRAM'`, which is where it starts:

```
'PROGRAM' HELLO;
'BEGIN'
  PRINT("Hello, world.");
'END'
```

Procedures do something. Functions give an answer. They can be written in any order:

```
'PROCEDURE' INSTALL(WANTED : 'TEXT');
'BEGIN'
  'LET' U := FIND(WANTED);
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
- `'WHILE' ... 'DO'`, `'FOR' 'EACH' ... 'IN' ... 'DO'` and `'FOR' I := 1 'TO' 10 'DO'` are the loops.
- `'BEGIN' ... 'END'` groups several statements into one.
- Sums use `+`, `-`, `*`, `/` and `'MOD'` (the remainder). Division drops the fraction, so `-7 / 2` is `-3`. Dividing by zero refuses.
- `+` also joins two texts.
- `PRINT(text)` prints a line. `TEXT_OF(value)` turns a number or a truth into text.
- Every path through a function must reach an `'ANSWER'`, and an answer can't be ignored. The compiler checks both.
- `'USE' "text.l66";` brings in another file.

**Refusing.** `'REFUSE'` is how anything fails. It stops the procedure, and the one that called it, and so on upwards, until something handles it:

```
'ATTEMPT' FETCH(U)
'REFUSED' REASON 'DO' PRINT("Source. " + REASON);
```

If nothing handles it, the program ends, prints the reason and the line, and reports failure. Nothing fails silently.

**Calling C.** Existing libraries, wlroots included, are declared and then used like any procedure:

```
'EXTERNAL' "c" 'FUNCTION' GETPID : 'NUMBER' 'AS' "getpid";
```

Outside code can break LOGIC 66's promises, so these declarations are kept together in files of their own.

## 6. Packages and systems

A **package** is a recipe:

```
'PACKAGE' EXAMPLE;
  'VERSION'  "1.0";
  'SOURCE'   "https://example.org/example-1.0.tar.xz"
             'CHECKSUM' "sha256:...";
  'NEEDS'    WAYLAND, PIXMAN;
  'BUILD'    "meson setup out --prefix=$OUT", "ninja -C out install";
'END'
```

An **assimilated** package is taken from nixpkgs as it stands:

```
'ASSIMILATE' FIREFOX, FOOT 'FROM' NIXPKGS;
```

A **system** is the whole machine:

```
'SYSTEM' MONDAS;
  'CONTAINS' FOOT, FIREFOX, MONDAS_WC;

  'SERVICE' WIRELESS;
    'RUN'  "iwd";
    'WHILE' WIFI_WANTED;
  'END'

  'RULE' SCREEN_RATE := 'IF' ON_BATTERY 'THEN' 60 'ELSE' 120;
'END'
```

A service runs for as long as its `'WHILE'` is true. If it stops by itself, init starts it again; if it keeps stopping, init leaves it stopped and reports a fault.

**Descriptions are sealed.** While a package or system is being worked out, it can't read the clock, the network, or any file it hasn't named. The same description therefore always means the same thing. Every download needs a checksum, or it is rejected.

## 7. Errors

The compiler reports like the rest of Mondas:

```
 REJECTED
 --------            network.l66

    Line.      14
    Found.     WIFI 'AND' ADDRESS 'OR' CABLE
    Analysis.
               'AND' and 'OR' need brackets when they are mixed
```

## 8. The tool

One program, `l66`:

| Command | What it does |
|---|---|
| `l66 check FILE` | Finds mistakes without building anything |
| `l66 build FILE` | Makes a program |
| `l66 run FILE` | Builds it and runs it |
| `l66 tidy FILE` | Puts in the capitals and quotes, and changes nothing else |

Output is x86-64 assembly for Linux, turned into a program by the usual `as` and `ld` at first. The programs use no C library.

To build the tool itself you need a C compiler and `make`. Run `make`, then `make test`.

## 9. How it gets built

| Stage | Result |
|---|---|
| 1 | A small compiler written in C: sections 1 to 3, 5, 7 and 8 |
| 2 | Facts, rules and events (section 4) |
| 3 | Packages and systems (section 6), and cybrpk written in LOGIC 66 |
| 4 | The compiler rewritten in LOGIC 66, compiled by stage 1 |
| 5 | That compiler compiles itself twice. The two results must match, byte for byte |

**Where stage 1 has got to**

| Works now | Still to come in stage 1 |
|---|---|
| Truths, numbers and text | Bytes, lists and records |
| `'AND'`, `'OR'`, `'NOT'`, choices, sums | `'FOR' 'EACH'` |
| Procedures, functions, loops | `'USE'` |
| `'REFUSE'` and `'ATTEMPT'` | `'EXTERNAL'`, for calling C |
| `check`, `build`, `run`, `tidy` | Handing memory back early: for now, joined text is kept until the program ends |

The C compiler is then frozen and kept, so that LOGIC 66 can always be started from nothing.

## 10. Left out on purpose

Classes, inheritance, macros, operator overloading, threads, null, exceptions with types, and more than one way to write the same thing. Fractions (decimal numbers) are left out of the first version and can be added if Mondas WC needs them.

## 11. Still to decide

1. **Counting from 1 or 0.** This draft says 1, as people count.
2. **Capitals only for names.** This draft says yes. Package names from nixpkgs are lower case and contain dashes, so they would be written `"gnome-themes"` in quotes where a capital name doesn't fit.
3. **Licence for this repository.** None is set yet.
