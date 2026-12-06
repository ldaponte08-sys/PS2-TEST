EE_BIN = fps_ps2.elf
EE_OBJS = main.o

EE_INCDIR += -I$(PS2SDK)/ports/include -I$(GSKIT)/include
EE_CFLAGS += -O2 -G0 -Wall
EE_LDFLAGS += -L$(PS2SDK)/ports/lib -L$(GSKIT)/lib
EE_LIBS = -lgskit -ldmakit -lpad -lm -lc

all: $(EE_BIN)

clean:
  rm -f $(EE_BIN) $(EE_OBJS)

include $(PS2SDK)/Defs.make
include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
