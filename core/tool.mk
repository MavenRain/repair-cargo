# No downloaded dependencies. Keep the native checker available at runtime.
.DEFAULT_GOAL := all
.DELETE_ON_ERROR:
CC ?= cc
OUT ?= build
BINDIR ?= $(HOME)/.local/bin
REPAIR ?= $(HOME)/Documents/repair-lang/build/langc
ERRAND ?= $(HOME)/.local/bin/langc
CFLAGS ?= -O2
FLAGS = -std=c99 -Wall -Wextra -Wpedantic -Werror -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 -D_DARWIN_C_SOURCE -D_DEFAULT_SOURCE -Icore/src -Isrc -I$(OUT) -DREPAIR_LANGC='"$(abspath $(REPAIR))"'
COMMON = core/src/kit.c core/src/process.c core/src/mcp_json.c core/src/store/hash.c
HEADERS = $(wildcard core/src/*.h core/src/store/*.h src/*.h)
SOURCES = $(wildcard src/*.c)
.PHONY: all check check-sanitize install
all: $(OUT)/$(TOOL)

$(OUT):
	mkdir -p "$@"

$(OUT)/embed: core/embed.c | $(OUT)
	$(CC) -std=c99 -Wall $< -o $@

$(OUT)/policy.inc: $(POLICY) $(OUT)/embed $(REPAIR)
	"$(REPAIR)" check --json "$<"
	$(OUT)/embed $< $@

$(OUT)/$(TOOL): $(SOURCES) $(COMMON) $(HEADERS) $(OUT)/policy.inc Makefile core/tool.mk
	$(CC) $(FLAGS) $(CFLAGS) $(SOURCES) $(COMMON) -o $@ $(LDFLAGS)

TEST_SOURCES = $(wildcard test/*.c) $(filter-out src/main.c,$(SOURCES))
$(OUT)/check: $(TEST_SOURCES) $(wildcard test/*.h) core/test.h $(COMMON) $(HEADERS) $(OUT)/policy.inc Makefile core/tool.mk | $(OUT)
	$(CC) $(FLAGS) $(CFLAGS) $(TEST_SOURCES) $(COMMON) -o $@ $(LDFLAGS)

check: all $(OUT)/check
	$(OUT)/check "$(abspath $(OUT)/$(TOOL))" $(TEST_ARGS)

check-sanitize:
	$(MAKE) OUT=build/ubsan CFLAGS="-O1 -g -fsanitize=undefined -fno-sanitize-recover=undefined" check

install: all
	mkdir -p "$(BINDIR)"
	ln -s "$(abspath $(OUT)/$(TOOL))" "$(BINDIR)/$(TOOL)"
