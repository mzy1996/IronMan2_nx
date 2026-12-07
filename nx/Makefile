#---------------------------------------------------------------------------------
# Iron Man 2 -> Nintendo Switch (.nro)
#
# The guest runtime (nx/shim, ARM32) is NOT part of this build: it ships as shim.elf on the SD card
# and is executed by the ARMv6 interpreter.  This Makefile builds the AArch64 host: interpreter,
# syscall layer, generated GLES1 dispatch and the libnx platform layer.
#
#   export DEVKITPRO=/opt/devkitpro
#   make            -> ironman2.nro
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

# switch_rules takes LD/NM from the environment, which on a machine with other toolchains in PATH can
# be a host ld ("-mtp=soft" then becomes "-m tp=soft").  Pin the devkitA64 ones.
LD := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-g++
NM := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-nm

TARGET      := ironman2
BUILD       := build
SOURCES     := src/host src/cpu
INCLUDES    :=

APP_TITLE   := Iron Man 2 (interprete ARMv6)
APP_AUTHOR  := mzy1996
APP_VERSION := 0.1
# Icono del .nro: 256x256 JPEG generado a partir del iTunesArtwork del IPA (tools/make_icon.py).
# NROFLAGS vacio hacia que elf2nro no metiera ni icono ni NACP (se usaban los defaults de libnx).
# El icono se genera con tools/make_icon.py a partir del iTunesArtwork del IPA y NO se versiona
# (arte de Marvel/Gameloft).  Si no existe, se compila igual sin icono propio.
APP_ICON    := $(TOPDIR)/$(TARGET).jpg
NROFLAGS    := --nacp=$(TOPDIR)/$(TARGET).nacp
ifneq ($(wildcard $(APP_ICON)),)
NROFLAGS    += --icon=$(APP_ICON)
endif

ARCH        := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
CFLAGS      := -g -Wall -O2 -ffunction-sections $(ARCH) $(DEFINES)
CFLAGS      += $(INCLUDE) -D__SWITCH__ -D_GNU_SOURCE -I$(TOPDIR)/shim/include
ASFLAGS     := -g $(ARCH)
LDFLAGS     := -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

# Library order matters for static archives: GLES1/EGL before libnx.
LIBS        := -lGLESv1_CM -lEGL -lglapi -ldrm_nouveau -lz -lnx -lstdc++ -lm
LIBDIRS     := $(PORTLIBS) $(LIBNX)

# Host-test-only sources must not be linked here (same symbols, Windows/Cygwin implementations, or
# host-only diagnostics like the software rasterizer).
EXCLUDE     := main_host.c nx_plat_host.c nx_gl_null.c nx_gl_host.c nx_gl_soft.c nx_inflate.c

#---------------------------------------------------------------------------------
.SUFFIXES:
.PHONY: all clean

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES      := $(filter-out $(EXCLUDE),$(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c))))
export OFILES := $(CFILES:.c=.o)
export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
export APP_TITLE APP_AUTHOR APP_VERSION

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@[ -d $@ ] || mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).nro $(TARGET).nacp $(TARGET).elf

else
$(OUTPUT).nro : $(OUTPUT).elf
$(OUTPUT).elf : $(OFILES)

# elf2nro recibe --nacp, pero la regla generica de switch_rules no declara la dependencia: sin esto
# el .nacp no existe y la compilacion falla con "Failed to open input nacp!".
$(OUTPUT).nro : $(TOPDIR)/$(TARGET).nacp

%.o : %.c
	@echo $(notdir $<)
	@$(CC) -MMD -MP -MF $(DEPSDIR)/$*.d $(CFLAGS) -c $< -o $@

-include $(OFILES:.o=.d)
endif
