# Rakshak build. See docs/PROJECT_BRIEF.md section 13.2.
# `make qnx` needs: source ~/qnx800/qnxsdp-env.sh

QCC      ?= qcc
QNX_VAR  ?= -Vgcc_ntox86_64
CFLAGS   := -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off -D_POSIX_C_SOURCE=200809L
INC      := -Icommon -Ilibcurves
HCC      ?= gcc
QTEST    := build/qnx-x86_64-tests
GOLDEN   := host/tests/golden

BUILD    := build/qnx-x86_64
HBUILD   := build/host
-include .env
TARGET   ?=

QNX_BINS := $(BUILD)/hello $(BUILD)/simd $(BUILD)/inputd $(BUILD)/braked $(BUILD)/atp $(BUILD)/trackd $(BUILD)/faultctl $(BUILD)/telemd $(BUILD)/cpuhog $(BUILD)/advisord $(BUILD)/probe
QFLAGS   := $(CFLAGS) -D_QNX_SOURCE

.PHONY: all qnx host-test qnx-test golden deploy clean

all: qnx

qnx: $(QNX_BINS)

$(BUILD)/probe: qnx/probe/main.c
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(CFLAGS) -D_QNX_SOURCE -o $@ $<

$(BUILD)/hello: qnx/hello/hello.c
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(CFLAGS) -o $@ $<

# Process sources (each links the common code it needs).
SIMD_SRC   := qnx/simd/main.c qnx/simd/plant.c qnx/simd/pilot.c libcurves/curves.c common/rk_shm.c common/rk_crc32.c common/rk_track_line1.c common/rk_scenarios.c
INPUTD_SRC := qnx/inputd/main.c common/rk_shm.c common/rk_crc32.c
BRAKED_SRC := qnx/braked/main.c common/rk_shm.c common/rk_crc32.c
ATP_SRC    := qnx/atp/main.c libatp/atp.c libcurves/curves.c common/rk_shm.c common/rk_crc32.c common/rk_track_line1.c
TRACKD_SRC := qnx/trackd/main.c common/rk_shm.c common/rk_crc32.c common/rk_track_line1.c common/rk_scenarios.c
FAULTCTL_SRC := qnx/faultctl/main.c common/rk_shm.c common/rk_crc32.c
TELEMD_SRC := qnx/telemd/main.c libcurves/curves.c common/rk_shm.c common/rk_crc32.c common/rk_track_line1.c common/rk_scenarios.c
ADVISORD_SRC := qnx/advisord/main.c libcurves/curves.c common/rk_shm.c common/rk_crc32.c
PROC_DEPS  := $(wildcard common/*.h common/*.c libcurves/*.[ch] libatp/*.[ch] qnx/*/*.[ch])

$(BUILD)/simd: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -Iqnx/simd -o $@ $(SIMD_SRC) -lm -lslog2

$(BUILD)/inputd: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ $(INPUTD_SRC) -lm -lslog2

$(BUILD)/braked: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ $(BRAKED_SRC) -lm -lslog2

# The demo build has the fault hooks on (brief 9.9).
$(BUILD)/atp: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) -DRAKSHAK_FAULT_HOOKS $(INC) -Ilibatp -o $@ $(ATP_SRC) -lm -lslog2

$(BUILD)/trackd: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ $(TRACKD_SRC) -lm -lslog2

$(BUILD)/faultctl: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ $(FAULTCTL_SRC) -lm -lslog2

# telemd: non-vital TCP telemetry for the DMI (-lsocket for the BSD sockets API on QNX).
$(BUILD)/telemd: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ $(TELEMD_SRC) -lm -lslog2 -lsocket

# advisord: the non-vital adhesion advisor (N2); its model is qnx/advisord/coeffs.h, written by tools/train_advisor.py.
$(BUILD)/advisord: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -Iqnx/advisord -o $@ $(ADVISORD_SRC) -lm -lslog2

$(BUILD)/cpuhog: $(PROC_DEPS)
	@mkdir -p $(BUILD)
	$(QCC) $(QNX_VAR) $(QFLAGS) $(INC) -o $@ qnx/cpuhog/main.c common/rk_shm.c common/rk_crc32.c -lm -lslog2

# ---- tests ----
# All tests run on the host (host-test) and, built with qcc, on the VM (qnx-test).
TESTS        := test_curves test_common test_plant test_atp test_scenarios test_advisor
COMMON_SRC   := common/rk_crc32.c common/rk_shm.c common/rk_track_line1.c common/rk_scenarios.c
PLANT_SRC    := qnx/simd/plant.c qnx/simd/pilot.c
TEST_INC     := $(INC) -Iqnx/simd -Ilibatp -Iqnx/advisord
SRC_test_curves := host/tests/test_curves.c libcurves/curves.c
SRC_test_common := host/tests/test_common.c $(COMMON_SRC)
SRC_test_plant  := host/tests/test_plant.c $(PLANT_SRC) libcurves/curves.c $(COMMON_SRC)
SRC_test_atp    := host/tests/test_atp.c libatp/atp.c libcurves/curves.c qnx/simd/plant.c $(COMMON_SRC)
SRC_test_advisor := host/tests/test_advisor.c libcurves/curves.c
SRC_test_scenarios := host/tests/test_scenarios.c libatp/atp.c libcurves/curves.c $(PLANT_SRC) $(COMMON_SRC)
TEST_DEPS    := $(wildcard common/*.h common/*.c libcurves/*.[ch] libatp/*.[ch] qnx/simd/*.[ch] qnx/advisord/*.h host/tests/*.c host/tests/*.h)

host-test: $(addprefix $(HBUILD)/,$(TESTS))
	$(HBUILD)/test_curves $(GOLDEN)
	$(HBUILD)/test_common
	$(HBUILD)/test_plant
	$(HBUILD)/test_atp
	$(HBUILD)/test_scenarios
	$(HBUILD)/test_advisor
	python3 -I tools/train_advisor.py --check

$(HBUILD)/test_%: $(TEST_DEPS)
	@mkdir -p $(HBUILD)
	$(HCC) $(CFLAGS) -pthread $(TEST_INC) -o $@ $(SRC_test_$*) -lm

# Same tests built with qcc, deployed (with the golden files) and run on the VM. Needs TARGET (see .env).
qnx-test: $(addprefix $(QTEST)/,$(TESTS))
	scripts/deploy.sh
	scripts/run_remote.sh tests/test_curves tests/golden
	scripts/run_remote.sh tests/test_common
	scripts/run_remote.sh tests/test_plant
	scripts/run_remote.sh tests/test_atp
	scripts/run_remote.sh tests/test_scenarios
	scripts/run_remote.sh tests/test_advisor

$(QTEST)/test_%: $(TEST_DEPS)
	@mkdir -p $(QTEST)
	$(QCC) $(QNX_VAR) $(CFLAGS) $(TEST_INC) -o $@ $(SRC_test_$*) -lm

# Regenerate the golden vectors from the Python reference. Never edit them by hand.
golden:
	@mkdir -p $(GOLDEN)
	python3 tools/curves_ref.py --golden $(GOLDEN)/curves_golden.csv

deploy:
	@test -n "$(TARGET)" || { echo "set TARGET in .env or: make deploy TARGET=<ip>"; exit 2; }
	scripts/deploy.sh $(TARGET)

clean:
	rm -rf build
