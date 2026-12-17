CXX ?= g++
# Summit runs on its own engine (summit_webkit). The build against HaikuWebKit's
# WebKitLegacy library has not been kept up since September 2026 and no longer
# compiles; it is retired (#120).
SUMMIT_MODERN_WEBKIT ?= 1
ifeq ($(SUMMIT_MODERN_WEBKIT),1)
BUILD ?= build-modern-haiku
else ifeq ($(SUMMIT_MODERN_WEBKIT),0)
$(error The WebKitLegacy build is retired (#120): Summit needs its own engine, summit_webkit)
else
$(error SUMMIT_MODERN_WEBKIT must be 1)
endif
WEBKIT_PREFIX ?= /boot/system
WEBKIT_LIBRARY_DIR ?= $(WEBKIT_PREFIX)/develop/lib
CPPFLAGS += -Isrc -Ivendor -I/boot/system/develop/headers/private/netservices -DSUMMIT_MODERN_WEBKIT=$(SUMMIT_MODERN_WEBKIT)
CXXFLAGS ?= -O2 -g
ifeq ($(SUMMIT_MODERN_WEBKIT),1)
WEBKIT_INCLUDE_DIR ?= $(WEBKIT_PREFIX)/develop/headers
CPPFLAGS += -I$(WEBKIT_INCLUDE_DIR) -DBUILDING_HAIKU__=1
CPPFLAGS += -I/boot/system/develop/headers/private/app
# The developer tools: Scintilla and Lexilla show their text, as in Kiri.
CPPFLAGS += -I/boot/system/develop/headers/private -I/boot/system/develop/headers/scintilla -I/boot/system/develop/headers/lexilla
CXXFLAGS += -std=c++23 -Wall -Wextra -Wno-multichar
WEBKIT_LINK_LIBRARY = WebKit
DEVTOOLS_LIBS = -lscintilla -llexilla -lcolumnlistview
else
CPPFLAGS += -I$(WEBKIT_PREFIX)/develop/headers/webkit -I$(WEBKIT_PREFIX)/develop/headers/webkit/haiku
CXXFLAGS += -std=c++17 -Wall -Wextra -Wno-multichar
WEBKIT_LINK_LIBRARY = WebKitLegacy
endif
CORE = $(wildcard src/core/*.cpp) $(wildcard src/extensions/*.cpp)
UI = $(wildcard src/ui/*.cpp) src/main.cpp
CLD2 = $(addprefix vendor/cld2/,$(shell cat vendor/cld2/sources.list))
CORE_OBJ = $(CORE:%.cpp=$(BUILD)/%.o) $(CLD2:%.cc=$(BUILD)/%.o)
UI_OBJ = $(UI:%.cpp=$(BUILD)/%.o)
LIBS = -L$(WEBKIT_LIBRARY_DIR) -l$(WEBKIT_LINK_LIBRARY) -lbe -lgame -lnetwork -lbnetapi -ltranslation -ltracker -lcrypto -lcurl $(DEVTOOLS_LIBS)
.PHONY: all check clean package browser-smoke
all: $(BUILD)/Summit $(BUILD)/resources/start.html $(BUILD)/resources/i915-egl.json
$(BUILD)/Summit: $(CORE_OBJ) $(UI_OBJ) resources/Summit.rdef resources/Summit.hvif $(wildcard resources/toolbar/*.hvif resources/toolbar/*.png resources/reader/*.js resources/fonts/* resources/translation/* resources/translation/bergamot/* resources/content-blocker/*.txt resources/content-blocker/*.json resources/content-blocker/*.js resources/fingerprinting/*.txt resources/bangs/*.tsv resources/text-fragment/*.js)
	$(CXX) $(LDFLAGS) -o $@.new $(CORE_OBJ) $(UI_OBJ) $(LIBS)
	rc -I resources -o $(BUILD)/Summit.rsrc resources/Summit.rdef
	xres -o $@.new $(BUILD)/Summit.rsrc
	mv $@.new $@
$(BUILD)/resources/%: resources/%
	mkdir -p $(dir $@)
	cp $< $@
$(BUILD)/%.o: %.cpp
	mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $< -o $@
$(BUILD)/vendor/cld2/%.o: vendor/cld2/%.cc
	mkdir -p $(dir $@)
	$(CXX) $(CPPFLAGS) $(filter-out -Wall -Wextra,$(CXXFLAGS)) -MMD -MP -c $< -o $@
$(BUILD)/summit_tests: $(CORE_OBJ) $(BUILD)/tests/CoreTests.o
	$(CXX) -o $@ $^ -lcrypto -lcurl
$(BUILD)/summit_devtools_tests: $(CORE_OBJ) $(BUILD)/tests/DevToolsTests.o
	$(CXX) -o $@ $^ -lcrypto -lcurl
$(BUILD)/summit_page_language_tests: $(CORE_OBJ) $(BUILD)/tests/PageLanguageTests.o
	$(CXX) -o $@ $^ -lcrypto -lcurl
check: $(BUILD)/summit_tests $(BUILD)/summit_devtools_tests $(BUILD)/summit_page_language_tests
	$(BUILD)/summit_tests
	$(BUILD)/summit_devtools_tests
	$(BUILD)/summit_page_language_tests
$(BUILD)/summit_browser_smoke: $(BUILD)/tests/BrowserSmoke.o
	$(CXX) -o $@ $^ -lbe
$(BUILD)/summit_browser_probe: $(BUILD)/tests/BrowserProbe.o
	$(CXX) -o $@ $^ -lbe
browser-smoke: $(BUILD)/summit_browser_smoke
	$(BUILD)/summit_browser_smoke
package: all
	bash tools/package-haiku.sh
clean:
	rm -rf $(BUILD)
-include $(CORE_OBJ:.o=.d) $(UI_OBJ:.o=.d) $(BUILD)/tests/CoreTests.d
