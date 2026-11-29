# vlm2run - VLM-2 standalone runner
# Needs: VMLABS env var, $(VMLABS)/bin on PATH, python on PATH.

include $(VMLABS)/util/nuon_build_tools.mk

CFLAGS = -O2 -g -Wall $(EXTRA)
PE     = ../extract/pe_unpacked.cof
TOOLS  = ../tools

all: vlm2run.cof

vlm2app.cof: vlm2run.o
	$(CC) -o vlm2app.cof vlm2run.o -lmutil

vlm2run.cof: vlm2app.cof $(PE) $(TOOLS)/merge.py
	python -I $(TOOLS)/merge.py vlm2app.cof $(PE) vlm2run.cof

clean:
	-$(RM) *.o *.cof
