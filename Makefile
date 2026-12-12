# Rakshak build. See docs/PROJECT_BRIEF.md section 13.2.
# `make qnx` needs: source ~/qnx800/qnxsdp-env.sh

QCC      ?= qcc
QNX_VAR  ?= -Vgcc_ntox86_64
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off -D_POSIX_C_SOURCE=200809L
INC      := -Icommon -Ilibcurves
HCC      ?= gcc
QTEST    := build/qnx-x86_64-tests
GOLDEN   := host/tests/golden
LIBCURVES := libcurves/curves.c libcurves/curves.h common/rk_params.h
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

# Host tests: libcurves against the golden vectors (host compiler).
host-test: $(HBUILD)/test_curves
	$(HBUILD)/test_curves $(GOLDEN)

$(HBUILD)/test_curves: host/tests/test_curves.c $(LIBCURVES)
	@mkdir -p $(HBUILD)
	$(HCC) $(CFLAGS) $(INC) -o $@ host/tests/test_curves.c libcurves/curves.c -lm

# Same tests built with qcc, deployed (with the golden files) and run on the VM. Needs TARGET (see .env).
qnx-test: $(QTEST)/test_curves
	scripts/deploy.sh
	scripts/run_remote.sh tests/test_curves tests/golden

$(QTEST)/test_curves: host/tests/test_curves.c $(LIBCURVES)
	@mkdir -p $(QTEST)
	$(QCC) $(QNX_VAR) $(CFLAGS) $(INC) -o $@ host/tests/test_curves.c libcurves/curves.c -lm

# Regenerate the golden vectors from the Python reference. Never edit them by hand.
golden:
	@mkdir -p $(GOLDEN)
	python3 tools/curves_ref.py --golden $(GOLDEN)/curves_golden.csv

deploy:
	@test -n "$(TARGET)" || { echo "set TARGET in .env or: make deploy TARGET=<ip>"; exit 2; }
	scripts/deploy.sh $(TARGET)

clean:
	rm -rf build
