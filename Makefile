ARCH ?= riscv64

# Auto-detect Homebrew LLVM/LLD on macOS (Apple Silicon / Intel) or fall back to PATH (Linux)
ifneq ($(wildcard /opt/homebrew/opt/llvm/bin/clang++),)
  LLVM_BIN ?= /opt/homebrew/opt/llvm/bin
else ifneq ($(wildcard /usr/local/opt/llvm/bin/clang++),)
  LLVM_BIN ?= /usr/local/opt/llvm/bin
else
  LLVM_BIN ?=
endif

ifneq ($(LLVM_BIN),)
  ifeq ($(origin CXX),default)
    CXX := $(LLVM_BIN)/clang++
  endif
  ifeq ($(origin CC),default)
    CC := $(LLVM_BIN)/clang
  endif
  SIZE ?= $(LLVM_BIN)/llvm-size
else
  ifeq ($(origin CXX),default)
    CXX := clang++
  endif
  ifeq ($(origin CC),default)
    CC := clang
  endif
  SIZE ?= llvm-size
endif

ifeq ($(origin LD),default)
  ifneq ($(wildcard /opt/homebrew/bin/ld.lld),)
    LD := /opt/homebrew/bin/ld.lld
  else ifneq ($(wildcard /opt/homebrew/opt/lld/bin/ld.lld),)
    LD := /opt/homebrew/opt/lld/bin/ld.lld
  else ifneq ($(wildcard /usr/local/opt/lld/bin/ld.lld),)
    LD := /usr/local/opt/lld/bin/ld.lld
  else ifneq ($(and $(LLVM_BIN),$(wildcard $(LLVM_BIN)/ld.lld)),)
    LD := $(LLVM_BIN)/ld.lld
  else
    LD := ld.lld
  endif
endif

HOST_CXX ?= c++

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
  QEMU_DISPLAY ?= -display cocoa
else
  QEMU_DISPLAY ?=
endif

COMMON_FLAGS = -std=c++20 -ffreestanding -fno-exceptions -fno-rtti \
               -fno-threadsafe-statics -fno-stack-protector -nostdlib \
               -fno-pic -fno-pie -O2 -Wall -Wextra -Wno-unused-parameter \
               -Isrc/core -Isrc/drivers
ASM_FLAGS    = -ffreestanding -nostdlib -fno-pic -fno-pie -I.

CORE_ASM  = src/core/neat_blob.S
CORE_SRCS = src/core/runtime.cpp \
            src/core/math.cpp \
            src/core/gfx.cpp \
            src/core/track.cpp \
            src/core/car.cpp \
            src/core/neat_rt.cpp \
            src/core/main.cpp

ifeq ($(ARCH),riscv64)
TARGET_FLAGS = --target=riscv64-unknown-elf -march=rv64imafdc -mabi=lp64d -mcmodel=medany
ARCH_ASM     = src/arch/riscv64/entry.S
ARCH_CXX     = src/arch/riscv64/hal_riscv64.cpp src/drivers/ramfb.cpp src/drivers/virtio_kbd.cpp
LINKER       = src/arch/riscv64/linker.ld
QEMU_CMD     = qemu-system-riscv64 -machine virt -cpu rv64 -smp 1 -m 128M -bios none \
               -kernel $(TARGET) -global virtio-mmio.force-legacy=false \
               -device ramfb -device virtio-keyboard-device $(QEMU_DISPLAY) -serial mon:stdio
else ifeq ($(ARCH),aarch64)
TARGET_FLAGS = --target=aarch64-unknown-elf -mcpu=cortex-a57 -mstrict-align
ARCH_ASM     = src/arch/aarch64/entry.S
ARCH_CXX     = src/arch/aarch64/hal_aarch64.cpp src/drivers/ramfb.cpp src/drivers/virtio_kbd.cpp
LINKER       = src/arch/aarch64/linker.ld
QEMU_CMD     = qemu-system-aarch64 -machine virt -cpu cortex-a57 -smp 1 -m 128M \
               -kernel $(TARGET) -global virtio-mmio.force-legacy=false \
               -device ramfb -device virtio-keyboard-device $(QEMU_DISPLAY) -serial mon:stdio
else ifeq ($(ARCH),x86_64)
TARGET_FLAGS = --target=x86_64-unknown-elf -mno-red-zone -msse -msse2
ARCH_ASM     = src/arch/x86_64/entry.S
ARCH_CXX     = src/arch/x86_64/hal_x86_64.cpp src/drivers/ramfb.cpp
LINKER       = src/arch/x86_64/linker.ld
QEMU_CMD     = qemu-system-x86_64 -machine pc -vga none -smp 1 -m 128M \
               -kernel $(TARGET) -device ramfb $(QEMU_DISPLAY) -serial mon:stdio
else
$(error Unsupported ARCH=$(ARCH). Use riscv64, aarch64, or x86_64)
endif

BUILD_DIR = build/$(ARCH)
TARGET    = $(BUILD_DIR)/sisyphos.elf
BLOB      = assets/champion.neat

TRAINER_BIN  = build/trainer
TRAINER_SRCS = src/trainer/neat.cpp src/trainer/train.cpp src/core/math.cpp src/core/track.cpp src/core/car.cpp

ASM_SRCS = $(ARCH_ASM) $(CORE_ASM)
CXX_SRCS = $(CORE_SRCS) $(ARCH_CXX)
OBJS     = $(ASM_SRCS:src/%.S=$(BUILD_DIR)/%.o) $(CXX_SRCS:src/%.cpp=$(BUILD_DIR)/%.o)

.PHONY: all all-arch run trainer train verify-nn clean

all: $(TARGET)
	$(SIZE) $(TARGET)

all-arch:
	$(MAKE) ARCH=riscv64
	$(MAKE) ARCH=aarch64
	$(MAKE) ARCH=x86_64

$(BUILD_DIR)/core/neat_blob.o: src/core/neat_blob.S $(BLOB)
	mkdir -p $(dir $@)
	$(CC) $(TARGET_FLAGS) $(ASM_FLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.S
	mkdir -p $(dir $@)
	$(CC) $(TARGET_FLAGS) $(ASM_FLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: src/%.cpp
	mkdir -p $(dir $@)
	$(CXX) $(TARGET_FLAGS) $(COMMON_FLAGS) -c $< -o $@

$(TARGET): $(OBJS) $(LINKER)
	$(LD) -T $(LINKER) --gc-sections $(OBJS) -o $@

trainer: $(TRAINER_SRCS) src/trainer/neat.hpp src/core/math.hpp src/core/track.hpp src/core/car.hpp src/core/types.hpp
	mkdir -p build
	$(HOST_CXX) -std=c++20 -O3 -Wall -Wextra -pthread -DSISYPHOS_HEADLESS_TRAINER \
		-Isrc/core -Isrc/trainer $(TRAINER_SRCS) -o $(TRAINER_BIN)

train: trainer
	./$(TRAINER_BIN) --out $(BLOB)

verify-nn: trainer
	./$(TRAINER_BIN) --verify $(BLOB)

run: $(TARGET)
	$(QEMU_CMD)

clean:
	rm -rf build
