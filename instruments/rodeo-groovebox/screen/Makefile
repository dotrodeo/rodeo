# rodeo-groovebox's screen on raylib (src/main.cpp).
#
#   make raylib       on the Pi, once: raylib for its DRM platform (OpenGL ES 2,
#                     straight to HDMI); about 20 minutes on a Zero W
#   make              on the Pi: the screen, against that raylib
#   make desktop      on a Mac or Linux desktop, against an installed raylib
#                     (brew install raylib; pkg-config finds it)
#   SECONDS=20 ./groovebox-screen   measure the frame rate for 20 s and quit
RAYLIB     ?= $(HOME)/raylib
RAYLIB_TAG ?= 5.5
CXXFLAGS   += -std=gnu++17 -O2 -Wall

all: CXXFLAGS += -DPLATFORM_DRM_BUILD

.PHONY: all desktop raylib clean
all: groovebox-screen

groovebox-screen: src/main.cpp src/link.h
	$(CXX) $(CXXFLAGS) -I $(RAYLIB)/src $< -o $@ $(RAYLIB)/src/libraylib.a \
	    -lGLESv2 -lEGL -lgbm -ldrm -lasound -lpthread -lrt -lm -ldl

desktop: src/main.cpp
	$(CXX) $(CXXFLAGS) $< -o groovebox-screen $$(pkg-config --cflags --libs raylib)

raylib:
	test -d $(RAYLIB) || git clone --depth 1 --branch $(RAYLIB_TAG) https://github.com/raysan5/raylib.git $(RAYLIB)
	$(MAKE) -C $(RAYLIB)/src PLATFORM=PLATFORM_DRM GRAPHICS=GRAPHICS_API_OPENGL_ES2

clean:
	$(RM) groovebox-screen
