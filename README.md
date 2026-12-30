# sQLux (or QL Sux according to DaveP)

sQLux is a [Sinclair QL](https://en.wikipedia.org/wiki/Sinclair_QL) emulator. It runs on Linux (including Rapsberry Pi), Mac and MS Windows. It is based on uQlx but with SDL2 used as its OS layer.

sQLux adds several features over the uQlx base code. See the [Documentation](docs/sqlux.md) for more details.

sQLux is in active development, with new functionality added regularly. However, the latest releases and packages are suitable for normal use.


## MCP server

On Linux and macOS, an MCP client can launch sQLux through the Python 3 stdio
server. Build sQLux and configure a ROM as usual, then add a server entry like
this to your client:

```json
{
  "mcpServers": {
    "sqlux": {
      "command": "python3",
      "args": [
        "/path/to/sQLux/tools/sqlux-mcp.py",
        "--cwd", "/path/to/ql-data",
        "/path/to/sQLux/build/sqlux",
        "-f", "sqlux.ini"
      ]
    }
  }
}
```

Use the directory containing your emulator configuration, ROMs and devices
as `--cwd`. CMake installs the launcher as `sqlux-mcp`. The launcher starts a
new emulator for the session and closes it when the client disconnects. It
uses a private local connection to the emulator and requires only Python's
standard library. For headless Linux, set `SDL_VIDEODRIVER=dummy` and use the
regular SDL renderer with shaders disabled.

| Tool | Input and result |
| --- | --- |
| `restart` | Close sQLux and start it again, also when it has already ended. Optional `ini`: the configuration file to use from now on, relative to `--cwd`. Without it, the last command line is repeated. The executable cannot be changed: to compare two builds, add a server entry for each one. |
| `press_key` | Press and release an SDL key name, such as `F1`, `Return` or `A`. Use `modifiers` for any combination of `shift`, `ctrl` and `alt`. The default hold is 100 ms. |
| `type_text` | Type a `text` of up to 1,000 characters, with ENTER at the end if `enter` is true. Capitals and symbols are typed with SHIFT, with the keyboard layout of the English ROMs, and a newline is ENTER. If a character cannot be typed, nothing is. `hold_ms` and `gap_ms` (100 by default) are the time that each key is held and the time between keys. |
| `read_memory` | Read 1–65,536 bytes at a decimal or hex QL address, such as `"0x20000"`. Returns base64-encoded raw backing bytes. Reads bypass memory-mapped I/O handlers. |
| `read_screen_memory` | Return the active screen buffer as base64 with its address, byte length, dimensions, stride, display mode and blanking state. |
| `capture_screen` | Return the latest completed guest video frame as a native-resolution PNG. Screen data is available after the guest starts drawing frames. |
| `key_event` | Press or release one key by its QL key code (`include/qlkeys.h`), keeping the others held, to combine several keys or modifiers. |
| `mouse_move` | Move the emulated mouse (`--mouse QIMSI`, `QIMI`, `ICE` or `THOR`) by `dx`, `dy` (−1000 to 1000), like a host mouse. Fails if no mouse is mapped. |
| `mouse_buttons` | Hold the given `buttons` (`left`, `right`, `middle`) until the next call; an empty list releases all. The QIMI has no middle button. |
| `profile_start` | Start counting 68008 cycles per instruction address, or reset the counters. Optional `lib_lo`/`lib_hi` charge the cycles spent in that address range (a C library, for example) to its caller; with `lib_relative` they are offsets from the address that the program gives (see `profile_dump`). |
| `profile_dump` | Return the `top` (default 100) busiest addresses with their cycles, the elapsed cycles and the number of distinct addresses, then clear everything; with `clear` false it is kept, for example to wait for a mark, and `take_events` then removes only the marks and sections that were returned. While the profiler runs, byte writes by the guest to ROM addresses 4–11 (ignored by a real QL) talk to it: address 4 records a mark with the written value, address 5 closes a section (the counters are kept with the value and restart; its `section_top` busiest addresses are returned, 32 by default), and addresses 8–11 give the address where the program is loaded, high byte first (the counters restart if it is a new one). They come back in `marks`, `sections` and `base`. |
| `profile_stop` | Stop the profiler and free its counters. |
| `ay_log_start` | Start recording the writes to the AY registers (QSound or QLIONT), or empty the log. `SOUND` must not be 0; `SDL_AUDIODRIVER=dummy` is enough. |
| `ay_log_read` | Return the `writes` since the previous read, as `[cycles, register, value]`, and empty the log (65,536 fit; `lost` counts the rest). |
| `ay_log_stop` | Stop recording. |

### Scripts: `sqlux-run`

`tools/sqlux-run.py` (installed as `sqlux-run`) uses the same connection from a
script or a makefile. It starts its own emulator, without a window or sound,
does some steps in order and closes it, so a project needs no build of its own
with test hooks:

```bash
sqlux-run.py -f test.ini --prof profile.txt wait:12 key:f1 shot:menu.png mark:255:60
```

There are steps for keys, mouse, screen images and dumps, memory, and to wait for
a mark of the program or for a text in a file; options for the cycle profile
(`--prof`), the AY log (`--ay-log`) and a timed mouse script (`--mouse`); and
`--stdin` to control it from a shell script. See `sqlux-run.py --help`.

<a id="releases-anchor"></a>
# Releases

Automatic builds are run and releases are available for the following architectures/O.S.:

- Linux Ubuntu 22.04

  - `aarch64` [arm v8](https://en.wikipedia.org/wiki/AArch64)

  - `armv7  ` (armhf kernel)

- Linux Debian

  - Debian 11 Bullseye

    - `armv7  ` (armhf kernel)

  - Debian 10 Buster

    - `armv7  ` (armhf kernel)

        tested on RaspberryPI 400

- MacOS Intel

- Windows (built w/ MSYS2)
  - 64bit

Releases are uploaded on Github automatically whenever a new tag, merge or pull request is pushed:

- `tags` on `master` branch: Stable releases
  - The tag string is used as part of the releases description and artifacts names

- `master` branch: Development Releases
  - Every commit or pull into master branch generates a pre-release artifact
  - older Development Releases are overwritten each time a new non-tagged build is run

# Building

Some Basic TL;DR instructions will follow for some architecture/O.S.

For more build tips, see Github Actions commands in `.github/workflows/*.yml` definitions.

## Dependencies
### Debian/Ubuntu

```
apt install build-essential cmake git libsdl2-dev
```
### Fedora

```
dnf install cmake gcc gcc-c++ git SDL2-devel
```

## All Platforms

sQLux uses git submodules, so either clone with the `--recursive` argument.

```
git clone --recursive https://github.com/SinclairQL/sQLux/
```

or after cloning

```
git submodule init
git submodule update
```

## Building Linux

sQLux has switched to using cmake as its build system

1. Install dependencies as per above chapter

1. Build and test
    ```sh
    make
    # then test the binary
    ./build/sqlux --help
    ```

## Building MacOS

1. Install dependencies

   Dependencies are available with [Homebrew](https://brew.sh/)

    ```sh
    brew install cmake sdl2
    ```

2. Build and test

    ```sh
    make
    # then test the binary
    ./build/sqlux --help
    ```

## Building a universal macOS app

This builds `sQLux.app`, a single bundle that runs natively on both Apple
Silicon and Intel Macs (macOS 11 or later). cmake downloads SDL2 and builds
it as a universal static library, so the app has no Homebrew runtime
dependencies.

1. Install the build tools

    ```sh
    brew install cmake ninja
    ```

2. Build

    ```sh
    make macos
    # check that both architectures are present
    lipo -info build-macos/sQLux.app/Contents/MacOS/sQLux
    ```

3. Run it from the Finder, or with `open build-macos/sQLux.app`

When started from the app bundle without a `sqlux.ini` in the working
directory, sQLux uses `~/Library/Application Support/sQLux`. On first launch
that directory is populated with the default `sqlux.ini`, ROMs, microdrive
directories and shaders shipped in the bundle; files already there are never
overwritten. Edit `sqlux.ini` there to change the configuration. Passing
`-f`/`--config` keeps the usual behaviour.

The bundle is ad-hoc signed. To sign for distribution, add
`-DSQLUX_CODESIGN_IDENTITY="Developer ID Application: ..."` to the cmake
configure step, then notarize the app. Shader support can be added with
`-DSUPPORT_SHADERS=ON`.

## Building MinGW on Linux

Instructions based on debian/ubuntu distro, for other distros you will have to modify as appropriate

Download the SDL2 mingw SDK and adapt the following to your environment/version.
The SDL2 development libraries can be found [here](https://github.com/libsdl-org/SDL/releases):

```sh
    tar xvf SDL2-devel-2.32.8-mingw.tar.gz
    cd SDL2-2.32.8/
    sudo make cross
```

Now the mingw version of SDL2 is available and we can build sQLux for Win64

    make mingw64

## Building MinGW on Windows

Install MSYS2 from here https://www.msys2.org/

Run the mingw64 environment

Install the toolchain and SDL2

```sh
    pacman -Sy mingw-w64-x86_64-toolchain
    pacman -Sy mingw-w64-x86_64-cmake
    pacman -Sy mingw-w64-x86_64-SDL2
```

Create the build directory and compile

```sh
    make
    # then test the binary
    ./build/sqlux --help
```

This will generate `sqlux.exe`. Dependencies are statically linked, so `sqlux.exe` will run without the need for additional dlls.

## MinGW pthreads/win32 threads

The 64bit build using mingw requires the winpthread library for the high definition timer
support.

The 32bit build can be built using win32 threads for XP compatibility and therefore does
not include the high resolution timer support.

# uqlxrc

The emulator currently reads an existing uqlxrc file, so it will re-use any uQlx setup already existing.

NOTE: ROMIM has changed to now only accept 1 rom name

NOTE: RAMTOP is where in memory the top of the ram is, not the amount of ram.
As ram on QL starts at 128k in memory map then to created a 128k QL you
need to set RAMTOP = 256

sQLux supports additional parameters over those used for uqlxrc. See the [Documentation](docs/sqlux.md) for more details.

# Shader support
sQLux has support for GPU shaders, to emulate the effects seen when using a CRT display. See the [Shader documentation](docs/shaders.md) for more details on how to build and run sQLux with GPU shaders.

## Developers notes

### Automatic build and upload to Github Releases

1. update `CHANGELOG.md` using [Keep a Changelog](https://keepachangelog.com/en/1.0.0/) best practices

    Use `[Unreleased]`  during normal development phases
    - this will trigger a `latest` release build and upload

    When ready, modify the version to something meaninful.

    Any version different from `[vx.x.x]` or `[vx.x.x-some-text]` will result in:
    - possibly missing Release Body text
    - a `latest` release build and upload.

2. commit

    ```sh
    $ git commit -m "Releasing v1.0.7-rc1"
    [dev-newci-4 51379d4] Releasing v1.0.7-rc1
    2 files changed, 11 insertions(+), 4 deletions(-)
    ```

3. create tag

    Optional.

    If no tag is pushed, the workflow will overwrite/create a `latest` release.
    ```sh
    $ git tag v1.0.7-rc1
    ```


4. push commits && tags at the same time

    ```sh
    $ git push origin dev-branch --tags
    Enumerating objects: 11, done.
    Counting objects: 100% (11/11), done.
    Delta compression using up to 8 threads
    Compressing objects: 100% (5/5), done.
    Writing objects: 100% (6/6), 657 bytes | 657.00 KiB/s, done.
    Total 6 (delta 3), reused 0 (delta 0), pack-reused 0
    remote: Resolving deltas: 100% (3/3), completed with 3 local objects.
    To https://github.com/<repo>
      b66ef20..51379d4  dev-branch -> dev-branch
    * [new tag]         v1.0.7-rc1 -> v1.0.7-rc1
    ```
