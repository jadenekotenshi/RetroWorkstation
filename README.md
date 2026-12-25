# RetroWorkstation

A desktop frontend for [lemu](https://github.com/tenox7/lemu), the QEMU fork for
vintage computers. Pick a workstation and its operating system, and
RetroWorkstation sets up the machine, disks, firmware and network for it.

![Choosing a system](docs/new-vm.png)

- **150 templates** made from lemu's own recipes: NeXT, Sun, SGI, HP, IBM, DEC, Apple,
  Be, Acorn, Amiga, Atari, MIPS, Siemens Nixdorf and PC systems.
- **No architecture is special.** Machines, CPUs, cards and their options are read
  from the lemu you have, so options such as `hpux-idle` on an HP B160L show up
  by themselves.
- **Nothing gets lost.** A VM is lemu's own list of options. The pages for storage,
  network and so on edit that list, and "All options" shows all of it.
- **VMs outlive the window.** They keep running when RetroWorkstation is closed,
  and it finds them again when it opens.

![Options of one machine](docs/machine-options.png)

RetroWorkstation comes with no ROMs, disks or operating systems. Its layout is
inspired by [AQEMU](https://github.com/tobimensch/aqemu); it shares no code with it.

## Status

Early: version 0.1. Developed on macOS. Linux should build, and Windows has code
for it, but neither has been tried.

- The guest opens in lemu's own window. There is no built-in screen yet.
- Consoles are a tab in lemu's window, not in RetroWorkstation.
- CDs and floppies changed while a VM runs go back at its next start.
- VM folders from elsewhere cannot be imported; a new VM can use their files.
- Two lemu recipes have no template: the AIX PS/2 cluster (two VMs that run
  together) and OS/2 Beta 1 for PowerPC (needs a helper script).

## Build

Needs CMake 3.21, a C++20 compiler and Qt 6.4 or newer. On macOS:

    brew install cmake ninja qtbase
    cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$(brew --prefix)"
    cmake --build build
    open build/RetroWorkstation.app

Then open Settings and add the folder of your lemu: its source or build folder, or
an unpacked kit. Plain QEMU works too, for the machines it has.

## Use

1. **New** lists the systems. Grey ones need a lemu for an architecture you don't have.
2. Give it a name, and an installation CD if you have one.
3. Choose its files: a new disk, or ones you have. "Find them in a folder" fills in
   everything at once from an unpacked lemu kit. ROMs and NVRAM are copied into the
   VM's folder. Existing disks are used where they are, unless you ask for a copy.

Each VM is a folder in `~/RetroWorkstation` with `vm.json`, its files and `lemu.log`.

"Turn off" pulls the plug. Shut old Unix systems down from inside first.

## Templates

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
that lemu checks are always refused there.

## License

GPL version 2 or later, see [COPYING](COPYING). The templates and their notes come
from lemu.
