include $(DEVKITPPC)/wii_rules
export LD := $(CC)
DEPSDIR := .
CFLAGS = -O3 -Wall $(MACHDEP) -I$(LIBOGC_INC) -I$(PORTLIBS_PATH)/ppc/include
LDFLAGS = $(MACHDEP)
LIBPATHS = -L$(LIBOGC_LIB) -L$(PORTLIBS_PATH)/ppc/lib
LIBS = -ljpeg -lpng -lz -lmad -lfat -lwiiuse -lbte -logc -lm

all: boot.dol
OBJS = main.o audio.o cover.o font.o gfx.o keyboard.o library.o login.o lyrics.o net.o player.o theme.o saver.o options.o clock.o sky.o pipes.o aquarium.o
boot.elf: $(OBJS)
font.o: unifont.bin
-include $(OBJS:.o=.d)
clean:
	rm -f *.o *.d boot.elf boot.dol
