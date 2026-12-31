# SpringMapConvNG

SpringMapConvNG is a map compiler for the spring/recoil rts engine.

It also contains a decompiler, `mapdecompile`.

For details see https://springrts.com/wiki/MapConvNG

## Build

You need a C++11 compiler, CMake (>= 3.10) and DevIL.

Install DevIL:

- **Linux (Debian/Ubuntu):** `sudo apt-get install libdevil-dev`
- **macOS (Homebrew):** `brew install devil`
- **Windows (vcpkg):** `vcpkg install devil:x64-windows`

Then configure and build out of source:

    cmake -S . -B build
    cmake --build build

On Windows pass the vcpkg toolchain to the configure step:

    cmake -S . -B build -DCMAKE_TOOLCHAIN_FILE=%VCPKG_INSTALLATION_ROOT%/scripts/buildsystems/vcpkg.cmake

The `mapcompile` and `mapdecompile` binaries are written to `build/`.

## Holes in the ground

Clear pixels in the main texture (`-t`) stay clear in the compiled map. With `voidGround` set in the map's `mapinfo.lua`, the engine cuts the ground away there.

A pixel is either clear or solid. Alpha under 128 is clear. If the whole texture is under 128, `mapcompile` ignores its alpha and makes it solid.

Textures given with `-mip1`, `-mip2` and `-mip3` need the same holes, or the holes fill in when seen from a distance.

## Decompile

    build/mapdecompile -directory path/to/maps -mapfile yourmap.smf

This writes the source images, feature list and rebuild scripts into the directory that holds the `.smf` and `.smt` files.

Add `-mips` to also write the mip levels stored in the tiles. `mip1.png`, `mip2.png` and `mip3.png` are the whole map at half, quarter and eighth size. They can be passed back to `mapcompile` with `-mip1`, `-mip2` and `-mip3`.

To compile the same ground again without any loss, pass all three back and use `-th 0`, which stops `mapcompile` from reusing one tile for others that look like it.

## Releases

Pushing a tag of the form `1.1.1` (no leading `v`) builds binaries for Linux,
macOS and Windows and publishes them as a GitHub release. See
`.github/workflows/release.yml`.

The macOS binaries need macOS 15 or newer on Apple silicon. The release stops if a file in the archive needs more.
