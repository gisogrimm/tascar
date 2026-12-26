all: symlink testbin
cli: symlinkcli testbin

include ../config.mk
include ../rules.mk

#
# versioning:
#
LIBVERSION := $(VERSION)
SOVERSION := $(shell echo $(VERSION) | sed 's/\([0-9]*\)\..*/\1/')
DYLIBCURVERSION := $(shell echo $(VERSION) | sed 's/\([0-9]*\)\.\([0-9]*\)\.\([0-9]*\)/\1.\2.\3/1')

#
# main targets:
#
OBJECTS = licensehandler.o audiostates.o coordinates.o audiochunks.o	\
  tscconfig.o dynamicobjects.o sourcemod.o receivermod.o		\
  filterclass.o osc_helper.o tictoctimer.o pluginprocessor.o		\
  acousticmodel.o scene.o render.o session_reader.o session.o		\
  jackclient.o delayline.o async_file.o errorhandling.o osc_scene.o	\
  ringbuffer.o sampler.o jackiowav.o cli.o irrender.o jackrender.o	\
  audioplugin.o maskplugin.o levelmeter.o serviceclass.o		\
  speakerarray.o spectrum.o fft.o stft.o ola.o vbap3d.o hoa.o		\
  tascar_os.o calibsession.o optim.o fdn.o spawn_process.o testsig.o
# pugixml.o

ifneq ($(OS),Windows_NT)
OBJECTS += alsamidicc.o
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
LDLIBS += -framework CoreMIDI -framework CoreFoundation
endif
endif

DMXOBJECTS = termsetbaud.o serialport.o dmxdriver.o

GUIOBJECTS = gui_elements.o pdfexport.o viewport.o 

# build dir:
BUILD_OBJECTS = $(patsubst %,build/%,$(OBJECTS))
BUILD_DMXOBJECTS = $(patsubst %,build/%,$(DMXOBJECTS))
BUILD_GUIOBJECTS = $(patsubst %,build/%,$(GUIOBJECTS))

ifeq "ok" "$(shell pkg-config gtkmm-3.0 && echo ok)"
GTKDEF = "-DGTKMM30"
GTKEXT = gtkmm-3.0
else
GTKDEF = "-DGTKMM24"
GTKEXT = gtkmm-2.4
endif

ifeq "$(DEBUG)" "yes"
CXXFLAGS += -ggdb -DTSCDEBUG
else
CXXFLAGS += -O3 
endif

ifeq "$(COVERAGE)" "yes"
CXXFLAGS += -coverage -fprofile-arcs -ftest-coverage
LDLIBS += -lgcov
endif

CXXFLAGS += $(GTKDEF) $(LTRDEF) $(TSCCXXFLAGS)

ifeq ($(OS),Windows_NT)
SOFAINC =
SOFALIB = -lmysofa
else
ifeq ($(USE_BUNDLED_LIBMYSOFA),DO_NOT_USE)
SOFAINC =
SOFALIB = -lmysofa -lz
else
SOFAINC = -I../external_libs/libmysofa-1.3.2/src/hrtf
SOFALIB = ../external_libs/libmysofa-1.3.2/build/src/libmysofa.a -lz
endif
endif

CXXFLAGS += -fpic -I./build -I./include $(SOFAINC)
CPPFLAGS += -I./build -I./include $(SOFAINC)
#-L./ 
EXTERNALS = jack liblo sndfile fftw3f gsl eigen3 samplerate xerces-c

ifneq ($(OS),Windows_NT)
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
  EXTERNALS +=  alsa
endif
else
  EXTERNALS += regex
endif


