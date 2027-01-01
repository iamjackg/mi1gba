# To build a ROM, use build.py. It finds the game's files, and runs this for the programs that it needs and to compile the ROM.
#
# make host       the PC test program, build/scumm-host
# make playsound  the program that plays one sound on the PC, build/playsound
# make exittest   the program that tries every way out of every room, build/exittest
# make itemtest   the program that tries the inventory, build/itemtest
# make savetest   the program that tries saving and loading, build/savetest
# make chasetest  the program that follows the shopkeeper, build/chasetest
# make playthrough   the program that plays the whole game with tools/playthrough.txt, build/playthrough
# make voicetest  the program that tries the voices, build/voicetest
# make ulctest    the program that decodes ULC files with the GBA's decoder, build/ulctest
# make silktest   the program that compares our SILK decoder with the one from Opus, build/silktest
# make levels     the program that measures how loud the sounds are, build/levels
# make sweep      the ROM for measuring the GBA's speaker, build/sweep.gba
# make gbarun     the ROM test program, build/gbarun (needs mGBA built in MGBA)
MGBA      ?= $(HOME)/gits/mgba
ULC       ?= build/ulc-source
OPUS      ?= build/silk-source
IMAGE     ?= devkitpro/devkitarm:latest
DEVKITPRO ?= /opt/devkitpro
CORE       = src/scumm.cpp src/actor.cpp src/gfx.cpp src/ui.cpp src/tiny.cpp src/sound.cpp src/ulc.cpp src/silk.cpp src/hints.cpp src/save.cpp
HOSTCORE   = $(CORE) src/flash_host.cpp

# What build.py sets for the ROM: its name, how the voices are compressed, the objects to start with and the room to start in.
NAME      ?= mi1
CODEC     ?=
ITEMS     ?=
START     ?=
ROM        = build/$(NAME)
# ROMs only have the codec that they use.
ROMCORE    = $(filter-out $(if $(filter ulc,$(CODEC)),,src/ulc.cpp) $(if $(filter silk,$(CODEC)),,src/silk.cpp),$(CORE)) $(if $(filter silk,$(CODEC)),src/silk_arm.s)

rom-inside: export PATH := $(DEVKITPRO)/devkitARM/bin:$(DEVKITPRO)/tools/bin:$(PATH)
rom-inside:
	arm-none-eabi-g++ -std=gnu++20 -O2 -Wall -Wextra -mcpu=arm7tdmi -mtune=arm7tdmi -mthumb -mthumb-interwork \
		-fno-exceptions -fno-rtti -fno-threadsafe-statics -Wno-volatile -ffunction-sections -fdata-sections -D__GBA__ $(if $(filter ulc silk,$(CODEC)),-DVOICES_$(CODEC)) $(if $(ITEMS),-DITEMS=$(ITEMS)) $(if $(START),-DSTART=$(START)) \
		-I$(DEVKITPRO)/libtonc/include $(ROMCORE) src/gba_main.cpp src/flash.cpp src/data.s -Wa,-I$(ROM) \
		-specs=gba.specs -Wl,--gc-sections -Wl,-Map,$(ROM).map -L$(DEVKITPRO)/libtonc/lib -ltonc -o $(ROM).elf
	arm-none-eabi-objcopy -O binary $(ROM).elf $(ROM).gba
	gbafix $(ROM).gba -tLOOKOUT
	arm-none-eabi-size -A $(ROM).elf | grep -E 'iwram|ewram|sbss|bss|text|rodata'

HOSTFLAGS  = -std=gnu++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined
host: build/scumm-host
build/scumm-host: $(HOSTCORE) src/host_main.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) src/host_main.cpp -o $@
playsound: build/playsound
build/playsound: $(HOSTCORE) tools/playsound.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) tools/playsound.cpp -o $@
exittest: build/exittest
build/exittest: $(HOSTCORE) tools/exittest.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) tools/exittest.cpp -o $@
itemtest: build/itemtest
build/itemtest: $(HOSTCORE) tools/itemtest.cpp tools/phrases.h src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) tools/itemtest.cpp -o $@
chasetest: build/chasetest
build/chasetest: $(HOSTCORE) tools/chasetest.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(filter-out src/scumm.cpp,$(HOSTCORE)) tools/chasetest.cpp -o $@
playthrough: build/playthrough
build/playthrough: $(HOSTCORE) tools/playthrough.cpp tools/phrases.h src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) -O2 $(filter-out src/ui.cpp,$(HOSTCORE)) tools/playthrough.cpp -o $@
savetest: build/savetest
build/savetest: $(HOSTCORE) tools/savetest.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) tools/savetest.cpp -o $@

