# The kernel

Linux, with what [parts.l66](parts.l66) says in it. Nothing of Linux itself is changed. What is written here is which of its ten thousand options Mondas has, why, and what sees to it that it really has them.

```
make kernel-needs && make kernel
```

That fetches Linux from kernel.org, proves that it is what kernel.org says, and makes it, in from ten minutes to an hour or two. It only has to be done once, and again when `parts.l66` changes. It needs about 8 GB in `kernel/work`, which can be removed afterwards. Then, in the system's file:

```
'USE' "mondas/kernel.l66";

  KERNEL.ENABLE := 'TRUE';
```

After `cybrpk switch`, `cybrpk vm`, `image` and `iso` start with it. It is a unit like any other, so each system keeps its own, and going back to an earlier one goes back to its kernel. This computer goes on starting with the kernel it has.

## What is in it

`kernel/kernel describe` lists it. Each group in `parts.l66` is in one of three places:

| Place | What it means |
|---|---|
| `INSIDE` | Always there: what starts the machine, keeps programs apart, and saves power |
| `APART` | A file on the disk, which is brought in when the hardware is found |
| `ABSENT` | Linux suggests it, and Mondas has no use for it |

- **It looks after the battery by itself.** The clock stops when nothing is running, work that isn't urgent waits until the processor is awake anyway, and silent sound cards, idle USB and idle slots are turned down.
- **It is hardened.** Memory is cleared before it is given out, copies are checked for their size, devices can only reach the memory they were given, and Landlock and seccomp are there for `enclose`.
- **It needs little to start.** Disks, their file systems, keyboards and the first picture are inside it.

## Nothing is dropped quietly

Linux settles its options by rules of its own: one that needs another which isn't there is left out, and nothing is said. So `kernel` looks for each that was asked for once Linux has settled them, and refuses if one isn't as it was asked to be:

```
HID_LOGITECH. APART was asked, in "What is plugged in", and it is ABSENT
```

`kernel/kernel options` does only that much, in under a minute, for trying a change.

## A newer Linux

Change `LINUX` and `CHECKSUM` at the top of `parts.l66`. The checksum is in `sha256sums.asc`, beside the source on kernel.org.
