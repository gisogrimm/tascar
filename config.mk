# variables:
VERSION=0.239.3

# Set to 1 to build against system-provided libmysofa / gtest / gmock
# instead of the copies bundled under external_libs/. See the top-level
# Makefile for the full description.
USE_SYSTEM_LIBS ?= 0
ifeq ($(USE_SYSTEM_LIBS),1)
  USE_BUNDLED_LIBMYSOFA = DO_NOT_USE
  USE_BUNDLED_LIBLSL = DO_NOT_USE
endif

# Platform probes. This file is included by the top-level makefile and by
# every sub-makefile, and all probe results are exported at the end of
# this file. Each probe is therefore only executed when its value was not
# inherited from a parent make: the top-level make runs them once per
# build, and sub-makes reuse the results instead of re-running the shell
# commands. Values set in the environment or on the command line are
# respected and suppress the corresponding probe.
ifeq ($(origin ARCH),undefined)
ARCH := $(shell uname -m)
# On Windows for ARM, msys2 uname -m wrongly reports x86_64, but uname -s
# reports something like MINGW64_NT-10.0-26200-ARM64. Override ARCH to
# arm64 when the output of uname -s ends with ARM64.
ifeq "x$(ARCH)" "xx86_64"
  ifneq (,$(findstring ARM64,$(shell uname -s)))
    ARCH:=arm64
  endif
endif
endif

CXXFLAGS += -Wall -Wextra -Wdeprecated-declarations -Wno-psabi -std=c++17 -pthread	\
-ggdb -fno-finite-math-only -Wno-psabi
# clang warns about the unused private field _dummy[] in the bundled
# zita-resampler headers; GCC does not know this option and silently
# ignores unknown -Wno- options:
CXXFLAGS += -Wno-unused-private-field
# -Wconversion
# -Werror

ifeq ($(OS),Windows_NT)
  DLLEXT=.dll
else
ifeq ($(origin UNAME_S),undefined)
UNAME_S := $(shell uname -s)
endif
ifeq ($(UNAME_S),Linux)
  DLLEXT=.so
  EXTERNALS +=  alsa
  CXXFLAGS += -fext-numeric-literals
else
  DLLEXT=.dylib
endif
endif


ifeq "$(ARCH)" "x86_64"
  CXXFLAGS += -msse -msse2 -mfpmath=sse
  ifneq "$(UNAME_S)" "Darwin"
    CXXFLAGS += -ffast-math -fopenmp
  endif
endif

CPPFLAGS += -std=c++17
PREFIX ?= /usr/local

# Development builds derive FULLVERSION from Git metadata so local builds
# include the commit count, commit hash and dirty state. Release/package builds
# from source tarballs may not have a .git directory so allow callers to disable
# this and use the upstream VERSION directly.
DERIVE_VERSION_FROM_GIT ?= 1
ifeq ($(DERIVE_VERSION_FROM_GIT),1)
  # The git probes are skipped when the values are inherited from a parent
  # make (they are exported at the end of this file), so they run once per
  # build instead of once per sub-make. A side effect is that the version
  # string is now guaranteed to be identical in all sub-makes of a build.
  # If the source tree contains modifications, append "-modified" to the version string.
  # But ignore alleged symlink modifications detected on Github Windows runners.
  ifeq ($(origin GITMODIFIED),undefined)
  GITMODIFIED:=$(shell test -z "`git status --porcelain -uno | grep -v T.external_libs/libmysofa-1.3.2/share/default.sofa | grep -v D.libtascar/tascar`" || echo "-modified")
  endif
  ifeq ($(origin COMMITHASH),undefined)
  COMMITHASH:=$(shell git log -1 --abbrev=7 --pretty='format:%h')
  endif
  ifeq ($(origin LATEST_RELEASETAG),undefined)
  LATEST_RELEASETAG:=$(shell git tag -l "release*" |tail -1)
  endif
  ifeq ($(origin COMMIT_SINCE_RELEASE),undefined)
  COMMIT_SINCE_RELEASE:=$(shell git rev-list --count $(LATEST_RELEASETAG)..)
  endif
  FULLVERSION=$(VERSION).$(COMMIT_SINCE_RELEASE)-$(COMMITHASH)$(GITMODIFIED)
else
  FULLVERSION := $(VERSION)
endif

# Bake the plugin search path into libtascar so dlopen() finds plugins
# installed under $(LIBDIR)/$(PLUGIN_LIB_SUBDIR)/ at runtime. See the top-level
# Makefile for PLUGIN_LIB_SUBDIR.
ifneq ($(strip $(PLUGIN_LIB_SUBDIR)),)
  CXXFLAGS += -DTASCAR_DEFAULT_PLUGINDIR='"$(LIBDIR)/$(PLUGIN_LIB_SUBDIR)/"'
endif

mkfile_name := $(abspath $(lastword $(MAKEFILE_LIST)))
mkfile_path := $(subst $(notdir $(mkfile_name)),,$(mkfile_name))

#HAS_LSL:=$(shell $(mkfile_path)/check_for_lsl)
#ifeq "$(UNAME_S)" "Darwin"
#HAS_LSL = no
#else
#HAS_LSL = yes
#endif
HAS_LSL = yes

# Feature detection. These are the most expensive probes of this file -
# check_for_openmha and check_for_nlohmann each compile a test program -
# so, like the git probes above, they are skipped when the value is
# inherited from a parent make. Any of them can be overridden by setting
# the variable in the environment or on the command line.
ifeq ($(origin HAS_OPENMHA),undefined)
HAS_OPENMHA:=$(shell $(mkfile_path)/check_for_openmha)
endif
ifeq ($(origin HAS_OPENCV2),undefined)
HAS_OPENCV2:=$(shell $(mkfile_path)/check_for_opencv2)
endif
ifeq ($(origin HAS_OPENCV4),undefined)
HAS_OPENCV4:=$(shell $(mkfile_path)/check_for_opencv4)
endif
ifeq ($(origin HAS_WEBKIT),undefined)
HAS_WEBKIT:=$(shell $(mkfile_path)/check_for_webkit)
endif
ifeq ($(origin HAS_MOSQUITTO),undefined)
HAS_MOSQUITTO:=$(shell pkg-config libmosquitto && echo "yes" || echo "no")
endif
ifeq ($(origin HAS_NLOHMANN),undefined)
HAS_NLOHMANN:=$(shell $(mkfile_path)/check_for_nlohmann)
endif

BUILD_DIR = build
SOURCE_DIR = src

export VERSION
export SOURCE_DIR
export BUILD_DIR
export CXXFLAGS
export ARCH
export UNAME_S
export GITMODIFIED
export COMMITHASH
export LATEST_RELEASETAG
export COMMIT_SINCE_RELEASE
export HAS_LSL
export HAS_OPENMHA
export HAS_OPENCV2
export HAS_WEBKIT
export HAS_MOSQUITTO
export HAS_NLOHMANN
