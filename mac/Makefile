# Minimal prototype build (macOS). Build this ON a Mac; it cannot be
# built on the Linux development VM.
#
# Requirements:
#   - Xcode Command Line Tools (clang++)
#   - Homebrew GLFW:  brew install glfw
#
# MACOSX_DEPLOYMENT_TARGET is set to 12.3: that is the floor the
# specification sets for macOS support, because the production
# capture path (ScreenCaptureKit) requires macOS 12.3. The minimal
# code below would run on older systems, but 12.3 keeps the target
# aligned with the spec.
MACOSX_DEPLOYMENT_TARGET ?= 12.3
export MACOSX_DEPLOYMENT_TARGET

GLFW_PREFIX ?= $(shell brew --prefix glfw)

# Plain "=" (not "?="): make's built-in default for CXX is g++, and
# "?=" would not override it. Command-line "make CXX=..." still wins.
CXX       = clang++
CXXFLAGS ?= -O2 -std=c++17 -Wall -mmacosx-version-min=$(MACOSX_DEPLOYMENT_TARGET)
# CGWindowListCreateImage (used by the minimal capture) is deprecated
# since macOS 14 in favor of ScreenCaptureKit. That is a deliberate,
# documented stopgap (see src/capture_macos.h), so silence exactly
# that warning class to keep the build log readable.
CXXFLAGS += -Wno-deprecated-declarations

INCLUDES  = -I$(GLFW_PREFIX)/include
LIBDIRS   = -L$(GLFW_PREFIX)/lib
FRAMEWORKS = -framework Cocoa -framework CoreGraphics \
             -framework CoreFoundation -framework OpenGL

all: super-imposer-mac test_source_mac

super-imposer-mac: src/main_mac.mm src/capture_macos.mm src/capture_macos.h
	$(CXX) $(CXXFLAGS) $(INCLUDES) src/main_mac.mm src/capture_macos.mm \
	    -o $@ $(LIBDIRS) -lglfw $(FRAMEWORKS)

test_source_mac: tools/test_source_mac.mm
	$(CXX) $(CXXFLAGS) tools/test_source_mac.mm \
	    -o $@ -framework Cocoa

clean:
	rm -f super-imposer-mac test_source_mac

.PHONY: all clean
