.SUFFIXES:
MAKEFLAGS += -r
# Official devkitPro prefix or a project-local toolchain.
DEVKITPRO ?= $(CURDIR)/.build/toolchain/opt/devkitpro
export DEVKITPRO
export PATH := $(DEVKITPRO)/devkitA64/bin:$(DEVKITPRO)/tools/bin:$(PATH)
CXX := $(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-g++
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec
CXXFLAGS := $(ARCH) -O2 -ffunction-sections -fdata-sections -Wall -Wextra -std=gnu++17 -D__SWITCH__ -Iinclude -isystem third_party -isystem $(DEVKITPRO)/libnx/include -MMD -MP
LDFLAGS := $(ARCH) -specs=$(DEVKITPRO)/libnx/switch.specs -L$(DEVKITPRO)/libnx/lib
B := .build
OUT := SD/switch
APPS := HarborMedia HarborSports
.PHONY: all
all: $(foreach name,$(APPS),$(OUT)/$(name)/$(name).nro)
$(B)/%.o: src/%.cpp
	@mkdir -p $(B)
	$(CXX) $(CXXFLAGS) -c $< -o $@
$(B)/ui%.o: src/ui.cpp
	@mkdir -p $(B)
	$(CXX) $(CXXFLAGS) -DMODULE=$* -c $< -o $@
AV := $(CURDIR)/.build/deps/av
$(B)/video.o: CXXFLAGS += -isystem $(AV)/include
$(B)/video.o: $(AV)/lib/libavformat.a
$(AV)/lib/libavformat.a: third_party/ffmpeg-7.1.6.tar.xz tools/build-media.sh
	bash tools/build-media.sh
$(B)/HarborMedia.elf $(B)/HarborSports.elf: LDLIBS := -L$(AV)/lib -lavformat -lavcodec -lswscale -lswresample -lavutil
$(B)/art_%.o: assets/%.rgba
	@mkdir -p $(B)
	$(DEVKITPRO)/devkitA64/bin/aarch64-none-elf-objcopy -I binary -O elf64-littleaarch64 -B aarch64 \
	    --rename-section .data=.rodata,alloc,load,readonly,data,contents \
	    --redefine-sym _binary_assets_$*_rgba_start=harborBanner $< $@
define program
$(B)/$(1).elf: $(B)/common.o $(B)/ui$(2).o $(B)/art_$(1).o $(addprefix $(B)/,$(addsuffix .o,$(3)))
	$$(CXX) $$(LDFLAGS) $$^ $$(LDLIBS) -lnx -lm -o $$@
$(OUT)/$(1)/$(1).nro: $(B)/$(1).elf assets/$(1).jpg Makefile
	@mkdir -p $$(@D)
	$(DEVKITPRO)/tools/bin/nacptool --create "海湾 · $(4)" "Harbor" "$(5)" $(B)/$(1).nacp
	$(DEVKITPRO)/tools/bin/elf2nro $$< $$@ --icon=assets/$(1).jpg --nacp=$(B)/$(1).nacp
endef
PLAYBACK := music video stream https hls online
$(eval $(call program,HarborMedia,0,media bili $(PLAYBACK),影音中心,1.3.0))
$(eval $(call program,HarborSports,1,sports haixing $(PLAYBACK),看球,1.0.0))
-include $(wildcard $(B)/*.d)
