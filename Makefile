# Minimal prototype build (Linux / X11).
#
# GLFW is taken from the persistent prefix in this VM
# (~/workspace/tools/glfw/prefix, extracted .deb packages).
# On a machine with a system GLFW, override: make GLFW_PREFIX=/usr
GLFW_PREFIX ?= $(HOME)/workspace/tools/glfw/prefix
XCOMP_PREFIX ?= $(HOME)/workspace/tools/libxcomposite/prefix

CXX      ?= g++
CXXFLAGS ?= -O2 -std=c++17 -Wall
INCLUDES  = -I$(GLFW_PREFIX)/usr/include -I$(XCOMP_PREFIX)/usr/include
LIBDIRS   = -L$(GLFW_PREFIX)/usr/lib/x86_64-linux-gnu \
            -Wl,-rpath,$(GLFW_PREFIX)/usr/lib/x86_64-linux-gnu \
            -L$(XCOMP_PREFIX)/usr/lib/x86_64-linux-gnu

all: super-imposer test_source demo_earth

# Dear ImGui (vendored in third_party/imgui) is used only by the
# settings window of the GUI mode; see shared/gui.cpp.
IMGUI_SRCS = third_party/imgui/imgui.cpp third_party/imgui/imgui_draw.cpp \
             third_party/imgui/imgui_tables.cpp \
             third_party/imgui/imgui_widgets.cpp \
             third_party/imgui/backends/imgui_impl_glfw.cpp \
             third_party/imgui/backends/imgui_impl_opengl3.cpp

super-imposer: src/main.cpp src/capture_x11.cpp src/capture_x11.h \
               shared/gui.cpp shared/gui.h $(IMGUI_SRCS)
	$(CXX) $(CXXFLAGS) $(INCLUDES) -Ishared -Ithird_party/imgui \
	    -Ithird_party/imgui/backends \
	    src/main.cpp src/capture_x11.cpp shared/gui.cpp $(IMGUI_SRCS) \
	    -o $@ $(LIBDIRS) -lglfw -lGL -lX11 -lXext -lXcomposite

test_source: tools/test_source.cpp
	$(CXX) $(CXXFLAGS) tools/test_source.cpp -o $@ -lX11

# Demo source: the Earth from space, fixed-function OpenGL only.
# Textures are copied next to the executable (assets/).
# GLU (headers + library) is taken from the persistent freeglut
# prefix in this VM when present; on a machine with system GL/GLU
# development packages the extra paths are simply unused.
GLU_PREFIX ?= $(HOME)/workspace/tools/freeglut
demo_earth: tools/demo_earth.cpp tools/stb_image.h
	$(CXX) $(CXXFLAGS) $(INCLUDES) -I$(GLU_PREFIX)/usr/include -Itools \
	    tools/demo_earth.cpp \
	    -o $@ $(LIBDIRS) \
	    -L$(GLU_PREFIX)/usr/lib/x86_64-linux-gnu \
	    -Wl,-rpath,$(GLU_PREFIX)/usr/lib/x86_64-linux-gnu \
	    -lglfw -lGL -lGLU
	cp -r tools/assets assets

clean:
	rm -f super-imposer test_source demo_earth
	rm -rf assets

.PHONY: all clean
