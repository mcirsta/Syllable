CFLAGS	+= -c
CXXFLAGS += -c
OBJDIR = objs

EXES	= $(OBJDIR)/catalogtool

catalogtool_OBJS = catalogtool.o ccatalog.o

catalogtool_OBJS	:= $(addprefix $(OBJDIR)/,$(catalogtool_OBJS))

include $(ATHEOS_SRC)/makefile.rules

all: $(OBJDIR) $(EXES)

$(OBJDIR):
	-mkdir $(OBJDIR)

$(OBJDIR)/catalogtool: $(catalogtool_OBJS)
	$(CXX) $(catalogtool_OBJS) -lsyllable -o $@

deps:

install:
	cp -f $(EXES) /system/programs/

dist:
	cp -f $(EXES) $(IMAGE)/system/programs/

clean:
	-rm -Rv $(OBJDIR)
