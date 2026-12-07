# Guest-side runtime for the Switch port: the original PS Vita HLE layer (src/source) compiled for
# ARMv6 and executed by the interpreter, with the Vita SDK replaced by nx syscalls.
DEVKITPRO ?= /opt/devkitpro
DEVKITARM := $(DEVKITPRO)/devkitARM
BIN := $(DEVKITARM)/bin/arm-none-eabi-

SRCDIR := ../../src/source
VPATH := src:$(SRCDIR)

CFLAGS := -march=armv6 -marm -mthumb-interwork -mfloat-abi=softfp -mfpu=vfp -O2 -g \
          -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-unwind-tables \
          -fno-asynchronous-unwind-tables -fomit-frame-pointer \
          -Wall -Wno-unused-function -Wno-pointer-sign -Wno-unused-variable -Wno-unused-but-set-variable \
          -D_GNU_SOURCE -DNX_PORT=1 \
          -DDATA_PATH='"ironman2/"' \
          -I include -I $(SRCDIR) -I ../../src/vendor/vitaGL/source

ASFLAGS := -march=armv6 -marm -mfloat-abi=softfp -mfpu=vfp

C_SRCS := $(wildcard src/*.c) $(wildcard $(SRCDIR)/*.c)
S_SRCS := src/crt0.S src/nx_sys.S $(SRCDIR)/asm.S
OBJS := $(patsubst %.c,build/%.o,$(notdir $(C_SRCS))) $(patsubst %.S,build/%.o,$(notdir $(S_SRCS)))

all: build/shim.elf

build:
	mkdir -p build

build/%.o: %.c | build
	$(BIN)gcc $(CFLAGS) -c $< -o $@

build/%.o: %.S | build
	$(BIN)gcc $(ASFLAGS) -c $< -o $@

build/shim.elf: $(OBJS) link.ld
	$(BIN)gcc -nostartfiles -Wl,-T,link.ld -Wl,-e,_start -Wl,--no-warn-rwx-segments \
	    -o $@ $(OBJS) -lstdc++ -lsupc++ -lc -lm -lgcc
	$(BIN)size $@
	$(BIN)nm -u $@ | head -40 || true

clean:
	rm -rf build

.PHONY: all clean
