all: build modules

include ../config.mk
include ../rules.mk

#
# main targets:
#
RECEIVERS = omni nsp amb3h0v amb3h3v amb1h0v amb1h1v cardioid hann	\
  vbap vbap3d hoa2d ortf intensityvector vmic chmap hoa2d_fuma		\
  cardioidmod debugpos hoa2d_fuma_hos fakebf wfs hoa3d hoa3d_enc	\
  simplefdn itu51 foaconv hrtf micarray stereo

SOURCES = omni cardioidmod door generic1storder farsrc head

TASCARMODS = system pos2osc sampler pendulum epicycles motionpath	\
  foa2hoadiff route oscevents oscjacktime nearsensor dirgain dummy	\
  matrix hoafdnrot mpu6050track touchosc savegains hrirconv		\
  hossustain rotator orientationmodulator locationmodulator		\
  linearmovement granularsynth fail waitforjackport sleep jackrec	\
  oscserver oscrelay echoc snapangle oscactor oscheadtracker osceog	\
  tonalenhancement systime skyfall accmovement accrotator tuner osclist

TASCARMODSGUI = tracegui simplecontroller timedisplay geopresets	\
  transportgui lightcolorpicker datalogging sendsvg

AUDIOPLUGINS = delay dummy gate hannenv identity lipsync		\
  lipsync_paper lookatme metronome onsetdetector sine sndfile spksim	\
  gainramp pulse pink dumplevels feedbackdelay bandpass filter		\
  level2osc const noise loopmachine pos2osc gain sndfileasync		\
  addchannel tubesim spkcalib sessiontime flanger timestamp		\
  burglatticelpc fence transportramp allpass bandlevel2osc level2hsv	\
  ringmodulator reclevelanalyzer pareq4band sawtooth lpcresidual	\
  zitasend zitareceive

MASKPLUGINS = fig8 multibeam sampledgain

ifneq ($(OS),Windows_NT)
UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Linux)
  TASCARMODS += midicc2osc midictl mcuctl mididispatch joystick	\
    qualisystracker ltcgen lightctl ovheadtracker serialheadtracker
  AUDIOPLUGINS += simplesynth
endif
ifeq ($(UNAME_S),Darwin)
  TASCARMODS += ltcgen	 serialheadtracker mididispatch midicc2osc midictl mcuctl lightctl
#  ovheadtracker
endif
endif

ifeq "$(HAS_OPENCV2)" "yes"
GLABSENSORS += trackir
CXXFLAGS += -DHAS_OPENCV2
endif
ifeq "$(HAS_OPENCV4)" "yes"
GLABSENSORS += trackir
CXXFLAGS += -DHAS_OPENCV4
endif
# trackir requires opencv2, which is not available on Ubuntu 20.04


ifeq "$(HAS_LSL)" "yes"
CXXFLAGS += -DHAS_LSL
TASCARMODS += lsljacktime lslactor levels2osc pos2lsl osc2lsl lsllist
AUDIOPLUGINS += speechactivity periodogram
TASCARMODSGUI += waitforlslstream lsl2osc

ifneq ($(OS),Windows_NT)
# on Windows do not compile glabsensors:
TASCARMODSGUI += glabsensors
GLABSENSORS += smiley emergency espheadtracker	\
  qualisys jackstatus
endif

ifeq ($(UNAME_S),Linux)
GLABSENSORS += midicc serial oscthreshold eog
endif

endif

ifeq "$(HAS_OPENMHA)" "yes"
#AUDIOPLUGINS +=  openmha
endif

#
RECEIVERMODS = $(patsubst %,build/$(PLUGINPREFIX)tascarreceiver_%$(DLLEXT),$(RECEIVERS))

SOURCEMODS = $(patsubst %,build/$(PLUGINPREFIX)tascarsource_%$(DLLEXT),$(SOURCES))

TASCARMODDLLS = $(patsubst %,build/$(PLUGINPREFIX)tascar_%$(DLLEXT),$(TASCARMODS))
TASCARMODDLLSGUI = $(patsubst %,build/$(PLUGINPREFIX)tascar_%$(DLLEXT),$(TASCARMODSGUI))

AUDIOPLUGINDLLS = $(patsubst %,build/$(PLUGINPREFIX)tascar_ap_%$(DLLEXT),$(AUDIOPLUGINS))

MASKPLUGINDLLS = $(patsubst %,build/$(PLUGINPREFIX)tascar_mask_%$(DLLEXT),$(MASKPLUGINS))

GLABSENSORDLLS = $(patsubst %,build/$(PLUGINPREFIX)glabsensor_%$(DLLEXT),$(GLABSENSORS))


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

TASCARVERSION=$(FULLVERSION)

TASCARLIB = -ltascar
TASCARDMXLIB = -ltascardmx
TASCARGUILIB = -ltascargui