# It plays the sounds with our own mixer, so it has to be built again if that changes.
levels: build/levels
build/levels: tools/levels.cpp tools/speaker.h src/sound.cpp src/scumm.h src/save.h src/flash_host.h
	mkdir -p build
	g++ -std=gnu++20 -O2 -ftree-vectorize -ffast-math -march=native -Wall -Wextra $(HOSTCORE) $< -o $@

build/voicelimit: tools/voicelimit.cpp tools/speaker.h
	mkdir -p build
	g++ -std=gnu++20 -O2 -ftree-vectorize -ffast-math -march=native -Wall -Wextra $< -o $@

build/adpcm: tools/adpcm.c
	mkdir -p build
	gcc -O2 -Wall $< -o $@
build/ulcencodetool:
	mkdir -p build
	test -f "$(ULC)/libfourier/Makefile" || git -C "$(ULC)" submodule update --init
	$(MAKE) -C "$(ULC)" encodetool
	cp "$(ULC)/release/ulcencodetool" $@
build/opus/libopus.a:
	cmake -S "$(OPUS)" -B build/opus -DCMAKE_BUILD_TYPE=Release -DOPUS_BUILD_PROGRAMS=OFF
	$(MAKE) -C build/opus opus
OPUSFLAGS  = -std=gnu++20 -O2 -Wall -Wextra -DHAVE_CONFIG_H -Ibuild/opus -I"$(OPUS)/include" -I"$(OPUS)/src" -I"$(OPUS)/celt" -I"$(OPUS)/silk"
build/silkpack build/silktest: build/%: tools/%.cpp tools/silk.h src/silk.cpp src/silk_tables.h | build/opus/libopus.a
	g++ $(OPUSFLAGS) $< build/opus/libopus.a -lm -o $@
silkpack: build/silkpack
silktest: build/silktest
sweep: tools/sweep_rom.cpp tools/sweep_data.s tools/sweep.py
	mkdir -p build
	uv run --script tools/sweep.py data build/sweep.bin
	docker run --rm -u $(shell id -u):$(shell id -g) -v "$(CURDIR)":/work -w /work $(IMAGE) make sweep-inside
sweep-inside: export PATH := $(DEVKITPRO)/devkitARM/bin:$(DEVKITPRO)/tools/bin:$(PATH)
sweep-inside:
	arm-none-eabi-g++ -std=gnu++20 -O2 -Wall -Wextra -mcpu=arm7tdmi -mthumb -mthumb-interwork -fno-exceptions -fno-rtti \
		-Wno-volatile -I$(DEVKITPRO)/libtonc/include tools/sweep_rom.cpp tools/sweep_data.s -Wa,-Ibuild \
		-specs=gba.specs -L$(DEVKITPRO)/libtonc/lib -ltonc -o build/sweep.elf
	arm-none-eabi-objcopy -O binary build/sweep.elf build/sweep.gba
	gbafix build/sweep.gba -tSPEAKER

voicetest: build/voicetest
build/voicetest: $(HOSTCORE) tools/voicetest.cpp src/scumm.h src/save.h src/flash_host.h
	g++ $(HOSTFLAGS) $(HOSTCORE) tools/voicetest.cpp -o $@
ulctest: build/ulctest
build/ulctest: src/ulc.cpp tools/ulctest.cpp src/scumm.h
	g++ $(HOSTFLAGS) src/ulc.cpp tools/ulctest.cpp -o $@

# Compiler and linker flags come from mGBA's own build.
gbarun: build/gbarun
build/gbarun: tools/gbarun.c
	eval gcc -O1 $$(sed -n 's/^C_DEFINES = //p' $(MGBA)/build/CMakeFiles/mgba-headless.dir/flags.make) \
		-I$(MGBA)/include -I$(MGBA)/build/include -I$(MGBA)/src tools/gbarun.c $(MGBA)/build/libmgba.a \
		$$(sed 's/.*libmgba.a//' $(MGBA)/build/CMakeFiles/mgba-headless.dir/link.txt) -lm -lpthread -o $@

.PHONY: rom-inside host playsound exittest itemtest savetest chasetest playthrough levels voicetest ulctest silkpack silktest sweep sweep-inside gbarun
