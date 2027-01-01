CXX      := g++
LLVM_CFG := llvm-config-22
LLVM_CXXFLAGS := $(shell $(LLVM_CFG) --cxxflags)

# clang for the C runtime is pinned (and verified by `make preflight` /
# tools/envcheck.sh --toolchain): the build links -lLLVM-<LLVM_EXPECT> and
# includes from llvm-<LLVM_EXPECT>/, so clang must match. CLANG /
# CLANG_MAJOR / LLVM_EXPECT / LLVM_CONFIG are all overridable on the make
# command line or in the environment.
CLANG       ?= clang-22
CLANG_MAJOR ?= 22
LLVM_EXPECT ?= 22
CC          := $(CLANG)

# Force complete libstdc++ containers before any LLVM header in every TU.
# This is the key workaround for the incomplete __gnu_cxx::__normal_iterator
# problem with LLVM 22 + clang-22 + gcc-15 libstdc++ on this host.
FORCE_STD := -include src/force_complete_std.h

# Phase-0 runtime gap detector (see tools/gap_report.py). The default build
# is ZERO-COST: the detector is not compiled in at all.  `make TRACE=1`
# rebuilds ./perlc with -DPERLC_GAP_TRACE; the instrumentation then runs only
# when the compiled binary is launched with PERLC_GAPS set (see runtime.c).
TRACE_DEFINE :=
ifeq ($(TRACE),1)
TRACE_DEFINE := -DPERLC_GAP_TRACE
endif

# Stamp recording the requested TRACE state. Toggling TRACE rewrites the
# stamp (fresh mtime), which forces a rebuild of the two TUs that carry the
# -DPERLC_GAP_TRACE define — make keys off file mtimes, not flags, so absent
# this a stale trace build would otherwise linger after `make TRACE=1`
# followed by `make`.
TRACE_FLAG := .perlc_trace_flag
FORCE:
$(TRACE_FLAG): FORCE
	@if [ ! -f $@ ] || [ "$$(cat $@ 2>/dev/null)" != "$(TRACE)" ]; then printf '%s' "$(TRACE)" > $@; fi

CXXFLAGS := -std=c++17 -g -Wall -Wno-unused-function -Wno-atomic-alignment -fexceptions -mcx16 -I$(shell $(LLVM_CFG) --includedir) -include src/force_complete_std.h $(TRACE_DEFINE)

TSAN_CXXFLAGS := $(CXXFLAGS) -fsanitize=thread -fno-omit-frame-pointer
TSAN_CFLAGS := $(CFLAGS) -fsanitize=thread -fno-omit-frame-pointer

LDFLAGS  := $(shell $(LLVM_CFG) --ldflags) $(shell $(LLVM_CFG) --libs core native) -lpthread -ldl -lpcre2-8 -lsqlite3 -latomic -lcrypto -lz

CFLAGS   := -g -O2 -mcx16 -Wno-atomic-alignment $(TRACE_DEFINE)

SRCDIR   := src
OBJS     := $(SRCDIR)/main.o $(SRCDIR)/lexer.o $(SRCDIR)/parser.o $(SRCDIR)/codegen.o $(SRCDIR)/ast.o $(SRCDIR)/llvm_early_init.o
RT_OBJ   := $(SRCDIR)/runtime.o $(SRCDIR)/mini-gmp.o $(SRCDIR)/native_stdlib.o
TSAN_OBJS := $(SRCDIR)/main_tsan.o $(SRCDIR)/lexer_tsan.o $(SRCDIR)/parser_tsan.o $(SRCDIR)/codegen_tsan.o $(SRCDIR)/ast_tsan.o $(SRCDIR)/llvm_early_init_tsan.o
TSAN_RT_OBJ := $(SRCDIR)/runtime_tsan.o $(SRCDIR)/mini-gmp_tsan.o $(SRCDIR)/native_stdlib_tsan.o
TSAN_TARGET := perlc_tsan

