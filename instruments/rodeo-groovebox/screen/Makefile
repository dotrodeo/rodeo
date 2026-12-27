# rodeo-groovebox's screen on raylib (src/main.cpp).
#
#   make raylib       on the Pi, once: raylib for its DRM platform (OpenGL ES 2,
#                     straight to HDMI); about 20 minutes on a Zero W
#   make              on the Pi: the screen, against that raylib
#   make desktop      on a Mac or Linux desktop, against an installed raylib
#                     (brew install raylib; pkg-config finds it)
#   SECONDS=20 ./groovebox-screen   measure the frame rate for 20 s and quit
#
# Updating the Pi: ./pi-update.sh, from a machine with this checkout and the Pi's
# SSH key. It builds here (./pi-build.sh, which uses `make pi`), not on the Pi, and
# --test tries a build without keeping it. See its header.
RAYLIB     ?= $(HOME)/raylib
RAYLIB_TAG ?= 5.5
CXXFLAGS   += -std=gnu++17 -O2 -Wall

all: CXXFLAGS += -DPLATFORM_DRM_BUILD -I /usr/include/libdrm

.PHONY: all pi desktop raylib clean
all: groovebox-screen

LINK = -lGLESv2 -lEGL -lgbm -ldrm -lasound -lpthread -lrt -lm -ldl

groovebox-screen: src/main.cpp src/link.h src/audio.h
	$(CXX) $(CXXFLAGS) -I $(RAYLIB)/src $< -o $@ $(RAYLIB)/src/libraylib.a $(LINK)

# the same, cross-compiled: pi-build.sh passes the compiler, raylib and SYSROOT
pi: CXXFLAGS += -DPLATFORM_DRM_BUILD -I $(SYSROOT)/usr/include/libdrm
pi: build/groovebox-screen
build/groovebox-screen: src/main.cpp src/link.h src/audio.h Makefile pi-build.sh $(RAYLIB)/src/libraylib.a
	@mkdir -p build
	$(CXX) $(CXXFLAGS) -I $(RAYLIB)/src $< -o $@ $(RAYLIB)/src/libraylib.a $(LINK)

desktop: src/main.cpp
	$(CXX) $(CXXFLAGS) $< -o groovebox-screen $$(pkg-config --cflags --libs raylib)

raylib:
	test -d $(RAYLIB) || git clone --depth 1 --branch $(RAYLIB_TAG) https://github.com/raysan5/raylib.git $(RAYLIB)
	$(MAKE) -C $(RAYLIB)/src PLATFORM=PLATFORM_DRM GRAPHICS=GRAPHICS_API_OPENGL_ES2

clean:
	$(RM) groovebox-screen build/groovebox-screen
