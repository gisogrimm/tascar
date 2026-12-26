PREFIX ?= /usr/local
LIBDIR ?= $(PREFIX)/lib
BINDIR ?= $(PREFIX)/bin
INCDIR ?= $(PREFIX)/include/tascar
DESTDIR ?=

# USE_SYSTEM_LIBS selects between the system-provided libmysofa / gtest /
# gmock and the copies bundled under external_libs/. Distributors that
# package tascar alongside their own copies of these libraries should
# enable it; upstream developer builds keep it off so the bundled,
# version-pinned copies are used.
# The variable itself (default 0) is defined in config.mk, which is
# included below before the first conditional that tests it. It can be
# set in config.mk, in the environment or on the command line
# (make USE_SYSTEM_LIBS=1); all sub-makes include config.mk themselves,
# so the setting is honored consistently at every level.

# Subdirectory of $(LIBDIR) used both as the install destination for
# plugin .so files and as the search directory passed to dlopen() at
# runtime. Empty by default - plugins are then installed directly into
# $(LIBDIR) and resolved via the normal ld.so search path.
# Distributors (e.g. debian) can override this to keep plugins out of the main
# library directory, e.g.
#   make PLUGIN_LIB_SUBDIR=tascar-plugins
PLUGIN_LIB_SUBDIR ?=
PLUGIN_INSTALL_DIR = $(DESTDIR)$(LIBDIR)$(if $(strip $(PLUGIN_LIB_SUBDIR)),/$(PLUGIN_LIB_SUBDIR))

# Shared configuration: VERSION/FULLVERSION, USE_SYSTEM_LIBS, compiler and
# linker flags, feature detection (HAS_*). This must be included before
# the first ifeq below that tests USE_SYSTEM_LIBS; otherwise a value set
# in config.mk would be seen by the sub-makes (which include config.mk at
# the top) but not by the conditionals in this file.
include config.mk

# Define modules and documentation modules
MODULES = libtascar apps plugins gui
DOCMODULES = doc manual

# Detect OS
UNAME_S := $(shell uname -s)

# OS-specific settings
ifeq ($(UNAME_S),Linux)
    CMD_INSTALL = install
    LIB_EXT = so
    CMD_LD = ldconfig -n $(DESTDIR)$(LIBDIR)
else ifeq ($(UNAME_S),Darwin)
    CMD_INSTALL = ginstall
    LIB_EXT = dylib
    CMD_LD =
endif

# Mode-dependent configuration (USE_SYSTEM_LIBS is defined in config.mk):
# by default the bundled copies of libmysofa/liblsl/googletest under
# external_libs/ are built as prerequisites and cleaned; with
# USE_SYSTEM_LIBS=1 the system-provided libraries are used instead and
# external_libs/ is neither built nor cleaned.
ifeq ($(USE_SYSTEM_LIBS),1)
LIBTASCAR_DEPS = libtascarver
UNIT_TESTS_DEPS = libtascar
else
LIBTASCAR_DEPS = libtascarver libmysofa liblsl
UNIT_TESTS_DEPS = libtascar googletest
CLEAN_EXTERNALS = $(MAKE) -C external_libs clean
endif

# Default target
all: $(MODULES)

# Dependency order
apps plugins gui: libtascar

alldoc: all $(DOCMODULES)

# Subdirectory recursion
.PHONY: $(MODULES) $(DOCMODULES) coverage
$(MODULES) $(DOCMODULES):
	$(MAKE) -C $@

clean:
	for m in $(MODULES) $(DOCMODULES); do $(MAKE) -C $$m clean; done
	$(MAKE) -C test clean
	$(MAKE) -C examples clean
	$(CLEAN_EXTERNALS)
	$(MAKE) -C packaging/deb clean
	rm -Rf build devkit/Makefile.local devkit/build

# Test targets
# Note: test can not run in multi-threaded mode
test: apps plugins
	$(MAKE) -j 1 -C test
	$(MAKE) -C examples
	$(MAKE) -C devkit -f Makefile.fromrepo

testjack: apps plugins
	$(MAKE) -j 1 -C test jack

libtascarver:
	$(MAKE) -C libtascar ver

# Helper targets for the bundled external libraries. They are defined
# unconditionally so that coverage/allwithcov (which depend on googletest)
# work in either mode; with USE_SYSTEM_LIBS=1 nothing depends on
# libmysofa/liblsl, so they are only built on demand.
libmysofa:
	$(MAKE) -C external_libs libmysofa

liblsl:
	$(MAKE) -C external_libs liblsl

# Google Test integration
googletest:
	$(MAKE) -C external_libs googlemock

libtascar: $(LIBTASCAR_DEPS)

unit-tests: $(patsubst %,%-subdir-unit-tests,$(MODULES))
$(patsubst %,%-subdir-unit-tests,$(MODULES)): $(UNIT_TESTS_DEPS)
	$(MAKE) -C $(@:-subdir-unit-tests=) unit-tests

# Coverage analysis
coverage: googletest unit-tests test testjack
	lcov --capture --directory ./ --output-file coverage.info
	genhtml coverage.info --prefix $$PWD --show-details --demangle-cpp --output-directory $@
	x-www-browser ./coverage/index.html

install: all
	$(CMD_INSTALL) -d $(DESTDIR)$(LIBDIR)
	cp -a libtascar/build/libtascar*.$(LIB_EXT)* $(DESTDIR)$(LIBDIR)/
	$(CMD_INSTALL) -D libtascar/include/*.h -t $(DESTDIR)$(INCDIR)
	$(CMD_INSTALL) -D libtascar/build/*.h -t $(DESTDIR)$(INCDIR)
	$(CMD_INSTALL) -D plugins/build/*.$(LIB_EXT) -t $(PLUGIN_INSTALL_DIR)
	$(CMD_INSTALL) -D apps/build/tascar_* -t $(DESTDIR)$(BINDIR)
	$(CMD_INSTALL) -D gui/build/tascar -t $(DESTDIR)$(BINDIR)
	$(CMD_INSTALL) -D gui/build/tascar_spkcalib -t $(DESTDIR)$(BINDIR)
	$(CMD_LD)

# Documentation examples
docexamples:
	$(MAKE) -C manual/examples

# Packaging targets
pack: $(MODULES) $(DOCMODULES) docexamples unit-tests test
	$(MAKE) -C packaging/deb

packwin:
	$(MAKE) -C packaging/win

releasepack: checkversiontagged checkmodified $(MODULES) $(DOCMODULES) docexamples unit-tests test
	$(MAKE) -C packaging/deb

fastpack: $(MODULES) $(DOCMODULES)
	$(MAKE) -C packaging/deb

checkmodified:
	test -z "`git status --porcelain -uno`"

checkversiontagged:
	test "`git log -1 --abbrev=7 --pretty='format:%h'`" = "`git log -1 --abbrev=7 --pretty='format:%h' release_$(VERSION)`"

releasetag: checkmodified
	git tag -a release_$(VERSION)

allwithcov: googletest
	$(MAKE) LDCOVFLAGS="-fprofile-arcs" GCCCOVFLAGS="-fprofile-arcs -ftest-coverage" COVLIBS="-lgcov" $(MODULES)

cleancov:
	find . -name "*.gcda" -exec rm -f \{\} \;
	rm -Rf coverage
	rm -f coverage.info

homebrew:
	$(MAKE) -C packaging/homebrew install
