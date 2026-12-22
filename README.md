# tc-compiler

An unofficial compiler implementation for *Turing Complete*, based on the open-source
[tc-toolkit](https://github.com/Furan867/tc-toolkit).

The game compiles Simplex circuit source into JIT-executable code through `compile.dll`
(`compile.dylib` on macOS, `libcompile.so` on Linux). This project provides a drop-in hook under the same name: the
original compiler is kept as `compile_real.*` (`libcompile_real.so` on Linux) and can be restored at any time. The hook can
either forward to the original compiler or compile with the unofficial
Simplex -> LLVM IR -> x64/arm64 pipeline, and it draws a small toolbox panel inside the
game's frame for switching optimizations on and off (Windows and macOS; on Linux, use `opt.ini` or `TC_*` environment variables).

## Disclaimer

This is a personal, open-source hobby project. It is not affiliated with, endorsed by, or
connected to LevelHead, the developer of *Turing Complete*. It does not redistribute any
proprietary game assets.

## Optimization

The in-game toolbox (bottom-right) has a row of toggle buttons: green = on, gray = off.
Clicking a button flips it and immediately recompiles the current circuit. Panel overrides
apply only to the current session; set the same key in the game-directory `opt.ini` to
persist it. Environment variables follow the same keys as `TC_<SECTION>_<KEY>` (for example
`TC_OPT_FDP=1`). Precedence: panel > environment > `opt.ini` > empty (off).

The four optimization buttons (`DCE优化`, `GSA优化`, `LCM优化`, `FDP优化`) are visible only
while `优化编译` is on.

- **优化编译** (`[core] compiler`): switches between the unofficial compiler (on) and the
  original game compiler (off). There is no fallback: if the unofficial compiler fails, the
  build fails with an error.
- **DCE优化** (`[opt] dce`): removes dead state stores, halt self-checks, etc. from the
  source before compiling.
- **GSA优化** (`[opt] gsa`): keeps hot globals and state slots in locals instead of accessing
  global memory every tick.
- **LCM优化** (`[opt] lcm`): moves computations behind their guarding condition so they only
  run on paths that need them.
- **FDP优化** (`[opt] fdp`): specializes hot loop code per value of a control bit-field so
  the compiler can fold the resulting compare trees away. Gains depend on circuit shape
  (decoder-like circuits benefit most); non-matching circuits are unchanged.

## Lazy compile

The **延迟编译** (`[core] lazy`) button is independent of `优化编译` and works with both the
original and the unofficial compiler. When enabled, it defers actual compilation until just
before the circuit runs.

## Build

Dependencies: CMake 3.21+, Ninja, and GCC 14+ (MinGW-w64 on Windows, native GCC/Clang on Linux) or Apple clang (macOS).

LLVM is linked statically into the hook on Windows and macOS (and optionally on Linux via `-DLLVM_ROOT` or `$TC_LLVM_DIR`; on Linux, `FindLLVM.cmake` also falls back to a system shared `libLLVM.so` package such as LLVM 23.1.7). The LLVM source tree is not included in this
repository: download LLVM 23.1.7 (tag `llvmorg-23.1.7`) and place it at the repository root
as `llvm-project-llvmorg-23.1.7/`, then build and install it once:

```sh
cmake -S llvm-project-llvmorg-23.1.7/llvm -B llvm-project-llvmorg-23.1.7/build-static -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$PWD/llvm-project-llvmorg-23.1.7/install-static" \
  -DBUILD_SHARED_LIBS=OFF -DLLVM_BUILD_LLVM_DYLIB=OFF -DLLVM_LINK_LLVM_DYLIB=OFF \
  -DLLVM_TARGETS_TO_BUILD=X86 -DLLVM_ENABLE_ASSERTIONS=OFF -DLLVM_ENABLE_RTTI=OFF \
  -DLLVM_ENABLE_EH=OFF -DLLVM_BUILD_TOOLS=OFF -DLLVM_INCLUDE_TESTS=OFF
cmake --install llvm-project-llvmorg-23.1.7/build-static
```

On macOS use `-DLLVM_TARGETS_TO_BUILD=AArch64 -DCMAKE_OSX_ARCHITECTURES=arm64` instead.
`cmake/FindLLVM.cmake` looks in `$TC_LLVM_DIR`, then
`<repo>/llvm-project-*/install-static`, then `build-static`; configure fails if no static
tree is found.

## Build and deploy

Configure the CMake preset and build the `compile_hook` target (the game must be closed
while deploying):

```sh
# Windows
cmake --preset mingw
cmake --build build/mingw --target compile_hook

# macOS
cmake --preset mac
cmake --build build/mac --target compile_hook

# Linux (x86_64)
cmake --preset linux
cmake --build build/linux --target compile_hook
```

The output is `build/out/compile_hook.dll` (Windows), `build/out/compile_hook.dylib`
(macOS), or `build/out/compile_hook.so` (Linux).

Manual deployment:

1. Rename the original compiler in the game directory to keep a copy:
   - Windows: `<game dir>/compile.dll` -> `<game dir>/compile_real.dll`
   - macOS (`<game dir>` is `Turing Complete.app/Contents/MacOS`):
     `compile.dylib` -> `compile_real.dylib`
   - Linux: `<game dir>/libcompile.so` -> `<game dir>/libcompile_real.so`
2. Copy the built hook into the game directory under the original name:
   - Windows: copy `build/out/compile_hook.dll` to `<game dir>/compile.dll`
   - macOS: copy `build/out/compile_hook.dylib` to `<game dir>/compile.dylib`, then
     re-sign it: `codesign --force --sign - "<game dir>/compile.dylib"`
   - Linux: copy `build/out/compile_hook.so` to `<game dir>/libcompile.so` (and copy
     `opt.ini` to `<game dir>/opt.ini` to enable optimizations)
3. Start the game.

To update the deployment later, repeat step 2 (`compile_real.*` is already the original).
To restore the original compiler, rename `compile_real.*` back to `compile.*`.