# Precompute the pkg-config results once per flag variant at parse time.
# A $(shell) inside the recursively-expanded CXXFLAGS/LDLIBS re-executes on
# every expansion, i.e. pkg-config ran once per object compile and once per
# library link; with immediate (:=) variables it runs exactly once here.
EXT_CFLAGS := $(shell pkg-config --cflags $(EXTERNALS))
EXT_LIBS := $(shell pkg-config --libs $(EXTERNALS))
# Flag variant for the GUI objects and the tascargui library (GTKEXT is
# gtkmm-3.0, or gtkmm-2.4 on older distributions):
GTK_CFLAGS := $(shell pkg-config --cflags $(GTKEXT))
GTK_LIBS := $(shell pkg-config --libs $(GTKEXT))

CXXFLAGS += $(EXT_CFLAGS)
LDLIBS += $(EXT_LIBS)

$(BUILD_GUIOBJECTS): CXXFLAGS += $(GTK_CFLAGS)

LDLIBS += -ldl $(SOFALIB)
LDFLAGS += -L./

ver: build
	echo '#define TASCARVER "'$(FULLVERSION)'"' > build/tascarver.h

ifeq ($(OS),Windows_NT)
#
# Windows:
#
LDLIBS += -lshlwapi -lssp -lpthread
libcli:  ver build/lib$(PLUGINPREFIX)tascar-$(LIBVERSION).dll
symlinkcli: libcli build/lib$(PLUGINPREFIX)tascar.dll
lib:  ver libcli build/lib$(PLUGINPREFIX)tascargui-$(LIBVERSION).dll
symlink: lib symlinkcli build/lib$(PLUGINPREFIX)tascargui.dll
else
ifeq ($(UNAME_S),Linux)
#
# Linux:
#
libcli:  ver build/lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascardmx.so.$(LIBVERSION)
symlinkcli: libcli
lib:  ver libcli build/lib$(PLUGINPREFIX)tascargui.so.$(LIBVERSION)
symlink: lib symlinkcli
else
#
# probably on MacOS
#
libcli: ver  build/lib$(PLUGINPREFIX)tascar.0.dylib build/lib$(PLUGINPREFIX)tascardmx.0.dylib
symlinkcli: libcli build/lib$(PLUGINPREFIX)tascar.dylib build/lib$(PLUGINPREFIX)tascardmx.dylib
lib:  ver libcli build/lib$(PLUGINPREFIX)tascargui.0.dylib
symlink: lib symlinkcli build/lib$(PLUGINPREFIX)tascargui.dylib
endif
endif

build/lib$(PLUGINPREFIX)tascar.so.%: $(BUILD_OBJECTS)
	rm -f build/lib$(PLUGINPREFIX)tascar.so* && \
	$(CXX) -shared -Wl,-soname,lib$(PLUGINPREFIX)tascar.so.$(SOVERSION) -o $@ $(BUILD_OBJECTS) ${LDFLAGS} ${LDLIBS} && \
	ln -s lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascar.so && \
	ln -s lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascar.so.$(SOVERSION)

build/lib$(PLUGINPREFIX)tascargui.so.%: LDLIBS += $(GTK_LIBS)
build/lib$(PLUGINPREFIX)tascargui.so.%: $(BUILD_GUIOBJECTS) build/lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION)
	rm -f build/lib$(PLUGINPREFIX)tascargui.so* && \
	$(CXX) -shared -Wl,-soname,lib$(PLUGINPREFIX)tascargui.so.$(SOVERSION) -o $@ $(BUILD_GUIOBJECTS) build/lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION) ${LDFLAGS} ${LDLIBS} && \
	ln -s lib$(PLUGINPREFIX)tascargui.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascargui.so && \
	ln -s lib$(PLUGINPREFIX)tascargui.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascargui.so.$(SOVERSION)

build/lib$(PLUGINPREFIX)tascardmx.so.%: $(BUILD_DMXOBJECTS) build/lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION)
	rm -f build/lib$(PLUGINPREFIX)tascardmx.so* && \
	$(CXX) -shared -Wl,-soname,lib$(PLUGINPREFIX)tascardmx.so.$(SOVERSION) -o $@ $(BUILD_DMXOBJECTS) build/lib$(PLUGINPREFIX)tascar.so.$(LIBVERSION) ${LDFLAGS} ${LDLIBS} && \
	ln -s lib$(PLUGINPREFIX)tascardmx.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascardmx.so && \
	ln -s lib$(PLUGINPREFIX)tascardmx.so.$(LIBVERSION) build/lib$(PLUGINPREFIX)tascardmx.so.$(SOVERSION)

