include $(DEVKITPPC)/wii_rules
export LD := $(CC)
DEPSDIR := .
CFLAGS = -O3 -Wall $(MACHDEP) -I$(LIBOGC_INC) -I$(PORTLIBS_PATH)/ppc/include
LDFLAGS = $(MACHDEP)
LIBPATHS = -L$(LIBOGC_LIB) -L$(PORTLIBS_PATH)/ppc/lib
LIBS = -lmad -lasnd -lfat -lwiiuse -lbte -logc -lm

all: boot.dol
boot.elf: main.o
clean:
	rm -f *.o *.d boot.elf boot.dol
