EE_BIN = M3P_REPRO.ELF
EE_OBJS = main.o usbd_irx.o usbhdfsd_irx.o audsrv_irx.o
EE_INCS += -I$(PS2DEV)/gsKit/include
EE_LDFLAGS += -L$(PS2DEV)/gsKit/lib
EE_LIBS = -lgskit -ldmakit -lpad -laudsrv -lpatches -lm

all: $(EE_BIN)

usbd_irx.c:
	bin2c $(PS2SDK)/iop/irx/usbd.irx usbd_irx.c usbd_irx

usbhdfsd_irx.c:
	bin2c $(PS2SDK)/iop/irx/usbhdfsd.irx usbhdfsd_irx.c usbhdfsd_irx

audsrv_irx.c:
	bin2c $(PS2SDK)/iop/irx/audsrv.irx audsrv_irx.c audsrv_irx

clean:
	rm -f $(EE_BIN) $(EE_OBJS) usbd_irx.c usbhdfsd_irx.c audsrv_irx.c

include $(PS2SDK)/samples/Makefile.pref
include $(PS2SDK)/samples/Makefile.eeglobal
