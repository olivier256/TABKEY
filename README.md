# TABKEY

File name completion with the **TAB** key at the MS-DOS prompt, **on top of DOSKEY**.

```
C:\>DIR AUTO        <- TAB
C:\>DIR AUTOEXEC.BAT
```

TABKEY is a small resident program (under 3 KB, loadable into upper memory). DOSKEY keeps its history, macros and editing keys.

## Requirements

- MS-DOS 6.22 (tested with the French version)
- DOSKEY, loaded **before** TABKEY

TABKEY does not work at the DOSBox prompt, which does not use Microsoft's DOSKEY. Its on-screen messages are in French.

## Installation

1. Copy `TABKEY.COM` to `C:\DOS`.
2. Edit `CONFIG.SYS` and `AUTOEXEC.BAT` as shown below.
3. Reboot.

### CONFIG.SYS

```
DEVICE=C:\DOS\HIMEM.SYS
DEVICE=C:\DOS\EMM386.EXE RAM
DOS=HIGH,UMB
SHELL=C:\COMMAND.COM C:\ /E:1024 /P
```

You probably have some of these lines already: complete them rather than adding duplicates.

| Line | Purpose | Required? |
|---|---|---|
| `HIMEM.SYS`, `EMM386.EXE RAM`, `DOS=HIGH,UMB` | Open upper memory, where `LH` places DOSKEY and TABKEY | No: without them, both load into conventional memory |
| `SHELL=... /E:1024 /P` | Reserves 1024 bytes for environment variables, instead of 256 | No, but useful if DOS reports "Out of environment space" at startup |

Do not forget `/P` on the `SHELL` line: without it, `AUTOEXEC.BAT` is not run.

### AUTOEXEC.BAT

```
PATH C:\DOS
LH DOSKEY /INSERT
LH TABKEY
```

- Order matters: `TABKEY` comes **after** `DOSKEY`.
- `/INSERT` puts DOSKEY in insert mode. This is recommended: in overstrike mode, completing a name in the middle of a line overwrites what follows.
- If `PATH` is already set, it only needs to include `C:\DOS`.

## Usage

| Key | Effect |
|---|---|
| TAB | Completes the name, then offers the next one in alphabetical order |
| Shift+TAB | Goes back to the previous name |

- Paths are supported: `EDIT C:\DOS\HI` + TAB gives `EDIT C:\DOS\HIMEM.SYS`.
- After `CD`, `MD` and `RD` (or `CHDIR`, `MKDIR`, `RMDIR`), only directories are offered, even without a space: `CD\DO` + TAB.
- If there is nothing to complete, TABKEY beeps. With a single floppy drive, it does not complete names on the other letter (usually `B:`), because DOS would ask to swap disks.
- Inside programs (EDIT, for example), TAB keeps its usual role.

| Command | Effect |
|---|---|
| `TABKEY` | Installs TABKEY |
| `TABKEY /U` | Removes it from memory, unless a resident program loaded after it uses the same interrupts |
| `TABKEY /?` | Displays help |

After `DOSKEY /REINSTALL`, run `TABKEY` again so that it finds the new DOSKEY.

## Building

With Microsoft C 6.0 and MASM 6.0, in the source directory:

```
NMAKE
```

or `NMK`, which leaves more memory for the compiler. `CL`, `ML` and `LINK` must be in the `PATH`.

| File | Contents |
|---|---|
| `COMPLETE.C` | Finds the name to offer |
| `TABKEY.ASM` | Resident part: interrupts, stack, DOS calls |
| `INSTALL.ASM` | Installation and removal, not kept in memory |

## Testing

TABKEY hooks interrupts and stays in memory, so it comes with a test bench that runs under MS-DOS:

```
NMAKE
TABKEY /U
CD TEST
NMAKE /F TKTEST.MAK
TKTEST 6
```

`TKTEST [passes [seed]]` calls DOSKEY exactly as `COMMAND.COM` does, but with a simulated keyboard. The same seed replays the same keystrokes. DOSKEY must be loaded, TABKEY must not. The log goes to `TEST\TKTEST.LOG`.

Each pass, alternately in conventional and upper memory:

- installs and removes TABKEY repeatedly, including twice in a row and with another resident program on top, then checks that interrupt vectors, memory blocks and open files are back to their initial state;
- checks every feature, and random name completions against an independent calculation;
- presses Ctrl+C while a name is being typed;
- lets a monkey type anything, 200 lines at a time;
- checks that registers, the DTA, the resident code and its stack are intact, and that nothing was written to free memory, which is filled with a pattern beforehand.

`TKTEST` creates a `TK$TEST` directory and removes it at the end. It also clears the DOSKEY history and leaves DOSKEY in insert mode.

## How it works

DOSKEY reads the keyboard through INT 21h, functions `0Bh` (is a key ready?) and `08h` (read the key). TABKEY intercepts these two functions, only when `DS` holds DOSKEY's segment.

When the key is TAB, it looks up the current line in DOSKEY's memory, searches for the file, then hands DOSKEY the keystrokes that complete the name, as if they came from the keyboard.

The addresses of that line are not hard-coded: at installation, TABKEY reads them from DOSKEY's own code. If it does not recognize that code, it refuses to install.
