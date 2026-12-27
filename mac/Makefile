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

VERSION := $(shell sed -n 's/.*SUPER_IMPOSER_VERSION "\([^"]*\)".*/\1/p' ../shared/version.h)

all: super-imposer.app demo-earth.app

# Bare binaries only (no bundles): make bare
bare: super-imposer-mac demo_earth_mac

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

# --- .app bundles ---------------------------------------------------
# Both apps are ad-hoc signed. GLFW is bundled into
# Contents/Frameworks so the apps run without Homebrew. The version
# in Info.plist comes from shared/version.h (single source).

super-imposer.icns: ../docs/images/icon.png
	rm -rf super-imposer.iconset
	mkdir super-imposer.iconset
	# No 16/32 @1x entries: iconutil stores them as legacy ic04/ic05
	# raw data and Finder renders the small icon as noise. The @2x
	# 32/64px PNGs (ic11/ic12) scale down instead.
	for sz in 64 128 256; do \
	  sips -z $$sz $$sz $< --out super-imposer.iconset/icon_$${sz}x$${sz}.png >/dev/null; \
	done
	for sz in 16 32 64 128; do \
	  d=$$((sz*2)); \
	  sips -z $$d $$d $< --out super-imposer.iconset/icon_$${sz}x$${sz}@2x.png >/dev/null; \
	done
	iconutil -c icns super-imposer.iconset -o $@
	rm -rf super-imposer.iconset

# $(1)=bundle dir $(2)=bare binary $(3)=executable name $(4)=bundle id
# $(5)=display name $(6)=extra plist entries (file) or empty
define make_app
	rm -rf $(1)
	mkdir -p $(1)/Contents/MacOS $(1)/Contents/Resources $(1)/Contents/Frameworks
	cp $(2) $(1)/Contents/MacOS/$(3)
	cp super-imposer.icns $(1)/Contents/Resources/
	cp $(GLFW_PREFIX)/lib/libglfw.3.dylib $(1)/Contents/Frameworks/
	chmod +x $(1)/Contents/MacOS/$(3) $(1)/Contents/Frameworks/libglfw.3.dylib
	old=$$(otool -D $(1)/Contents/Frameworks/libglfw.3.dylib | tail -1); \
	install_name_tool -id @executable_path/../Frameworks/libglfw.3.dylib \
	    $(1)/Contents/Frameworks/libglfw.3.dylib; \
	install_name_tool -change "$$old" \
	    @executable_path/../Frameworks/libglfw.3.dylib \
	    $(1)/Contents/MacOS/$(3)
	{ \
	  echo '<?xml version="1.0" encoding="UTF-8"?>'; \
	  echo '<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">'; \
	  echo '<plist version="1.0"><dict>'; \
	  echo '<key>CFBundleName</key><string>$(5)</string>'; \
	  echo '<key>CFBundleDisplayName</key><string>$(5)</string>'; \
	  echo '<key>CFBundleExecutable</key><string>$(3)</string>'; \
	  echo '<key>CFBundleIdentifier</key><string>$(4)</string>'; \
	  echo '<key>CFBundleIconFile</key><string>super-imposer</string>'; \
	  echo '<key>CFBundlePackageType</key><string>APPL</string>'; \
	  echo '<key>CFBundleShortVersionString</key><string>$(VERSION)</string>'; \
	  echo '<key>CFBundleVersion</key><string>$(VERSION)</string>'; \
	  echo '<key>LSMinimumSystemVersion</key><string>$(MACOSX_DEPLOYMENT_TARGET)</string>'; \
	  echo '<key>NSHighResolutionCapable</key><true/>'; \
	  if [ -n "$(6)" ]; then cat $(6); fi; \
	  echo '</dict></plist>'; \
	} > $(1)/Contents/Info.plist
	codesign --force --sign - $(1)/Contents/Frameworks/libglfw.3.dylib
	codesign --force --sign - $(1)
endef

super-imposer.app: super-imposer-mac super-imposer.icns Info.plist.extra
	$(call make_app,$@,super-imposer-mac,super-imposer,io.github.renatus-novus-x.super-imposer,super-imposer,Info.plist.extra)
	mkdir -p $@/Contents/Resources/ja.lproj $@/Contents/Resources/en.lproj
	printf '"NSCameraUsageDescription" = "UVCカメラ入力（HDMIキャプチャ）を背景映像として取り込むために使用します。";\n' \
	    > $@/Contents/Resources/ja.lproj/InfoPlist.strings
	printf '"NSCameraUsageDescription" = "Used to capture a UVC camera input (HDMI capture) as the background picture.";\n' \
	    > $@/Contents/Resources/en.lproj/InfoPlist.strings
	codesign --force --sign - $@

demo-earth.app: demo_earth_mac super-imposer.icns
	$(call make_app,$@,demo_earth_mac,demo-earth,io.github.renatus-novus-x.demo-earth,demo-earth,)
	cp -r ../tools/assets $@/Contents/Resources/assets
	codesign --force --sign - $@

clean:
	rm -f super-imposer-mac demo_earth_mac super-imposer.icns
	rm -rf assets super-imposer.app demo-earth.app

.PHONY: all bare clean
