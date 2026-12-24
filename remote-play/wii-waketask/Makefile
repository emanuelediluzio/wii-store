#---------------------------------------------------------------------------------
# wii-waketask — adds or removes our entry in the WiiConnect24 download list
# Based on the standard devkitPro Wii template.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITPPC)),)
$(error "Set DEVKITPPC in your environment: export DEVKITPPC=<path>/devkitPPC")
endif

include $(DEVKITPPC)/wii_rules

TARGET   := waketask
BUILD    := build
SOURCES  := source
INCLUDES := source

CFLAGS   = -g -O2 -Wall $(MACHDEP) $(INCLUDE)

# make AUTO=1 TARGET=wakecfg-auto BUILD=build-auto: test build for Dolphin
ifeq ($(AUTO),1)
CFLAGS  += -DAUTO_APPLY
endif

# make CHANNEL=1 TARGET=channel BUILD=build-channel: variant installed as a NAND title
ifeq ($(CHANNEL),1)
CFLAGS  += -DWRP_CHANNEL
endif
ASFLAGS  = -D_LANGUAGE_ASSEMBLY $(if $(filter 1,$(CHANNEL)),-DWRP_CHANNEL) $(MACHDEP)
CXXFLAGS = $(CFLAGS)
LDFLAGS  = -g $(MACHDEP) -Wl,-Map,$(notdir $@).map

LIBS     := -lfat -lwiiuse -lbte -logc -lm

LIBDIRS  := $(PORTLIBS)

ifneq ($(BUILD),$(notdir $(CURDIR)))

export OUTPUT   := $(CURDIR)/$(TARGET)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) 
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))

SFILES   := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.S)))

export LD       := $(CC)
export OFILES_BIN     := $(addsuffix .o,$(BINFILES))
export OFILES_SOURCES := $(CFILES:.c=.o) $(SFILES:.S=.o)
export OFILES   := $(OFILES_BIN) $(OFILES_SOURCES)
export HFILES   := $(addsuffix .h,$(subst .,_,$(BINFILES)))

export INCLUDE  := $(foreach dir,$(INCLUDES), -iquote $(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                   -I$(CURDIR)/$(BUILD) -I$(LIBOGC_INC)
export LIBPATHS := -L$(LIBOGC_LIB) $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

.PHONY: $(BUILD) clean run

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).dol

# Send to the Homebrew Channel over the network (wiiload, port 4299).
# Example: WIILOAD=tcp:192.168.1.50 make run
run:
	wiiload $(OUTPUT).dol

else

DEPENDS := $(OFILES:.o=.d)

$(OUTPUT).dol: $(OUTPUT).elf
$(OUTPUT).elf: $(OFILES)
$(OFILES_SOURCES) : $(HFILES)

-include $(DEPENDS)

endif
