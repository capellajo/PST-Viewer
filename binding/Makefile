# Makefile — build and run the C-ABI contract suite (§5.2).
#
# cmake/qmake are not available locally yet (they arrive with the Qt shell in
# T6/T8); plain g++ plus cargo's staticlib is enough to demonstrate T5's
# done-when. The Rust side is built with the `panic-probe` feature so the
# rule-2 panic probe is present in the link.

# Fall back to the conventional ~/.cargo location if cargo is not on PATH.
CARGO ?= $(shell command -v cargo 2>/dev/null || echo "$$HOME/.cargo/bin/cargo")

staticlib:
	$(CARGO) rustc --release --lib --features panic-probe --crate-type staticlib

contract: staticlib
	mkdir -p target
	g++ -std=c++17 -Wall -Wextra -DPST_ABI_TEST_PROBE -Iinclude \
		pst_bridge.cpp tests/abi_contract.cpp \
		../target/release/libpstcore.a -lpthread -o target/abi_contract

run: contract
	./target/abi_contract ../tests/fixtures
