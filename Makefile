include $(sort $(wildcard mk/*.mk))

# Built-in keys come from a keys file outside the repository; see tools/make-builtin-keys.py.
$(shell python3 -I tools/make-builtin-keys.py --quiet >/dev/null 2>&1)

HOST_OS := $(shell uname -s)
ifeq ($(HOST_OS),Darwin)
MBEDTLS_PREFIX ?= $(shell brew --prefix mbedtls@3 2>/dev/null)
HOST_CXX    ?= clang++
HOST_CC     ?= clang
HOST_CRYPTO_LIBS ?= -L$(MBEDTLS_PREFIX)/lib -lmbedcrypto
HOST_EXTRA_INCLUDES := -I$(MBEDTLS_PREFIX)/include
else
HOST_CXX    ?= g++
HOST_CC     ?= gcc
HOST_CRYPTO_LIBS ?= -lmbedcrypto
HOST_EXTRA_INCLUDES :=
endif


APP_SOURCES := $(PAL_SOURCES) $(CORE_SOURCES) $(GFX_SOURCES) $(UI_SOURCES) \
               $(STORE_SOURCES) $(CONTENT_API_SOURCES) \
               $(filter-out $(CONTENT_PS3_CONSOLE_SOURCES),$(CONTENT_PS3_SOURCES)) \
               $(NET_SOURCES)

INCLUDES := -I. -Isource -Ithird_party -Ithird_party/libwebp -Ithird_party/libwebp/src -Ithird_party/miniz $(HOST_EXTRA_INCLUDES)

HOST_OBJ := build/host/obj
HOST_FLAGS := -DLIB_HOST -O2 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers $(INCLUDES)
HOST_APP_OBJS := $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(APP_SOURCES) $(PLATFORM_HOST_SOURCES) $(CONTENT_HOST_SOURCES))
HOST_LIB_OBJS := $(patsubst %.c,$(HOST_OBJ)/%.o,$(WEBP_SOURCES) $(MINIZ_SOURCES))

$(HOST_OBJ)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(HOST_CXX) -std=c++17 $(HOST_FLAGS) -MMD -MP -c $< -o $@

$(HOST_OBJ)/third_party/%.o: third_party/%.c
	@mkdir -p $(dir $@)
	$(HOST_CC) -O2 -w $(INCLUDES) -c $< -o $@

HOST_MAIN_OBJS := $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(APPS_COMMON_SOURCES) $(APPS_HOST_SOURCES))
build/host/pkg-manager: $(HOST_APP_OBJS) $(HOST_LIB_OBJS) $(HOST_MAIN_OBJS)
	$(HOST_CXX) $^ $(HOST_CRYPTO_LIBS) -lpthread -lm -o $@

host: build/host/pkg-manager

build/host/tests: $(HOST_APP_OBJS) $(HOST_LIB_OBJS) $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(CONTENT_DESKTOP_SOURCES) $(TESTS_SOURCES))
	$(HOST_CXX) $^ $(HOST_CRYPTO_LIBS) -lpthread -lm -o $@

SDL_CONFIG  ?= sdl2-config
CURL_CONFIG ?= curl-config
SDL_CFLAGS   = $(shell $(SDL_CONFIG) --cflags) $(shell $(CURL_CONFIG) --cflags)
SDL_LIBS     = $(filter-out -lSDL2main,$(shell $(SDL_CONFIG) --libs)) $(shell $(CURL_CONFIG) --libs)
SDL_PLATFORM_OBJS := $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(PLATFORM_SDL_SOURCES))
SDL_APP_OBJS := $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(APP_SOURCES) $(CONTENT_DESKTOP_SOURCES)) $(SDL_PLATFORM_OBJS) \
                $(patsubst %.cpp,$(HOST_OBJ)/%.o,$(APPS_COMMON_SOURCES) $(APPS_SDL_SOURCES))
HOST_BASE_FLAGS := $(HOST_FLAGS)
$(SDL_PLATFORM_OBJS): HOST_FLAGS = $(HOST_BASE_FLAGS) $(SDL_CFLAGS)
build/host/pkg-manager-sdl: $(SDL_APP_OBJS) $(HOST_LIB_OBJS)
	$(HOST_CXX) $^ $(HOST_CRYPTO_LIBS) $(SDL_LIBS) -lpthread -lm -o $@
	@mkdir -p build/host/assets
	@for f in assets/*; do ln -sfn "$(CURDIR)/$$f" "build/host/assets/$${f#assets/}"; done
	@ln -sfn "$(CURDIR)/third_party/fonts" build/host/assets/fonts

sdl: build/host/pkg-manager-sdl
	@rm -f build/host/assets/changelog.txt
	@python3 -I tools/changelog.py app-log --out build/host/assets/changelog.txt || true

tests: build/host/tests
	./build/host/tests $(ONLY)

clean:
	rm -rf build/host

.PHONY: host sdl tests clean
-include $(shell find build/host -name '*.d' 2>/dev/null)
