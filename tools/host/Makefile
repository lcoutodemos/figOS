# The firmware (figOS, its apps, main) on the Mac, or on Windows in MSYS2's clang64 (bin/figos runs it there): see
# README.md.
#   make            build/figos-host
#   make test       goldens + the damage test (test.sh)
#   make sheet      an app extension's contact sheet (build/sheet.png), when one makes one
#   make update-goldens
#   make SIZE=240   the firmware for a 240 × 240 panel (FIG_W = FIG_H = 240) in build-240/: every screen through the 466
#                   reference transform (design/os/multi-size.md, phase 1); make test SIZE=240 runs every scenario with
#                   the damage checks, without goldens (there are none at 240 yet)
#   make SIZE=390   LILYGO T-Encoder Pro (390 x 390 AMOLED and knob), in build-390/
#
# FIGOS is this repository (the OS in components/figos, the reference apps in apps/). ROOT is the ESP-IDF project
# whose firmware is built: its main/ and its apps/ (this repository by default; another project that uses figOS, e.g.
# a product built on figOS with figOS as a submodule, passes its own). APP_DIRS: every app compiled (by default ROOT's apps/* and FIGOS's
# apps/*). An app whose folder has a host.mk is compiled the way that file says (its own sources, an extension in
# host_ext.h's terms, embedded files); any other app: every .c in its folder.
# Windows (make's OS is Windows_NT there, before this file's own OS below): MSYS2 clang64, a static .exe
# (exported: a sub-make sees this file's OS, not Windows')
ifndef WIN
WIN := $(filter Windows_NT,$(OS))
endif
export WIN
EXE := $(if $(WIN),.exe,)
PYTHON ?= python3
export PYTHON
FIGOS := $(abspath $(CURDIR)/../..)
ROOT ?= $(FIGOS)
ROOT := $(abspath $(ROOT))
export ROOT
OS = $(FIGOS)/components/figos
APP_DIRS ?= $(patsubst %/CMakeLists.txt,%,$(sort $(wildcard $(ROOT)/apps/*/CMakeLists.txt $(FIGOS)/apps/*/CMakeLists.txt)))
# every font the OS embeds (assets/fonts/fonts.cmake, written by tools/fonts/build-fonts.py)
FONTS = $(addprefix $(OS)/,$(shell sed -n 's/^ *"\(assets\/[^"]*\)".*/\1/p' $(OS)/assets/fonts/fonts.cmake))
EMBED = $(FONTS)
# the panel's size (the board's: 466 the Waveshare 1.75C, 240 the CrowPanel 1.28); each size builds in its own folder
SIZE ?= 466
ifeq ($(SIZE),466)
B ?= build
SIZE_FLAGS =
else
B ?= build-$(SIZE)
SIZE_FLAGS = -DFIG_W=$(SIZE) -DFIG_H=$(SIZE)
endif
B := $(abspath $(B))

# what's compiled: the OS's drawing, toolkit and system UI; the apps; main (or, for one app, a main of its own).
# (board, audio, net, settings and console are played by src/board_host.c)
OS_SRCS = core/gfx.c core/imu.c core/place.c core/shapes.c core/shapes_ref.c core/text.c core/text_fonts.c core/theme.c \
          ui/spring.c ui/curved_text.c ui/scaling_list.c ui/icons.c ui/list.c ui/widgets.c ui/pill.c ui/circ.c ui/carousel.c ui/dot_dial.c ui/wheels.c ui/mode_dial.c ui/thermo.c ui/ring.c ui/slices.c ui/pad.c ui/dialog.c ui/sheet.c ui/talkbar.c ui/text_edit.c ui/textview.c ui/link_status.c ui/loading.c \
          sys/nav.c sys/rotary.c sys/leds.c sys/os.c sys/home.c sys/qs.c sys/settings_app.c sys/clock.c sys/datetime_ui.c sys/notify.c sys/power.c sys/launcher.c sys/tour.c sys/face.c ui/menu.c ui/top_bar.c ui/app_icon.c sys/settings_icon.c sys/perm.c \
          sys/recovery.c sys/recovery_ui.c sys/store_api.c sys/fig_err.c core/part.c core/recstore.c core/store.c core/logring.c core/hwinfo.c core/cdinfo.c \
          sys/link_ui.c link/link.c link/lk_proto.c link/noise.c link/lk_crypto.c link/lk_store.c link/lk_queue.c link/lk_flash.c third_party/monocypher/monocypher.c
