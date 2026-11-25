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

all: super-imposer test_source

super-imposer: src/main.cpp src/capture_x11.cpp src/capture_x11.h
	$(CXX) $(CXXFLAGS) $(INCLUDES) src/main.cpp src/capture_x11.cpp \
	    -o $@ $(LIBDIRS) -lglfw -lGL -lX11 -lXext -lXcomposite

test_source: tools/test_source.cpp
	$(CXX) $(CXXFLAGS) tools/test_source.cpp -o $@ -lX11

clean:
	rm -f super-imposer test_source

.PHONY: all clean
