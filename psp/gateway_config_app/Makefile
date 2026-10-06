TARGET = pico-gateway
OBJS = main.o ui.o gateway_stub.o gateway_protocol.o
BUILD_PRX = 1
CFLAGS = -O2 -G0 -Wall -Wextra -Werror
ASFLAGS = $(CFLAGS)
INCDIR = ../../shared
# Keep sceNetInet stubs contiguous; newlib also references GetErrno later.
LIBS = -lpspaudio -lpspgu -lpsputility -Wl,--whole-archive -lpspnet_inet -Wl,--no-whole-archive -lpspnet_resolver
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = Pico Gateway
PSP_EBOOT_ICON = assets/ICON0.PNG
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
gateway_protocol.o: ../../shared/gateway_protocol.c ../../shared/gateway_protocol.h
	$(CC) $(CFLAGS) -c $< -o $@
ASFLAGS += -Wa,-I$(PSPSDK)/include

main.o ui.o: ui.h
EBOOT.PBP: assets/ICON0.PNG
