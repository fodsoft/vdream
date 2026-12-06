CFLAGS += -static -static-libgcc -static-libstdc++ -w
DEFS =
INCS = -I.

src = $(wildcard *.c) $(wildcard *.c)
platform ?= windows
arch ?= x64

ifeq ($(arch), x64)
    CC = x86_64-w64-mingw32-gcc
    WINDRES = windres
    EXENAME = vdream_core_x64
else ifeq ($(arch), x86)
    CC = i686-w64-mingw32-gcc
    WINDRES = windres --target=pe-i386
    CFLAGS += -m32
    EXENAME = vdream_core_x86
else ifeq ($(arch), arm64)
    CC = aarch64-w64-mingw32-clang
    CFLAGS := $(filter-out -static-libgcc -static-libstdc++ -fno-plt,$(CFLAGS))
    WINDRES = aarch64-w64-mingw32-windres
    EXENAME = vdream_core_arm64
endif

LIBS += -lkernel32 -luser32 -lshell32 -lgdi32 -ld3d11 -ldxgi -ldinput8 -lcomdlg32 -lole32 -loleaut32
OUTEXT = .exe
RES = icono_vdream.o
CFLAGS += -mwindows

src := $(filter-out \
    gamepad_linux.c, \
    $(src))

CFLAGS += -O2 -s -ffast-math -fno-plt -flto
DEFS += -DNDEBUG
CFLAGS += $(DEFS)
CFLAGS += $(INCS)
obj = $(src:.c=.o)

vdream_core: $(obj) $(RES)
	$(CC) -o $(EXENAME)$(OUTEXT) $(obj) $(RES) $(CFLAGS) $(LIBS)

$(RES): vdream.rc vdream_core.ico
	$(WINDRES) vdream.rc -o $(RES)

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<

x64:
	$(MAKE) arch=x64

x86:
	$(MAKE) arch=x86
	
arm64:
	$(MAKE) arch=arm64

clean:
	rm -f $(obj) $(RES)

fclean: clean
	rm -f vdream_core_x64.exe vdream_core_x86.exe vdream_core

re: fclean
	$(MAKE)

.PHONY: x64 x86 arm64 clean fclean re