OS_SRCS += core/net_saved.c core/portal_http.c sys/wifi_ui.c third_party/qrcodegen/qrcodegen.c
# figOS Link's network: played by the scenario (link_fake.c, LINK=fake) or real sockets and DNS-SD (link_net.c,
# LINK=real: figos sim --link)
LINK ?= fake
ifeq ($(LINK),real)
OS_SRCS += link/link_net.c
else
OS_SRCS += link/link_fake.c
endif
HOST_SRCS = src/host.c src/host_ext.c src/rtos.c src/board_host.c src/png.c src/probe.c src/sim.c src/textview_test.c src/sys_test.c src/link_test.c \
            src/sem.c src/colour.c src/thread_clock.c src/leds_view.c
HOST_SRCS += src/net_host.c

# One app on its own (bin/figos sim): APP_DIR alone, its sources with src/probe.h forced in (the budgets' counters),
# and a main that registers APP_SYM alone, in place of ROOT's main.c. Without APP_DIR: the whole firmware (main.c).
APP_DIR ?=
APP_SYM ?=
APP_ID ?= app
ifneq ($(APP_DIR),)
APP_DIR := $(abspath $(APP_DIR))
APP_DIRS := $(APP_DIR)
APP_PROBE = -include $(CURDIR)/src/probe.h
MAIN_OBJS = $(B)/app/sim_main.o
else
APP_PROBE =
ifneq ($(MAIN_SRC),)
MAIN_OBJS = $(B)/main/fixture_main.o
else
MAIN_OBJS = $(B)/main/main.o
endif
endif
# make test's firmware: figOS's own tests run a fixture main (src/os_test_main.c: Stopwatch and Timer only), so adding an
# app to main/main.c doesn't move the OS's goldens; a project with its own main and tests tests its main.
ifeq ($(ROOT),$(FIGOS))
TEST_MAIN ?= $(CURDIR)/src/os_test_main.c
endif
# the window (sim): SDL2 when it's installed (brew install sdl2); without it the simulator runs headless
SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null)
SDL_LIBS := $(shell sdl2-config --libs 2>/dev/null)
ifneq ($(SDL_LIBS),)
SDL_CFLAGS += -DHOST_SDL=1
endif
# Windows: a console program (not -mwindows) whose main is host.c's (not SDL2main's), linked statically so it runs
# from any shell with no DLLs to find; the sockets are Winsock's; MinGW's localtime_r and gmtime_r, and a few POSIX
# names (src/win_compat.h)
ifneq ($(WIN),)
ifneq ($(SDL_LIBS),)
SDL_CFLAGS += -DSDL_MAIN_HANDLED
SDL_LIBS := $(filter-out -mwindows -lSDL2main,$(shell sdl2-config --static-libs 2>/dev/null))
endif
WIN_CFLAGS = -D_POSIX_THREAD_SAFE_FUNCTIONS -include $(CURDIR)/src/win_compat.h
WIN_LIBS = -lws2_32
ifneq ($(NET),real)
WIN_LIBS += -static
endif
endif

CC = clang
# what an app sees: the public headers. The OS's own (and a product's app that asks for them: OS_INC in its host.mk) add INC_OS
INC = -I$(CURDIR)/third_party/cJSON -I$(OS)/include -I$(ROOT)/main $(foreach d,$(APP_DIRS),-I$(d))
INC_OS = -I$(OS)/core -I$(OS)/ui -I$(OS)/sys -I$(OS)/link -I$(OS)/third_party/monocypher -I$(OS)
CFLAGS = -std=gnu11 -O2 -g -DHOST=1 $(WIN_CFLAGS) $(SIZE_FLAGS) -I$(CURDIR)/stubs -I$(CURDIR)/src $(INC) -Wall -Wno-unused-function -Wno-unused-variable \
         -Wno-unused-but-set-variable -Wno-missing-braces -Wno-deprecated-declarations
# the firmware's wall clock is the harness's (a fixed date + the fake clock), so TimeText is the same every run
FW_FLAGS = -Dtime=host_time
# the frame loop (os.c) calls the harness's wrappers (the real gfx_begin/gfx_end plus the checks)
LOOP_FLAGS = $(FW_FLAGS) -Dgfx_begin=host_gfx_begin -Dgfx_end=host_gfx_end -Dgfx_skip=host_gfx_skip

