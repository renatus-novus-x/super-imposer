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
             -framework CoreFoundation -framework OpenGL \
             -framework AVFoundation -framework CoreMedia \
             -framework CoreVideo

all: super-imposer-mac demo_earth_mac

# Dear ImGui (vendored in ../third_party/imgui) is used only by the
# settings window of the GUI mode; see ../shared/gui.cpp. The macOS
# settings window has a legacy OpenGL 2.1 context (like the composite
# output), so the OpenGL2 backend is the one compiled here.
IMGUI_SRCS = ../third_party/imgui/imgui.cpp ../third_party/imgui/imgui_draw.cpp \
             ../third_party/imgui/imgui_tables.cpp \
             ../third_party/imgui/imgui_widgets.cpp \
             ../third_party/imgui/backends/imgui_impl_glfw.cpp \
             ../third_party/imgui/backends/imgui_impl_opengl2.cpp

super-imposer-mac: src/main_mac.mm src/capture_macos.mm src/capture_macos.h \
                   src/camera_avfoundation.mm ../shared/camera.h \
                   ../shared/gui.cpp ../shared/gui.h $(IMGUI_SRCS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../shared -I../third_party/imgui \
	    -I../third_party/imgui/backends \
	    src/main_mac.mm src/capture_macos.mm src/camera_avfoundation.mm \
	    ../shared/gui.cpp $(IMGUI_SRCS) \
	    -o $@ $(LIBDIRS) -lglfw $(FRAMEWORKS)


# Demo source: the Earth from space, fixed-function OpenGL only
# (legacy context, like the composite output).  Textures are copied
# next to the executable (assets/).
demo_earth_mac: ../tools/demo_earth.cpp ../tools/stb_image.h
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I../tools ../tools/demo_earth.cpp \
	    -o $@ $(LIBDIRS) -lglfw -framework OpenGL
	cp -r ../tools/assets assets

clean:
	rm -f super-imposer-mac demo_earth_mac
	rm -rf assets

.PHONY: all clean