CXXFLAGS += $(GTKDEF) $(LTRDEF)
# add libtascar/src for main headers, and libtascar/build for version number:
CXXFLAGS += -I../libtascar/include -I../libtascar/build
LDFLAGS += -L../libtascar/build
CXXFLAGS += -DTASCARVERSION="\"$(TASCARVERSION)\""

CXXFLAGS += -fpic
EXTERNALS = jack xerces-c liblo sndfile fftw3f samplerate

# Precompute the pkg-config results once per flag variant at parse time.
# A $(shell) inside the recursively-expanded CXXFLAGS/LDLIBS re-executes on
# every expansion, which meant two pkg-config runs for every single plugin
# (compile and link); with immediate (:=) variables pkg-config runs once
# per variant, here. The variants correspond to the "EXTERNALS +="
# additions of the individual plugin targets below.
EXT_CFLAGS := $(shell pkg-config --cflags $(EXTERNALS))
EXT_LIBS := $(shell pkg-config --libs $(EXTERNALS))
GTKMM_CFLAGS := $(shell pkg-config --cflags gtkmm-3.0)
GTKMM_LIBS := $(shell pkg-config --libs gtkmm-3.0)
GSL_CFLAGS := $(shell pkg-config --cflags gsl)
GSL_LIBS := $(shell pkg-config --libs gsl)
EIGEN3_CFLAGS := $(shell pkg-config --cflags eigen3)
EIGEN3_LIBS := $(shell pkg-config --libs eigen3)
# ltc is optional; suppress the pkg-config error when it is not installed
# (tascar_ltcgen then fails at link time, as before):
LTC_CFLAGS := $(shell pkg-config --cflags ltc 2>/dev/null)
LTC_LIBS := $(shell pkg-config --libs ltc 2>/dev/null)

CXXFLAGS += $(EXT_CFLAGS)
LDLIBS += $(EXT_LIBS)

LDLIBS += -ldl $(TASCARLIB)

modules: $(RECEIVERMODS) $(SOURCEMODS) $(TASCARMODDLLS) $(TASCARMODDLLSGUI) $(AUDIOPLUGINDLLS) $(MASKPLUGINDLLS) $(GLABSENSORDLLS)

