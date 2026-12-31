# Titulo Xbox 360 do Red Ball 4 (xexkit, sem XDK da Microsoft).
# Uso: ./build.sh   (ou: . ../toolchain/env.sh && make)
XEXKIT     ?= ../toolchain/xexkit
TITLE      := redball4
TITLE_SRC  := src/plataforma_xbox.c ../motor/src/rb4.c \
              ../motor/src/rb4_audio.c
TITLE_TOML := xex.toml
TITLE_FLAGS := -I../motor/src -O3 -std=gnu99 -Wall -Wextra \
               -Werror=format -Werror=format-extra-args \
               -Wno-unused-parameter
BUILD      := ../build

all: title
include $(XEXKIT)/mk/xexkit.mk

clean:
	rm -rf $(BUILD)/redball4 $(BUILD)/xexkit

.PHONY: all clean