build/lib$(PLUGINPREFIX)tascar-$(LIBVERSION).dll: $(BUILD_OBJECTS)
	$(CXX) -shared -o $@ $^ ${LDFLAGS} ${LDLIBS}

build/lib$(PLUGINPREFIX)tascar.0.dylib: $(BUILD_OBJECTS)
	$(CXX) -dynamiclib -install_name lib$(PLUGINPREFIX)tascar.0.dylib -current_version $(DYLIBCURVERSION) -compatibility_version $(SOVERSION) -o $@ $^ ${LDFLAGS} ${LDLIBS}

build/lib$(PLUGINPREFIX)tascargui.0.dylib: LDLIBS += $(GTK_LIBS)
build/lib$(PLUGINPREFIX)tascargui.0.dylib: $(BUILD_GUIOBJECTS) build/lib$(PLUGINPREFIX)tascar.0.dylib
	$(CXX) -dynamiclib -install_name lib$(PLUGINPREFIX)tascargui.0.dylib -current_version $(DYLIBCURVERSION) -compatibility_version $(SOVERSION) -o $@ $^ ${LDFLAGS} ${LDLIBS}

build/lib$(PLUGINPREFIX)tascardmx.0.dylib: $(BUILD_DMXOBJECTS) build/lib$(PLUGINPREFIX)tascar.0.dylib
	$(CXX) -dynamiclib -install_name lib$(PLUGINPREFIX)tascardmx.0.dylib -current_version $(DYLIBCURVERSION) -compatibility_version $(SOVERSION) -o $@ $^ ${LDFLAGS} ${LDLIBS}

build/lib$(PLUGINPREFIX)tascargui-$(LIBVERSION).dll: LDLIBS += $(GTK_LIBS)
build/lib$(PLUGINPREFIX)tascargui-$(LIBVERSION).dll: $(BUILD_GUIOBJECTS) build/lib$(PLUGINPREFIX)tascar-$(LIBVERSION).dll
	$(CXX) -shared -o $@ $^ ${LDFLAGS} ${LDLIBS}

clean:
	rm -Rf *~ src/*~ build doc/html

.PHONY : doc test gui

testbin: build/test_proc

build/test_proc: build/.directory

build/test_%: src/test_%.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $< $(LDFLAGS) -o $@ $(LDLIBS)

doc:
	cd doc && sed -e 's/PROJECT.NUMBER.*=.*/&'`cat ../version`'/1' doxygen.cfg > .temp.cfg && doxygen .temp.cfg
	rm -Rf doc/.temp.cfg

build/%.mk: src/%.cc
	$(CPP) $(CPPFLAGS) $(CXXFLAGS) -MM -MF $(@:.o=.mk) $<
	printf "build/" > $(@).x
	cat $@ >> $(@).x
	mv $(@).x $@

%: %.o
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(LDLIBS) $^ -o $@

build/%.o: src/%.cc include/%.h
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

build/pugixml.o: ../external_libs/pugixml-1.11.4/src/pugixml.cpp ../external_libs/pugixml-1.11.4/src/pugixml.hpp ../external_libs/pugixml-1.11.4/src/pugiconfig.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

build/%.so: build/%.so.$(LIBVERSION)
	rm -f $@; ln -s $(subst build/,,$<) $@

build/%.dll: build/%-$(LIBVERSION).dll
	rm -f $@; ln -s $(subst build/,,$<) $@

build/%.dylib: build/%.0.dylib
	rm -f $@; ln -s $(subst build/,,$<) $@

fullversion:
	echo $(FULLVERSION) >$@

# Local Variables:
# compile-command: "make"
# End:
