# vlm2run - VLM-2 standalone runner
# Needs: VMLABS env var, $(VMLABS)/bin on PATH, python on PATH.

# SDK location when the environment doesn't set VMLABS (mgcc needs it too, so export it)
VMLABS ?= C:/Development/vmlabs
export VMLABS
include $(VMLABS)/util/nuon_build_tools.mk

# Render mode: 352x240 on two MPEs.  DEFAULTS= builds the N501's own 176x120 on one MPE.
DEFAULTS ?= -DFULL_RES -DDUAL_MPE
CFLAGS = -O2 -g -Wall $(DEFAULTS) $(EXTRA)
PE     = ../extract/pe_unpacked.cof
TOOLS  = ../tools

all: vlm2run.cof

vlm2app.cof: vlm2run.o
	$(CC) -o vlm2app.cof vlm2run.o -lmutil

vlm2run.cof: vlm2app.cof $(PE) $(TOOLS)/merge.py
	python -I $(TOOLS)/merge.py vlm2app.cof $(PE) vlm2run.cof

clean:
	-$(RM) *.o *.cof
