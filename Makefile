# ldn-link Switch 2 kaiHEN plugin. Deploy to sdmc:/kaihen/plugins/ldn-link/ldn-link.nso
DEVKITPRO ?= /opt/devkitpro
export DEVKITPRO
PREFIX  := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-
CXX     := $(PREFIX)g++
ELF2NSO := $(DEVKITPRO)/tools/bin/elf2nso
ARCH    := -mcpu=cortex-a78c+crypto -mtp=soft -fPIE
CXXFLAGS:= -std=gnu++20 -O2 -Wall -Wextra -fno-exceptions -fno-rtti -fno-threadsafe-statics \
           -fno-asynchronous-unwind-tables -fno-unwind-tables -ffunction-sections -fdata-sections \
           -D__SWITCH__ -D__SWITCH2__ $(ARCH) \
           -isystem $(DEVKITPRO)/portlibs/switch2/include -isystem $(DEVKITPRO)/libounce/include
LDFLAGS := $(ARCH) -specs=$(DEVKITPRO)/libounce/switch.specs -Wl,--gc-sections \
           -L$(DEVKITPRO)/portlibs/switch2/lib -L$(DEVKITPRO)/libounce/lib \
           -Wl,--start-group -lkaihen_plugin -lounce_core -lc -lsysbase -lm -lgcc -Wl,--end-group
all: ldn-link.nso
build/plugin_main.o: source/plugin_main.cpp common/ldn_link.h
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -c $< -o $@
ldn-link.elf: build/plugin_main.o
	$(CXX) $< $(LDFLAGS) -o $@
ldn-link.nso: ldn-link.elf
	$(ELF2NSO) $< $@
clean:
	rm -rf build *.elf *.nso
.PHONY: all clean