TARGET   := perlc
ASSERT_TESTS := tests/test_do_filename.pl tests/test_require_simple.pl tests/dbi_sqlite.pl tests/xs_ffi.pl
TSAN_TESTS := tests/threads.pl tests/threads_atomic.pl tests/destroy.pl

# Default goal. `make` and `make all` build ./perlc and nothing else.
# Keep this explicit so a new target added above `all` cannot become
# the default. Test workflows are in README.md (Build and test).
.DEFAULT_GOAL := all

OPT_TARGETS := test-opt0 test-opt1 test-opt2 test-opt3 test-opt4 test-opt5

.PHONY: all help clean test test-all test-smoke test-assertion test-tsan test-full bench bench-regress test-opt $(OPT_TARGETS) test-opt-matrix test-valgrind test-tsan-full test-realworld gap bench-regress

all: $(TARGET)

help:
	@echo "make            Build ./perlc (the default; same as make all)"
	@echo "make all        Build ./perlc"
	@echo "make clean      Remove ./perlc, ./perlc_tsan, and src/*.o"
	@echo "make preflight  Fail loudly if the toolchain (clang/LLVM majors) does not match the pins"
	@echo "make test       Run the 4 assertion programs (do, require, DBI, XS)"
	@echo "make test-all   Diff every tests/*.pl against real perl (the gate)"
	@echo "make test-smoke Diff only tests/*_smoke.pl against real perl"
	@echo "make test-assertion"
	@echo "                Diff the 4 assertion programs against real perl"
	@echo "make test-full  Same as make test-all"
	@echo "make test-realworld"
	@echo "                Compile the system-script corpus, then run_compare.sh:"
	@echo "                byte-for-byte RUNTIME correctness vs perl (the gate)"
	@echo "make gap"
	@echo "                Phase-0 runtime gap inventory: build a trace-enabled perlc,"
	@echo "                run each successfully-compiled real-world script with"
	@echo "                PERLC_GAPS to record unresolved runtime substitutions, and"
	@echo "                print a per-target checklist + corpus triage queue."
	@echo "make test-tsan  ThreadSanitizer on threads.pl, threads_atomic.pl, destroy.pl"
	@echo "make test-tsan-full"
	@echo "                ThreadSanitizer on every tests/*.pl except DBI/XS"
	@echo "make test-valgrind"
	@echo "                memcheck on every tests/*.pl except DBI/XS"
	@echo "make test-optN  Full diff gate with perlc -ON (N is 0 through 5)"
	@echo "make test-opt-matrix"
	@echo "                Full diff gate at -O0, -O2, and -O3"
	@echo "make bench      Time bench/*.pl against real perl (see BENCH_ARGS)"
	@echo "make bench-regress"
	@echo "                Gate: perlc runtime vs bench/baseline.csv (fails on regression)"
	@echo "Workflows, success lines, and skips: README.md, section Build and test."

# Toolchain gate: fail loudly (before compiling) if the pinned clang/LLVM
# majors don't match the expected toolchain. Run automatically as a prereq of
# every build, or explicitly with `make preflight`. See tools/envcheck.sh and
# docs/environment.md. CLANG / CLANG_MAJOR / LLVM_EXPECT / LLVM_CONFIG override
# the pins.
.PHONY: preflight
preflight:
	@./tools/envcheck.sh --toolchain

$(TARGET): $(OBJS) $(RT_OBJ) | preflight
	$(CXX) $(CXXFLAGS) -o $@ $^ $(LDFLAGS)

$(TSAN_TARGET): $(TSAN_OBJS) $(TSAN_RT_OBJ) | preflight
	$(CXX) $(TSAN_CXXFLAGS) -o $@ $^ $(LDFLAGS)

# -MMD writes a .d next to each object so a new #include rebuilds that
# TU. The asset cache (D259) has the same rule for the prebuilt runtime.
DEPFLAGS = -MMD -MP -MF $(@:.o=.d)

