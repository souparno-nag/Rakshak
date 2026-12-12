# Rakshak build. See docs/PROJECT_BRIEF.md section 13.2.
# `make qnx` needs: source ~/qnx800/qnxsdp-env.sh

QCC      ?= qcc
QNX_VAR  ?= -Vgcc_ntox86_64
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off
BUILD    := build/qnx-x86_64
HBUILD   := build/host
-include .env
TARGET   ?=

QNX_BINS := $(BUILD)/hello

.PHONY: all qnx host-test qnx-test golden deploy clean

all: qnx

qnx: $(QNX_BINS)

$(BUILD)/hello: qnx/hello/hello.c
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(CFLAGS) -o $@ $<

# No portable libraries or tests exist yet (M0); these become real in later milestones.
host-test:
	@echo "host-test: no tests yet (M0)"

qnx-test:
	@echo "qnx-test: no tests yet (M0)"

golden:
	@echo "golden: no golden tests yet (M0)"

deploy:
	@test -n "$(TARGET)" || { echo "set TARGET in .env or: make deploy TARGET=<ip>"; exit 2; }
	scripts/deploy.sh $(TARGET)

clean:
	rm -rf build