# NET=real (the interactive simulator with the network): esp_http_client over libcurl (src/http_curl.c, stubs-net/).
# An app's host.mk adds its own network client to NET_OBJS when NET is real; the tests and scenario runs keep NET=stub.
NET ?= stub
NET_OBJS =
NET_LIBS =
ifeq ($(NET),real)
NET_OBJS += $(B)/http_curl.o $(B)/os_http.o
NET_LIBS += -lcurl
else
NET_OBJS += $(B)/http_host.o
endif
# cJSON (MIT, third_party/cJSON: the version ESP-IDF's espressif/cjson component carries): the OS's HTTPS service
# parses with it, and apps read its trees
NET_OBJS += $(B)/cJSON.o

HDRS = $(wildcard $(OS)/*/*.h) $(wildcard $(OS)/third_party/monocypher/*.h) $(foreach d,$(APP_DIRS),$(wildcard $(d)/*.h))
APP_OBJS =
EXT_OBJS =

# Each app: its host.mk (APP is its folder, APP_B its build folder), or every .c in its folder.
define app_rules
APP := $(1)
APP_B := $(B)/apps/$(notdir $(1))
ifneq ($(wildcard $(1)/host.mk),)
include $(1)/host.mk
else
APP_OBJS += $(patsubst $(1)/%.c,$(B)/apps/$(notdir $(1))/%.o,$(wildcard $(1)/*.c))
$(B)/apps/$(notdir $(1))/%.o: $(1)/%.c $$(HDRS) $(CURDIR)/src/probe.h
	@mkdir -p $$(@D)
	$$(CC) $$(CFLAGS) $$(FW_FLAGS) $$(APP_PROBE) -c $$< -o $$@
endif
endef
$(foreach d,$(APP_DIRS),$(eval $(call app_rules,$(d))))

OBJS = $(addprefix $(B)/os/,$(notdir $(OS_SRCS:.c=.o))) $(APP_OBJS) $(EXT_OBJS) $(MAIN_OBJS) \
       $(addprefix $(B)/,$(notdir $(HOST_SRCS:.c=.o))) $(B)/embed.o $(NET_OBJS)
# Installed apps (sys/wasm_apps.c, design/os/installable-apps.md): WAMR built from components/wamr with the board's
# options (its wamr.mk); src/wasm_test.c is the install path's power-cut test. Windows: not yet (sys/wasm_none.c).
WAMR_DIR := $(FIGOS)/components/wamr
ifeq ($(WIN),)
include $(WAMR_DIR)/wamr.mk
OS_SRCS += sys/wasm_apps.c
HOST_SRCS += src/wasm_test.c
INC_OS += -I$(WAMR_CORE)/iwasm/include
OBJS += $(patsubst $(WAMR_DIR)/%,$(B)/wamr/%.o,$(WAMR_SRCS) $(WAMR_INVOKE))
$(B)/wamr/%.o: $(WAMR_DIR)/%
	@mkdir -p $(@D)
	$(CC) $(WAMR_CFLAGS) -c $< -o $@
else
OS_SRCS += sys/wasm_none.c
endif

all: $(B)/figos-host$(EXE)

# (-lm: Linux keeps expf, sinf, powf and the rest in libm; macOS's libSystem has them, and -lm there is the same library)
$(B)/figos-host$(EXE): $(OBJS)
	$(CC) -o $@ $^ -lz -lpthread -lm $(SDL_LIBS) $(NET_LIBS) $(WIN_LIBS)
ifneq ($(WIN),)
# (the name the rest of the harness uses: MSYS2's sh finds figos-host.exe for it)
$(B)/figos-host: $(B)/figos-host.exe ;
.PHONY: $(B)/figos-host
endif

$(B)/app/sim_main.c: | $(B)/app
	printf '// written by tools/host/Makefile: the app alone, as bin/figos sim runs it\n#include "figos.h"\nextern const fig_app_t $(APP_SYM);\nvoid app_main(void)\n{\n    fig_app_register(&$(APP_SYM));\n    fig_run();\n}\n' > $@
$(B)/app/sim_main.o: $(B)/app/sim_main.c
	$(CC) $(CFLAGS) $(FW_FLAGS) -c $< -o $@
$(B)/http_curl.o: src/http_curl.c stubs-net/esp_http_client.h | $(B)
	$(CC) $(CFLAGS) -Istubs-net -c $< -o $@
$(B)/os_http.o: $(OS)/core/http.c $(HDRS) stubs-net/esp_http_client.h | $(B)
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Istubs-net -c $< -o $@
$(B)/cJSON.o: third_party/cJSON/cJSON.c | $(B)
	$(CC) -std=gnu11 -O2 -DCJSON_NESTING_LIMIT=32 -c $< -o $@
$(B)/sim.o: src/sim.c src/host.h src/host_ext.h $(HDRS) | $(B)
	$(CC) $(CFLAGS) $(INC_OS) $(SDL_CFLAGS) -c $< -o $@

$(B)/os/os.o: $(OS)/sys/os.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(LOOP_FLAGS) -c $< -o $@
# text.c's fig_text_layer is renamed, so the harness's own (src/sem.c) can note each layer's string for the semantics
# tree and call it: the OS's source stays as it is
$(B)/os/text.o: $(OS)/core/text.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dfig_text_layer=fig__text_layer_impl -c $< -o $@
$(B)/os/%.o: $(OS)/core/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/ui/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/sys/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/%.o: $(OS)/link/%.c $(HDRS) | $(B)/os
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -c $< -o $@
$(B)/os/monocypher.o: $(OS)/third_party/monocypher/monocypher.c | $(B)/os
	$(CC) -std=gnu11 -O2 -I$(OS)/third_party/monocypher -c $< -o $@
$(B)/os/qrcodegen.o: $(OS)/third_party/qrcodegen/qrcodegen.c | $(B)/os
	$(CC) -std=gnu11 -O2 -DCJSON_NESTING_LIMIT=32 -c $< -o $@
$(B)/main/fixture_main.o: $(MAIN_SRC) $(HDRS) | $(B)/main
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dapp_main=app_main -c $< -o $@
$(B)/main/%.o: $(ROOT)/main/%.c $(HDRS) | $(B)/main
	$(CC) $(CFLAGS) $(INC_OS) $(FW_FLAGS) -Dapp_main=app_main -c $< -o $@
$(B)/%.o: src/%.c src/host.h src/host_ext.h src/host_sem.h src/host_colour.h $(HDRS) | $(B)
	$(CC) $(CFLAGS) $(INC_OS) -c $< -o $@
$(B)/embed.c: embed.sh $(EMBED) | $(B)
	./embed.sh $@ $(EMBED)
$(B)/embed.o: $(B)/embed.c
	$(CC) -O0 -c $< -o $@
$(B) $(B)/os $(B)/main $(B)/app:
	mkdir -p $@

# the tests: SCENARIOS and GOLDEN are this folder's by default; a project with its own passes its folders
SCENARIOS ?= $(CURDIR)/scenarios
GOLDEN ?= $(CURDIR)/golden
export SCENARIOS GOLDEN

ifneq ($(TEST_MAIN),)
TB = $(B)/os-test
$(TB)/figos-host: FORCE
	@$(MAKE) -s B=$(TB) MAIN_SRC=$(TEST_MAIN) TEST_MAIN= $(TB)/figos-host$(EXE)
FORCE:
else
TB = $(B)
endif

# the OS's own statics (.data/.bss: internal RAM on the board) against a budget in host bytes (64-bit: a little more than
# the board's); 11.0 KB on 2026-10-18, when the board's lowest free internal RAM in use was 35.8 KB. Over it: a buffer belongs in
# PSRAM (tools/static-ram.py says which object grew)
# 12.2 KB on 2026-10-25 with recovery, the store and the log ring (their buffers in PSRAM, their RTC records not counted
# on the board): the budget 13 KB, the board measured after (design/os/foundation.md)
# 13.5 KB on 2026-11-09: 32 apps (16 built in and 16 installed: os.c's per-app arrays, 17 bytes an app on the board, +272)
# and installed apps' glue (sys/wasm_apps.c: its tables in PSRAM); the board's lowest free internal RAM: to measure
OS_STATIC_KB ?= 13.5
# The timing budgets (smooth, no stalls) depend on this computer's speed and load, so `make test` prints them as
# warnings. FIGOS_HOST_TIMING=strict fails on them and on the OS's motion.
FIGOS_HOST_TIMING ?= warn
export FIGOS_HOST_TIMING
ifneq ($(SIZE),466)
# another size: every scenario with the damage checks (no ESP_LOGE, nothing drawn outside what is sent, the panel equal
# to a full render every frame); no goldens yet (phase 7 of design/os/multi-size.md)
test: $(TB)/figos-host
	./test.sh $(TB) --no-goldens
else
test: $(TB)/figos-host
	@if [ "$(ROOT)" = "$(FIGOS)" ]; then $(PYTHON) $(FIGOS)/tools/gen-app-icons.py --check; fi
	@$(PYTHON) $(FIGOS)/tools/static-ram.py host $(TB)/os --budget $(OS_STATIC_KB)
	@$(PYTHON) $(FIGOS)/tools/check-sensors.py
	@if [ "$(ROOT)" = "$(FIGOS)" ]; then $(MAKE) -s -C $(FIGOS)/tools/link test; fi   # figOS Link: Noise and Link vectors, the fuzz
	$(TB)/figos-host textview-test
	$(TB)/figos-host sys-test
	$(TB)/figos-host link-test
	@if [ -z "$(WIN)" ]; then FIGOS=$(FIGOS) $(TB)/figos-host wasm-test; fi   # installed apps: the install path through power cuts
	@$(MAKE) -s fuzz
	@$(PYTHON) $(FIGOS)/tools/board/test_migrate.py
	@$(PYTHON) -I $(FIGOS)/tools/board/test_tools.py
	./test.sh $(TB)
	@if [ "$(ROOT)" = "$(FIGOS)" ]; then $(PYTHON) -I $(CURDIR)/test_sim_socket.py $(TB)/figos-host; fi   # the control socket: one simulator per socket
	@if [ "$(ROOT)" = "$(FIGOS)" ]; then $(FIGOS)/tools/figos/test-template.sh; fi
endif

# the flash parsers under AddressSanitizer and UndefinedBehaviorSanitizer (src/fuzz.c): the core dump's, the store's open
FUZZ_N ?= 20000
$(B)/fuzz: src/fuzz.c $(OS)/core/cdinfo.c $(OS)/core/store.c $(OS)/core/cdinfo.h $(OS)/core/store.h
	@mkdir -p $(B)
	$(CC) -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -DHOST=1 $(WIN_CFLAGS) -I$(CURDIR)/stubs \
	  $(SIZE_FLAGS) -I$(CURDIR)/src -I$(OS)/include -I$(OS)/core -I$(OS) src/fuzz.c $(OS)/core/cdinfo.c $(OS)/core/store.c -o $@
fuzz: $(B)/fuzz
	$(B)/fuzz $(FUZZ_N)

sheet: $(B)/figos-host
	$(B)/figos-host sheet --out $(B)/sheet.png

test-encoder: $(B)/figos-host
	@test "$(SIZE)" = "390" || { echo "use make SIZE=390 test-encoder"; exit 1; }
	$(B)/figos-host run scenarios-390/t-encoder.scn --profile $(FIGOS)/tools/figos/profiles/t-encoder-pro.json \
	  --out $(B)/encoder --check --hashes $(B)/encoder.limited.txt --contact $(B)/encoder/contact.png
	$(B)/figos-host run scenarios-390/t-encoder.scn --profile $(FIGOS)/tools/figos/profiles/t-encoder-pro.json \
	  --out $(B)/encoder.fresh --fresh --hashes $(B)/encoder.fresh.txt
	$(PYTHON) -c 'import filecmp,sys; sys.exit(not filecmp.cmp(sys.argv[1], sys.argv[2], shallow=False))' \
	  $(B)/encoder.limited.txt $(B)/encoder.fresh.txt

update-goldens: $(TB)/figos-host
	./test.sh $(TB) --update

# the OS's motion in each scenario, written again as the baseline make test holds it to (os-motion.txt), after an
# intended change: look at the numbers it writes first
os-baseline: $(TB)/figos-host
	./test.sh $(TB) --os-baseline

clean:
	rm -rf $(B)

.PHONY: all test test-encoder fuzz sheet update-goldens os-baseline clean FORCE
