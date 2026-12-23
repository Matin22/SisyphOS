<div align="center">
  <img src="assets/icon.png" alt="SisyphOS icon" width="120" />
  <h1>SisyphOS</h1>
  <p>A zero-dependency bare-metal C++20 OS for <strong>RISC-V</strong>, <strong>ARM64</strong>, and <strong>x86_64</strong> that boots straight into a <strong>452-byte NEAT neural network</strong> drifting endlessly around CRT tracks.</p>
  <p>
    <img src="https://img.shields.io/badge/C%2B%2B-20%20freestanding-35FF85?style=flat-square&labelColor=020804" alt="C++20 freestanding" />
    <img src="https://img.shields.io/badge/arch-riscv64%20%7C%20aarch64%20%7C%20x86__64-35FF85?style=flat-square&labelColor=020804" alt="Architectures" />
    <img src="https://img.shields.io/badge/brain-452%20B%20NEAT-FFB347?style=flat-square&labelColor=020804" alt="452 B NEAT" />
    <img src="https://img.shields.io/badge/license-MIT-35FF85?style=flat-square&labelColor=020804" alt="MIT License" />
  </p>
</div>

<p align="center">
  <img src="assets/screenshot.png" alt="SisyphOS running autonomous NEAT AI on RISC-V 64" width="760" />
</p>

## Highlights

- **Bare-metal freestanding C++20** — no libc, no heap, no SFML/SDL, no host OS underneath.
- **Three architectures, one core** — `src/core/` (~90% of the kernel) compiles cleanly for `riscv64`, `aarch64`, and `x86_64` behind a minimal `hal.hpp` interface.
- **Zero-library NEAT trainer** — pure C++20 neuroevolution (`src/trainer/`) reuses the exact same `Track` and `Car` physics for 1:1 parity, exporting a 452-byte topology blob (`assets/champion.neat`) embedded straight into `.rodata`.
- **Oscilloscope CRT renderer** — 800×600 `ramfb` framebuffer with 64-bit SWAR phosphor trails, amber drift highlights, 7-ray lidar sensors, and a live neural topology overlay.

## Quick Start

**macOS (Homebrew):**
```sh
brew install qemu llvm lld
```

**Debian / Ubuntu:**
```sh
sudo apt install clang lld llvm qemu-system-misc qemu-system-arm qemu-system-x86
```

**Build & run in QEMU:**
```sh
make all-arch              # build riscv64, aarch64, and x86_64
make ARCH=riscv64 run      # RISC-V 64 (default)
make ARCH=aarch64 run      # ARM64
make ARCH=x86_64  run      # x86_64
```

**Re-train or verify the NEAT brain:**
```sh
make train                 # evolve & verify assets/champion.neat on all 3 tracks
make verify-nn             # verify the existing champion blob
```

## Controls

| Key | Action |
|---|---|
| `M` | Toggle `NEAT AI` / `MANUAL` |
| `B` | Toggle live neural brain overlay |
| `WASD` / `Arrows` | Drive (manual mode) |
| `Space` | Handbrake / drift |
| `T` or `1`–`3` | Cycle / select track |
| `V` | Toggle lidar rays |
| `R` | Reset car |
| `Q` | Cleanly shut down QEMU |

## Project Layout

```text
src/
  core/     Portable freestanding C++20 (gfx, math, track, car, neat_rt, main)
  drivers/  Shared bare-metal drivers (ramfb, virtio_kbd)
  arch/     Per-CPU boot stubs, linker scripts, and HALs (riscv64, aarch64, x86_64)
  trainer/  Zero-library C++20 NEAT trainer (shares core physics natively)
assets/     Embedded champion blob (champion.neat), icon, and screenshots
```

<p align="center">
  <img src="assets/screenshot_cyber_s.png" alt="SisyphOS drifting on Track 3 Cybernetic S" width="760" />
</p>

## License

[MIT](LICENSE)