$(SRCDIR)/runtime.o: $(SRCDIR)/runtime.c $(SRCDIR)/runtime.h $(SRCDIR)/mini-gmp.h $(SRCDIR)/config_data.h $(SRCDIR)/native_constants.h $(TRACE_FLAG)
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/runtime_tsan.o: $(SRCDIR)/runtime.c $(SRCDIR)/runtime.h $(SRCDIR)/mini-gmp.h
	$(CC) $(TSAN_CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/mini-gmp.o: $(SRCDIR)/mini-gmp.c $(SRCDIR)/mini-gmp.h
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/mini-gmp_tsan.o: $(SRCDIR)/mini-gmp.c $(SRCDIR)/mini-gmp.h
	$(CC) $(TSAN_CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/native_stdlib.o: $(SRCDIR)/native_stdlib.c $(SRCDIR)/runtime.h $(SRCDIR)/html_entities.h
	$(CC) $(CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/native_stdlib_tsan.o: $(SRCDIR)/native_stdlib.c $(SRCDIR)/runtime.h $(SRCDIR)/html_entities.h
	$(CC) $(TSAN_CFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/%.o: $(SRCDIR)/%.cpp
	$(CXX) $(CXXFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/%_tsan.o: $(SRCDIR)/%.cpp
	$(CXX) $(TSAN_CXXFLAGS) $(DEPFLAGS) -c -o $@ $<

$(SRCDIR)/main.o: $(SRCDIR)/main.cpp $(SRCDIR)/config_data.h $(SRCDIR)/native_subs.h $(SRCDIR)/lexer.h $(SRCDIR)/ast.h $(SRCDIR)/parser.h $(SRCDIR)/codegen.h $(SRCDIR)/llvm_early_init.h src/force_complete_std.h $(TRACE_FLAG)
$(SRCDIR)/lexer.o: $(SRCDIR)/lexer.cpp $(SRCDIR)/lexer.h
$(SRCDIR)/parser.o: $(SRCDIR)/parser.cpp $(SRCDIR)/parser.h $(SRCDIR)/ast.h $(SRCDIR)/lexer.h
$(SRCDIR)/codegen.o: $(SRCDIR)/codegen.cpp $(SRCDIR)/codegen.h $(SRCDIR)/ast.h $(SRCDIR)/runtime.h
$(SRCDIR)/ast.o: $(SRCDIR)/ast.cpp $(SRCDIR)/ast.h
$(SRCDIR)/llvm_early_init.o: $(SRCDIR)/llvm_early_init.cpp $(SRCDIR)/llvm_early_init.h

-include $(OBJS:.o=.d) $(RT_OBJ:.o=.d) $(TSAN_OBJS:.o=.d) $(TSAN_RT_OBJ:.o=.d)

clean:
	rm -f $(SRCDIR)/*.o $(SRCDIR)/*.d $(SRCDIR)/*.a $(TARGET) $(TSAN_TARGET) $(TRACE_FLAG)
	rm -rf $(SRCDIR)/.perlc_lto_cache

test: $(TARGET)
	@set -e; \
	for t in $(ASSERT_TESTS); do \
		out="/tmp/perlc_$$(basename $$t .pl)"; \
		echo "=== $$t ==="; \
		./$(TARGET) $$t -o $$out >/tmp/perlc_compile.log 2>&1; \
		$$out; \
	done

test-all: $(TARGET)
	@./tests/eval_inline_nospawn.sh
	@./tests/harness.sh
	@./tests/d271_stdio_buffer.sh
	@./tests/d276_debug_subprogram.sh
	@./tests/d259_asset_sync.sh
	@./tests/use_if_warn.sh
	@./tests/d374_do_lib_bsymbolic.sh

# Compile-only survey of real system scripts. Not part of test-all:
# missing Debian modules and known non-goals (format/write) are reports,
# not harness failures. The runner never executes the compiled binaries.
test-realworld: $(TARGET)
	@./tests/realworld/run.sh
	@./tests/realworld/run_compare.sh

# Phase-0 runtime gap inventory: builds a trace-enabled perlc, runs every
# successfully-compiled real-world script with PERLC_GAPS set to capture its
# runtime gaps, prints a per-target checklist + corpus-wide triage queue
# (tools/gap_report.py), then rebuilds the standard zero-cost perlc.
gap:
	@set -e; \
	echo "=== building trace-enabled perlc (-DPERLC_GAP_TRACE) ==="; \
	make TRACE=1 >/dev/null; \
	echo "=== running runtime-gap inventory against tests/realworld ==="; \
	./tests/realworld/run_gaps.sh; \
	echo "=== rebuilding standard perlc ==="; \
	make >/dev/null

test-smoke: $(TARGET)
	@./tests/harness.sh --smoke-only

test-assertion: $(TARGET)
	@./tests/harness.sh --assertion-only

test-tsan: $(TSAN_TARGET)
	@set -e; \
	for t in $(TSAN_TESTS); do \
		out="/tmp/perlc_tsan_$$(basename $$t .pl)"; \
		echo "=== TSan: $$t ==="; \
		TSAN_OPTIONS="die_after_fork=0" ./$(TSAN_TARGET) $$t -o $$out >/tmp/perlc_tsan_compile.log 2>&1; \
		TSAN_OPTIONS="halt_on_error=1" $$out 2>&1; \
	done

test-tsan-full: $(TSAN_TARGET)
	@set -e; \
	for t in tests/*.pl; do \
		base=$$(basename $$t .pl); \
		## Skip DBI/XS tests that need external deps; threads tests covered by TSan runtime \
		case "$$base" in dbi_sqlite|xs_dbi_test|xs_ffi) echo "SKIP TSan $$base (external deps)"; continue;; esac \
		out="/tmp/perlc_tsan_$${base}"; \
		echo "=== TSan: $$t ==="; \
		TSAN_OPTIONS="die_after_fork=0" ./$(TSAN_TARGET) $$t -o $$out >/tmp/perlc_tsan_compile.log 2>&1; \
		TSAN_OPTIONS="halt_on_error=1" $$out 2>&1; \
	done

test-valgrind: $(TARGET)
	@set -e; \
	for t in tests/*.pl; do \
		base=$$(basename $$t .pl); \
		## Skip DBI/XS tests that need external deps \
		case "$$base" in dbi_sqlite|xs_dbi_test|xs_ffi) echo "SKIP VG $$base (external deps)"; continue;; esac \
		out="/tmp/perlc_vg_$${base}"; \
		echo "=== Valgrind: $$t ==="; \
		./$(TARGET) $$t -o $$out >/tmp/perlc_vg_compile.log 2>&1; \
		valgrind --tool=memcheck --leak-check=full --errors-for-leak-kinds=all --error-exitcode=1 $$out >/dev/null 2>&1; \
	done

test-full: $(TARGET)
	@./tests/harness.sh

# Static pattern, not a match-anything `test-opt%` rule. A bare pattern
# also matched `test-opt.o`, and `make test-opt` then followed make's
# built-in `%: %.o` link rule. `make test-opt2` runs the full diff gate
# with `./perlc -O2`.
test-opt:
	@echo "usage: make test-optN   (N is 0, 1, 2, 3, 4, or 5)"
	@exit 2

$(OPT_TARGETS): test-opt%: $(TARGET)
	@OPT_LEVEL="$*" ./tests/harness.sh

test-opt-matrix: $(TARGET)
	@set -e; \
	for L in 0 2 3; do \
		echo "=== OPT_LEVEL=$$L ==="; \
		OPT_LEVEL=$$L ./tests/harness.sh; \
	done

bench: $(TARGET)
	@./bench/bench.sh $(BENCH_ARGS)

# Performance guard: fails (exit != 0) if perlc has regressed vs the committed
# baseline/baseline.csv beyond BENCH_TOLERANCE (default 10%). Fast iterations:
# BENCH_RUNS=1 make bench-regress. Record a new known-good baseline with:
#   ./bench/regress.sh --fix
bench-regress: $(TARGET)
	@./bench/regress.sh $(BENCH_ARGS)
