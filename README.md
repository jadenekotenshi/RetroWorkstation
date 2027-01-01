# RetroWorkstation

A desktop frontend for [lemu](https://github.com/tenox7/lemu), the QEMU fork for
vintage computers. It can also run VMs in [IRIS](https://github.com/techomancer/iris)
(SGI), [es40](https://github.com/ES40-Emu/es40) (Alpha) and
[Previous](https://sourceforge.net/projects/previous/) (NeXT). Pick a workstation and its operating system, and
RetroWorkstation sets up the machine, disks, firmware and network for it.

![Choosing a system](docs/new-vm.png)

- **182 templates**, nearly all made from lemu's own recipes: NeXT, Sun, SGI, HP, IBM, DEC, Apple,
  Be, Acorn, Amiga, Atari, MIPS, Siemens Nixdorf and PC systems.
- **No architecture is special.** Machines, CPUs, cards and their options are read
  from the lemu you have, so options such as `hpux-idle` on an HP B160L show up
  by themselves.
- **Nothing gets lost.** A VM is lemu's own list of options. The pages for storage,
  network and so on edit that list, and "All options" shows all of it.
- **Imports run scripts.** A shell script that starts lemu becomes a VM, with its
  disks left where they are.
- **VMs travel.** Export makes one file of a VM, with its disks and even its emulator if you
  like, and Import brings it back on this computer or another.
- **The guest's screen is in the app**, in the main window or one of its own, for VMs in lemu.
- **VMs outlive the window.** They keep running when RetroWorkstation is closed,
  and it finds them again when it opens.

![Options of one machine](docs/machine-options.png)

RetroWorkstation comes with no ROMs, disks or operating systems. Its layout is
inspired by [AQEMU](https://github.com/tobimensch/aqemu); it shares no code with it.

## Status

Early: version 0.8. Developed on macOS. On Linux it was tried on Debian 13 and forky, both
64-bit ARM: it builds, and on Debian 13 the screen, drive buttons, screenshots, keys and network
light work with lemu's guests, and an installed Solaris 8 runs on an Ultra 2. On Windows 11 it was
tried on one PC, with lemu built there: Solaris 8 starts on an Ultra 2 there too, but taking the
mouse and keyboard was not tried.

- The built-in screen is for lemu only. IRIS, es40 and Previous open their own window.
- Taking the mouse needs X11 on Linux; Wayland does not let programs move the pointer.
- In IRIS, IRIX 6.5 on an Indy was tried, and in Previous, NeXTSTEP 3.3. In es40,
  NetBSD 10.0 and OpenBSD 7.8 were installed on an ES40 and start from its disk, as text
  consoles. OpenBSD has no network there unless es40 is patched: its DEC 21143
  ignores transmit automatic polling. The other machines only had a start and stop with
  empty disks, and es40's DEC 3000 and 7000 not even that.
- CDs and floppies changed while a VM runs go back at its next start.
- Two lemu recipes have no template: the AIX PS/2 cluster (two VMs that run
  together) and OS/2 Beta 1 for PowerPC (needs a helper script).

## Download

For a Mac with Apple silicon and macOS 27 or newer, there is a disk image under
[Releases](https://github.com/jadenekotenshi/RetroWorkstation/releases). Drag the app to
Applications. It is not notarized by Apple, so the Mac blocks it the first time: allow it
under System Settings > Privacy & Security > Open Anyway. The emulators are not in it.

For Debian 13 or newer on 64-bit ARM, there is a `.deb` in the same place. Install it with
`sudo apt install ./retroworkstation_*.deb`. For other processors, make the package yourself as
below. The emulators are not in it either.

For Windows 11 on an Intel or AMD PC, there is a `.zip` in the same place. Unpack it anywhere and
start `RetroWorkstation.exe` in it. The program is not signed, so Windows may warn the first
time. The emulators are not in it either.

## Build

Needs CMake 3.21, a C++20 compiler, Qt 6.4 or newer and zstd. On macOS:

    brew install cmake ninja qtbase zstd
    cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix)"
    cmake --build build
    open build/RetroWorkstation.app

That one needs Homebrew's Qt to stay installed. For an app that needs nothing else, and a
disk image of it to copy to other Macs:

    tools/mac_app.sh

The disk image is in `build-app`. It runs on the kind of Mac it was made on (Apple silicon or
Intel), with the macOS that the script names at its end or newer. The licences and sources of
the libraries inside are listed in the app, under `Contents/Resources/licenses`.

On Debian 13 or newer:

    sudo apt install --no-install-recommends build-essential cmake qt6-base-dev libzstd-dev
    tools/deb.sh
    sudo apt install ./build-deb/retroworkstation_*.deb

This adds RetroWorkstation to the menu, and `retroworkstation` as a command. The package fits
the Debian it was made on and newer ones. Without a package, use the two `cmake` lines
for macOS, without `-G Ninja` and the Homebrew path, and start `build/retroworkstation`.

On Windows, in the UCRT64 shell of [MSYS2](https://www.msys2.org):

    pacman -S --needed mingw-w64-ucrt-x86_64-{gcc,cmake,ninja,qt6-base,zstd}
    tools/windows.sh

This makes the folder `build-win/RetroWorkstation`, which runs without MSYS2, and a `.zip` of it. A folder named
`lemu` beside it is found without any settings.

Then open Settings and add the folder of your lemu: its source or build folder, or
an unpacked kit, or the folder those are in. With several lemus, a VM uses the first one
that has its machine: the Sun Ultra 2 is in few yet. Plain QEMU works too, for the machines it has. Add the folders of
IRIS, es40 and Previous there too: their source folders once built, or where the
programs are. Applications and PATH are searched as well.

## Use

1. **New** lists the systems. Grey ones need an emulator you don't have.
2. Give it a name, and an installation CD if you have one.
3. Look at its network cards: add or remove some, and choose what each is connected to.
   Connections your lemu does not have are grey, such as bridging on Windows.
4. Choose its files: a new disk, or ones you have. "Add new disk" and "Add existing disk"
   attach more than the system's settings have. New SCSI disks come in the
   usual sizes from 1 to 300 GB, or any size you type. "Find them in a folder" fills in
   everything at once from an unpacked lemu kit. ROMs and NVRAM are copied into the
   VM's folder. Existing disks are used where they are, unless you ask for a copy.

A PC can have SCSI besides its IDE channels. "Add SCSI controller", beside the disks in New and
under Edit > Storage, lists the cards your lemu has, such as the Adaptec AHA-1540B and Symbios
53C810, and says which ones the PC can start from. "New drives go on" then chooses between IDE and
the card for each drive you add. "Selected drive is on" under Edit > Storage moves a drive to another
card, or between a card and IDE. The guest needs a driver for the card.

To choose where a disk or CD drive is, select it under Edit > Storage and pick its SCSI ID or IDE
position. Positions in use say by what, and choosing one swaps the two drives. Drives the machine
places in another way, such as virtio disks, have no such choice.

"Choose sockets, cores and threads", beside the number of CPUs under Edit > General, says how they
are arranged. Otherwise lemu puts a PC's CPUs in one socket, as cores, and its BIOS then lists only
one to systems from before multi-core CPUs. Give each CPU its own socket for those.

PC guests can use this computer's own CPU instead of an emulated one, if that is an Intel or AMD
CPU and your lemu has KVM, WHPX or HVF: Edit > General > Run the CPU. It is off unless you
choose it, because it is not always faster. On a Ryzen 9800X3D with WHPX, calculations ran 4 to 25
times as fast, but each use of a device took some 12 microseconds, over 80 times as long as emulated.
NeXTSTEP 3.3 reached its login window in 52 seconds, against 35 emulated. For WHPX, turn on
"Windows Hypervisor Platform" in Windows' optional features. Where the choice is not possible,
the VM is emulated.

Each VM is a folder in `~/RetroWorkstation` with `vm.json`, its files and `lemu.log`.
Drag the VMs in the list to put them in the order you like.

A running guest has a **Screen** tab. Click in it to use the guest's keyboard and mouse.
Press and release Control and Option together (Ctrl and Alt elsewhere) to get them back.
While the guest has them, all shortcuts go to it, Command-Q too. "Console" switches to
lemu's text consoles, such as serial ports.

The row above the tabs is for the running guest, also when it has a window of its own:

- **Pause**, **Reset** and **Turn off**, as in the Machine menu.
- **CD** and **Floppy**, one button for each drive, show what is in it and have
  Insert and Eject. With several CD drives, each says where it is: `SCSI 5` is SCSI ID 5,
  `IDE 1:0` the first drive on the second channel. lemu adds some drives by itself.
- **Screenshot** saves a PNG in `Pictures/RetroWorkstation`, or copies the picture to the clipboard.
- **Send keys** presses combinations your keyboard lacks or your computer keeps for itself:
  Stop-A on a Sun, Ctrl-Alt-Del on a PC, the power key of a NeXT. "Other keys" takes any,
  such as `ctrl+alt+f2`.
- **Network** has an arrow down for packets the guest receives and one up for those it
  sends. Point at it for the amounts. lemu only, and not on Windows.

**View settings** takes the place of Edit while a VM runs. It shows the same pages without
letting you change them, with the command the VM was started with and the discs in its drives
now. The guest can be used meanwhile.

"Show lemu's guests" in Settings chooses where they appear, and Edit > General does so for one VM:

- **Inside the main window**, on the Screen tab.
- **In a separate RetroWorkstation window**, one for each guest, with the same buttons and
  Pause, Reset and Turn off. "Separate window" on the Screen tab and "Back to main
  window" move a running guest between the two. So does closing its window: the guest runs on.
  "Fit to 1920 x 1200", with the guest's size of the moment, makes the window as large as the
  guest's screen: for the many PCs that start as text and then change. It is on the Screen tab too.
- **In lemu's own window**, without these buttons. This one cannot change while the guest runs.

PC cards that draw the pointer themselves
(ATI, Radeon, Quadro, VMware, virtio) use lemu's window unless you choose otherwise, as
their pointer cannot be shown inside. If you quit while a guest is on the Screen tab, it
keeps running, and its screen is back when you open RetroWorkstation again.

**File > Import run scripts** makes VMs from scripts that start lemu or QEMU. It runs
each script with a stand-in for lemu that only writes down its options, so import
only scripts you trust. "Run it with" passes settings or arguments, such as
`NET=user -cd`.

### Export and import

**Machine > Export** makes a `.rwvm.tar.zst` file of a VM that is turned off: its settings and NVRAM and, as
you choose, its disks, the discs in its drives, its ROMs and its emulator. Disks from
other folders come along too, and one that builds on another image becomes one whole disk. The
emulator comes with its libraries and firmware, so the VM keeps the very version it works
with, but it then only runs on the same kind of computer. On Linux, that also means a
distribution as new as the one it came from, or newer. The import can still leave it out.

**File > Import a VM** makes a new VM from such a file. For each disk, take the one in the
file, make a blank one with the same name and size, or use another file. ROMs that were left
out can be added there or later. The emulator in the file is only used if you tick it: it is
a program, so do that only if you trust who made it.

The file is a plain tar archive compressed with zstd. Its folder, unpacked into
`~/RetroWorkstation`, is a VM too.

"Turn off" pulls the plug. Shut old Unix systems down from inside first.

## IRIS, es40 and Previous

lemu's SGI and Alpha machines are less complete than those of IRIS and es40, so a
new SGI Indy, ES40 or Jensen starts out with those where they are installed. NeXT
machines start with lemu. The wizard and Edit > Emulator change it at any time.

All of them use the same VM: its disks, CDs, memory, network and ROMs. At each start
RetroWorkstation writes the emulator's own config file (`iris.toml`, `es40.cfg` or
`previous/.previous/previous.cfg`) into the VM's folder. Settings only that emulator
has are under Edit > Emulator, where you can also add any other from its config file.

| | IRIS | es40 | Previous |
|---|---|---|---|
| Machines | Indy, Indigo2, O2, Octane, Fuel, Tezro, Origin, Onyx | ES40, Jensen, DEC 3000 and 7000 | all NeXT computers |
| ROMs | built in | needs yours | built in |
| Disk images | raw, CHD | raw, qcow2 | raw |
| Change discs | in its window, Ctrl+F12 | from RetroWorkstation | in its window, F12 |
| Screenshot, network light | no | no | no |
| Send keys | no | yes | no |
| Pause, power button | no | no | no |
| Port forwarding | yes | no | telnet only, port 42323 |
| Turn off | at once | at once | asks in its window |

- Disks in a format the emulator cannot read are copied to a raw image, after asking.
  The original stays, and the two are separate from then on.
- NVRAM and flash are kept apart for each emulator. The first start in IRIS stops at
  the PROM menu: choose Start System.
- A VM with lemu's `-snapshot` option only starts in lemu.
- es40's S3 Trio64 needs a real S3 BIOS, `86c764x1.bin`. Without one, an ES40 gets a
  plain VGA card with the free BIOS from your lemu folder.

## Templates

`templates/engines.json` is written by hand. It has the machines lemu lacks, and systems
lemu runs but has no recipe for, such as NeXTSTEP and OPENSTEP on PC, SPARC and PA-RISC.
`templates/lemu.json` is generated. To update it from a newer lemu:

    tools/gen_templates.py /path/to/lemu --unixzoo /path/to/unixzoo

This runs each `machines/*/*/run.sh` with a stand-in for lemu that writes down its
options, so only use it on a lemu you trust. The second folder is a clone of
[unixzoo](https://github.com/tenox7/unixzoo), used to name the matching card.

## Tests

    RW_TEST_LEMU=/path/to/lemu/build ctest --test-dir build --output-on-failure

`test_lemu` starts real VMs and skips itself without `RW_TEST_LEMU` (folders,
separated by `:`). It also starts every template it has a lemu for, with empty
stand-in files, and lists the ones lemu refuses. Those with a ROM or disk format
that lemu checks are always refused there. `RW_TEST_AHA_ROM` names an AHA-1540B BIOS, to
start a test disk from that card too.

`test_engine` does the same for IRIS, es40 and Previous. `RW_TEST_ENGINES` has their
folders, and `RW_TEST_ROMS` a folder with the ROMs es40 needs.

## License

GPL version 2 or later, see [COPYING](COPYING). The templates and their notes come
from lemu, and the key table from keycodemapdb.
