TOOL = repair-cargo
POLICY = laws/cargo.lang
CARGO ?= $(HOME)/.cargo/bin/cargo
TEST_ARGS = "$(abspath $(CARGO))"
include core/tool.mk
FLAGS += -DCARGO_BIN='"$(abspath $(CARGO))"'