clean:
	rm -Rf *~ src/*~ build doc/html

.PHONY : doc

$(TASCARMODDLLSGUI) $(GLABSENSORDLLS): CXXFLAGS += -I./build $(GTKMM_CFLAGS)
$(TASCARMODDLLSGUI) $(GLABSENSORDLLS): LDLIBS += $(TASCARGUILIB) $(GTKMM_LIBS)

ifeq ($(OS),Windows_NT)
$(TASCARMODDLLSGUI) $(GLABSENSORDLLS): LDLIBS += -lsigc-2.0
endif


build/$(PLUGINPREFIX)glabsensor_%$(DLLEXT): CXXFLAGS += $(GTKMM_CFLAGS)
build/$(PLUGINPREFIX)glabsensor_%$(DLLEXT): LDLIBS += $(GTKMM_LIBS)


ifeq "$(HAS_LSL)" "yes"
build/$(PLUGINPREFIX)glabsensor_%$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascar_lsllist$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascar_ap_periodogram$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascar_ap_speechactivity$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascar_lsl2osc$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascar_datalogging$(DLLEXT):  LDLIBS += $(LSLLIBS)
build/$(PLUGINPREFIX)tascar_lsljacktime$(DLLEXT) build/$(PLUGINPREFIX)tascar_pos2lsl$(DLLEXT) build/$(PLUGINPREFIX)tascar_levels2osc$(DLLEXT) build/$(PLUGINPREFIX)tascar_lslactor$(DLLEXT) build/$(PLUGINPREFIX)tascar_osc2lsl$(DLLEXT): LDLIBS+=$(LSLLIBS)
endif

build/$(PLUGINPREFIX)tascar_ap_lipsync$(DLLEXT): LDLIBS+=-lfftw3f
build/$(PLUGINPREFIX)tascar_ap_lipsync_paper$(DLLEXT): LDLIBS+=-lfftw3f
build/$(PLUGINPREFIX)tascar_ap_openmha$(DLLEXT): LDLIBS+=-lopenmha
build/$(PLUGINPREFIX)tascar_datalogging$(DLLEXT): LDLIBS += -lmatio
build/$(PLUGINPREFIX)tascar_datalogging$(DLLEXT): build/datalogging_glade.h
# (the "EXTERNALS += fftw3f" line for tascar_hossustain was dropped: fftw3f
# is already part of the base EXTERNALS, so the addition never changed
# anything)
build/$(PLUGINPREFIX)tascar_lightctl$(DLLEXT) build/$(PLUGINPREFIX)tascar_ovheadtracker$(DLLEXT) build/$(PLUGINPREFIX)tascar_serialheadtracker$(DLLEXT): LDLIBS+=$(TASCARDMXLIB)
build/$(PLUGINPREFIX)tascar_ltcgen$(DLLEXT): CXXFLAGS += $(LTC_CFLAGS)
build/$(PLUGINPREFIX)tascar_ltcgen$(DLLEXT): LDLIBS += $(LTC_LIBS)
build/$(PLUGINPREFIX)tascar_simplecontroller$(DLLEXT): build/simplecontroller_glade.h
build/$(PLUGINPREFIX)tascar_timedisplay$(DLLEXT): build/timedisplay_glade.h
build/$(PLUGINPREFIX)tascar_waitforlslstream$(DLLEXT): LDLIBS+=$(LSLLIBS)
build/$(PLUGINPREFIX)tascarreceiver_hoa2d$(DLLEXT): LDLIBS+=-lfftw3f
build/$(PLUGINPREFIX)tascarreceiver_hoa3d$(DLLEXT): CXXFLAGS += $(GSL_CFLAGS) $(EIGEN3_CFLAGS)
build/$(PLUGINPREFIX)tascarreceiver_hoa3d$(DLLEXT): LDLIBS += $(GSL_LIBS) $(EIGEN3_LIBS)
build/$(PLUGINPREFIX)tascarreceiver_hoa3d_enc$(DLLEXT): CXXFLAGS += $(GSL_CFLAGS)
build/$(PLUGINPREFIX)tascarreceiver_hoa3d_enc$(DLLEXT): LDLIBS += $(GSL_LIBS)

ifeq "$(HAS_OPENCV2)" "yes"
OPENCV_CFLAGS := $(shell pkg-config --cflags opencv)
OPENCV_LIBS := $(shell pkg-config --libs opencv)
build/$(PLUGINPREFIX)glabsensor_trackir$(DLLEXT): CXXFLAGS += $(OPENCV_CFLAGS)
build/$(PLUGINPREFIX)glabsensor_trackir$(DLLEXT): LDLIBS += $(OPENCV_LIBS)
endif
ifeq "$(HAS_OPENCV4)" "yes"
OPENCV4_CFLAGS := $(shell pkg-config --cflags opencv4)
OPENCV4_LIBS := $(shell pkg-config --libs opencv4)
build/$(PLUGINPREFIX)glabsensor_trackir$(DLLEXT): CXXFLAGS += $(OPENCV4_CFLAGS)
build/$(PLUGINPREFIX)glabsensor_trackir$(DLLEXT): LDLIBS += $(OPENCV4_LIBS)
endif

build/$(PLUGINPREFIX)tascar_transportgui$(DLLEXT): build/transportgui_glade.h

build/glabsensors.o: CXXFLAGS += $(GTKMM_CFLAGS)
build/glabsensors.o: build/glabsensors_glade.h
build/$(PLUGINPREFIX)tascar_glabsensors$(DLLEXT): build/glabsensors_glade.h
build/$(PLUGINPREFIX)tascar_glabsensors$(DLLEXT): build/glabsensorplugin.o build/glabsensors_glade.h src/glabsensorplugin.h
build/$(PLUGINPREFIX)tascar_glabsensors$(DLLEXT): LDLIBS += $(LSLLIBS) build/glabsensorplugin.o

build/$(PLUGINPREFIX)tascarreceiver_%$(DLLEXT): src/receivermod_%.cc
	$(CXX) -shared -o $@ $< $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/$(PLUGINPREFIX)tascarsource_%$(DLLEXT): src/tascarsource_%.cc
	$(CXX) -shared -o $@ $< $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/$(PLUGINPREFIX)tascar_%$(DLLEXT): src/tascarmod_%.cc
	$(CXX) -shared -o $@ $< $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/$(PLUGINPREFIX)tascar_ap_%$(DLLEXT): src/tascar_ap_%.cc
	$(CXX) -shared -o $@ $< $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/$(PLUGINPREFIX)tascar_mask_%$(DLLEXT): src/tascar_mask_%.cc
	$(CXX) -shared -o $@ $< $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/$(PLUGINPREFIX)glabsensor_%$(DLLEXT): src/glabsensor_%.cc build/glabsensorplugin.o
	$(CXX) -shared -o $@ $^ $(CPPFLAGS) $(CXXFLAGS) $(LDFLAGS) $(LDLIBS)

build/%_glade.h: src/%.glade
	cat $< | sed 's/tascarversion/$(TASCARVERSION)/g' > $*_glade
	echo "#include <string>" > $@
	xxd -i $*_glade >> $@
	echo "std::string ui_"$*"((const char*)"$*"_glade,(size_t)"$*"_glade_len);" >> $@
	rm -f $*_glade

build/%.o: src/%.cc
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -o $@ -c $^


# Local Variables:
# compile-command: "make"
# End:
