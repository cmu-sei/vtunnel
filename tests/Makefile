# Offline unit tests for vtunnel: no network, no VM, no /dev/vsock needed.
# Each test includes src/vtunnel.c directly (its main() is renamed) and runs
# under AddressSanitizer + UBSan.   Usage:  make -C tests
CC      ?= cc
CFLAGS  ?= -g -O1 -Wall -fsanitize=address,undefined -DVERSION_STR='"test"'
TESTS    = test_request test_policy test_udp_frame test_udp_relay test_tcp_relay
BUILD    = build

.PHONY: test clean
test: $(addprefix $(BUILD)/,$(TESTS))
	@set -e; for t in $(TESTS); do \
		out=$$($(BUILD)/$$t 2>&1) || { echo "== $$t FAILED"; echo "$$out"; exit 1; }; \
		echo "== $$t: $$(echo "$$out" | tail -1)"; \
	done

$(BUILD)/%: %.c ../src/vtunnel.c ../src/vtunnel.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) -o $@ $< -lpthread -lm

clean:
	rm -rf $(BUILD)
