# Nuke built-in rules and variables.
MAKEFLAGS += -rR
# Parallel when this is the top-level make (`make -C kernel`); under the root
# build it inherits the root's jobserver instead, because a -j of its own
# would drop that jobserver and run a full count beside the root's jobs.
ifeq ($(MAKELEVEL),0)
MAKEFLAGS += -j$(shell nproc)
endif
# Find all directories in `include` recursively
INCLUDE_DIRS := $(shell find include -type d)
# Prefix each directory with -I for GCC
INCLUDE_FLAGS := $(patsubst %, -I%, $(INCLUDE_DIRS))
# The kernel↔userland ABI contract (syscall numbers etc.) lives in abi/ at the
# repo root — the kernel's include/syscall_numbers.h is a shim over it, so the
# one set of numbers serves the dispatch table, the exit trampoline, and every
# userland binary alike (they drifted once; never again).
INCLUDE_FLAGS += -I../abi/include

.SUFFIXES:

# This is the name that our final executable will have.
# Change as needed.
override OUTPUT := os64_kernel

# Convenience macro to reliably declare user overridable variables.
override USER_VARIABLE = $(if $(filter $(origin $(1)),default undefined),$(eval override $(1) := $(2)))

# Destination directory on install (should always be empty by default).
$(call USER_VARIABLE,DESTDIR,)

# Install prefix; /usr/local is a good, standard default pick.
$(call USER_VARIABLE,PREFIX,/usr/local)

# User controllable C compiler command — with ccache in front of it WHEN THE
# MACHINE HAS ONE, and nothing otherwise: a convenience of the dev box, never
# a requirement of the build. ccache hashes the preprocessed source, the
# flags and the compiler itself and hands back the stored object on a match,
# byte for byte what the compiler would emit, so a build with it and one
# without must not differ; if two machines ever do, this line is the first
# question. Only `-c` compiles go through it (-S and links pass straight to
# the tool). Decided BEFORE USER_VARIABLE, which only assigns when CC is
# make's own; an explicit CC from the command line or the environment is
# left alone either way.
ifeq ($(filter-out default undefined,$(origin CC)),)
ifneq ($(shell command -v ccache 2>/dev/null),)
override CC := ccache x86_64-elf-gcc
endif
endif
$(call USER_VARIABLE,CC,x86_64-elf-gcc)
$(info kernel: CC is '$(CC)')

# User controllable archiver command.
$(call USER_VARIABLE,AR,x86_64-elf-ar)

# User controllable linker command.
$(call USER_VARIABLE,LD,x86_64-elf-ld)

$(call USER_VARIABLE,OBJCOPY,x86_64-elf-objcopy)

# User controllable C flags.
# -mno-mmx/-mno-sse/-mno-sse2: the kernel must not emit SIMD. The live FPU
# register file belongs to the interrupted user thread until the scheduler
# saves it, so interrupt, syscall, and scheduler code may not borrow it.
$(call USER_VARIABLE,CFLAGS,-mno-red-zone -mno-mmx -mno-sse -mno-sse2 -g -O0 -I include -pipe)

# User controllable C preprocessor flags. We set none by default.
$(call USER_VARIABLE,CPPFLAGS,)

# User controllable nasm flags.
$(call USER_VARIABLE,NASMFLAGS,-F dwarf -g)

# User controllable linker flags. We set none by default.
$(call USER_VARIABLE,LDFLAGS,)

# Ensure the dependencies have been obtained.
ifneq ($(shell ( test '$(MAKECMDGOALS)' = clean || test '$(MAKECMDGOALS)' = distclean ); echo $$?),0)
    ifeq ($(shell ( ! test -d freestnd-c-hdrs-0bsd || ! test -d cc-runtime || ! test -f src/limine.h ); echo $$?),0)
        $(error Please run the ./get-deps script first)
    endif
endif

# Check if CC is Clang.
override CC_IS_CLANG := $(shell ! $(CC) --version 2>/dev/null | grep 'clang' >/dev/null 2>&1; echo $$?)

# If the C compiler is Clang, set the target as needed.
ifeq ($(CC_IS_CLANG),1)
    override CC += \
        -target x86_64-unknown-none
endif

# Keep kernel DWARF relative to the repository. GCC passes the same debug
# prefix map to GAS for preprocessed assembly.
KERNEL_DEBUG_PATHS := -fdebug-prefix-map=$(abspath ..)=.

# Internal C flags that should not be changed by the user.
override CFLAGS += \
    -Wall \
    -Wextra \
    -std=gnu11 \
    -ffreestanding \
    -fno-stack-protector \
    -fno-stack-check \
    -fno-lto \
    -fno-PIC \
    -ffunction-sections \
    -fdata-sections \
    -m64 \
    -march=x86-64 \
    -mcmodel=kernel \
	-masm=intel \
	-Werror \
	$(KERNEL_DEBUG_PATHS) \
	$(INCLUDE_FLAGS) \
	-MMD \
	-MP
#    -nostdinc \

# ^^ -MMD/-MP live in CFLAGS because CFLAGS is what the compile rules actually
# pass. They used to sit in CPPFLAGS below — which no rule has ever passed to
# the compiler — so NO .d FILES WERE EVER GENERATED, `-include $(HEADER_DEPS)`
# faithfully included nothing, and make had ZERO header dependencies. Every rule
# knew only "this .o comes from this .c", so editing a HEADER rebuilt nothing:
# make compared kernel.c (unchanged) against kernel.c.o, said "up to date", and
# handed you an object compiled against the OLD header. The build lied, silently,
# every time you touched a header — hence the standing "always make -C kernel
# clean" folklore. (It cost a full debug cycle on 2026-07-12: a CONFIG.h edit
# adding DEBUG_PIPE left kernel.c stale, so kDebugLevel kept the old value and
# the new trace printed nothing.)
#
# What they do: gcc has already read every #include while compiling, so -MMD
# tells it to also emit that list as a makefile fragment (obj/foo.c.d), which
# `-include $(HEADER_DEPS)` pulls in. Now make knows foo.c.o depends on CONFIG.h
# and rebuilds it. Self-maintaining: every compile regenerates the .d with the
# current include list, so it can never drift. -MMD (not -MD) lists only OUR
# headers, not system ones; -MP adds a phony target per header so DELETING a
# header doesn't hard-fail with "no rule to make target".

# Internal C preprocessor flags that should not be changed by the user.
# NOTE: no compile rule passes $(CPPFLAGS) — it is effectively dead. Left in
# place (minus the dep flags, which moved to CFLAGS where they are actually
# used) rather than deleted, because the -I/-isystem entries would change header
# resolution if they were ever wired up, and that is a separate decision.
override CPPFLAGS := \
    -I src \
    -isystem freestnd-c-hdrs-0bsd \
    $(CPPFLAGS)

# Internal nasm flags that should not be changed by the user.
override NASMFLAGS += \
    -Wall \
    -f elf64

# Internal linker flags that should not be changed by the user.
override LDFLAGS += \
    -m elf_x86_64 \
    -nostdlib \
    -static \
    -z max-page-size=0x1000 \
    -gc-sections \
    -T linker.ld

# Use "find" to glob all *.c, *.S, and *.asm files in the tree.
# asm-offsets.c is a build tool, not a kernel object — handled separately.
override SRC_CFILES := $(filter-out src/asm-offsets.c,$(shell find src -type f -name '*.c' | LC_ALL=C sort))
# test/elf and test/shlib hold standalone freestanding fixture sources (built
# by their own sub-Makefiles via the test-elf/test-shlib targets below, with
# their own -fpie/-fPIC flags) — they are not kernel test code and must not
# be compiled into the kernel binary, unlike test_main.c/test_vma_*.c.
#
# EXCLUDED BY DIRECTORY, NOT BY NAME. This was a hand-written list of all
# sixteen fixture files, which is an inventory of somebody else's directory
# and went stale the first time one was renamed: hog.c became nosyscall.c on
# 2026-08-29, the list still said hog.c, and the fixture was quietly compiled
# INTO the kernel. Nothing complained — a spare ring-3 `_start` does not clash
# with the kernel's entry point, so it linked, booted and ran, carrying dead
# code nobody had asked for. A `%` pattern cannot be stale: the rule is "no
# .c under test/elf or test/shlib", which is the rule that was meant all along.
override TEST_CFILES := $(filter-out test/elf/% test/shlib/%,$(shell find test -type f -name '*.c' 2>/dev/null | LC_ALL=C sort))
override CFILES := $(SRC_CFILES) $(TEST_CFILES)
override ASFILES := $(shell find src -type f -name '*.S' | LC_ALL=C sort)
override NASMFILES := $(shell find src -type f -name '*.asm' | LC_ALL=C sort)
override OBJ := $(patsubst src/%,obj/%,$(SRC_CFILES:.c=.c.o) $(ASFILES:.S=.S.o) $(NASMFILES:.asm=.asm.o)) \
    $(patsubst test/%,obj/test/%,$(TEST_CFILES:.c=.c.o))
override OBJ += obj/shared/decoration.c.o obj/shared/copy_fill.c.o obj/shared/damage.c.o
override HEADER_DEPS := $(patsubst src/%,obj/%,$(SRC_CFILES:.c=.c.d) $(ASFILES:.S=.S.d)) \
    $(patsubst test/%,obj/test/%,$(TEST_CFILES:.c=.c.d)) obj/shared/decoration.c.d obj/shared/copy_fill.c.d obj/shared/damage.c.d

# Ported code lives in ports/, outside the find above, with rules and flags of
# its own: each port's .mk says how and why.
# The plane composer (gui/plane_compose.h) runs under kGuiLock at every
# picture a plane shows, over rows the size of a video: -O2, while the rest
# of the kernel keeps -O0. Pure and integer only, so nothing else about it
# changes; tools/test_plane_compose_host.sh proves it at its own flags.
obj/gui/plane_compose.c.o: override CFLAGS += -O2
# Gallery samples each front buffer while holding the GUI lock.
obj/gui/switcher.c.o: override CFLAGS += -O2

include ports/sbc/sbc.mk
override OBJ += $(SBC_OBJ)
override HEADER_DEPS += $(SBC_OBJ:.o=.d)


# Default target.
.PHONY: all
all: bin/$(OUTPUT)

# Link rules for building the C compiler runtime.
cc-runtime-x86_64/cc-runtime.a: GNUmakefile cc-runtime/*
	rm -rf cc-runtime-x86_64
	cp -r cc-runtime cc-runtime-x86_64
	$(MAKE) -C cc-runtime-x86_64 -f cc-runtime.mk \
		CC="$(CC)" \
		AR="$(AR)" \
		CFLAGS="$(CFLAGS)" \
		CPPFLAGS='-isystem ../freestnd-c-hdrs-0bsd -DCC_RUNTIME_NO_FLOAT'

# Fingerprint the linked kernel ELF with its ID field still empty. Use
# the first 16 hex digits in the boot banner. Updating the reserved field in
# the host ELF keeps its DWARF and the deployment image's addresses aligned.
bin/$(OUTPUT): GNUmakefile linker.ld $(OBJ) cc-runtime-x86_64/cc-runtime.a
	@mkdir -p "$$(dirname $@)"
	$(LD) $(OBJ) cc-runtime-x86_64/cc-runtime.a $(LDFLAGS) -o obj/kernel-linked.elf
	@digest=$$(sha256sum obj/kernel-linked.elf) && printf '%.16s\0' "$$digest" > obj/kernel-build-id
	$(OBJCOPY) --update-section .os64_build_id=obj/kernel-build-id obj/kernel-linked.elf $@.tmp
	mv $@.tmp $@
# Include header dependencies.
-include $(HEADER_DEPS)

# Compilation rules for *.c files.
obj/shared/%.c.o: ../shared/%.c GNUmakefile
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) -c $< -o $@

obj/%.c.o: src/%.c GNUmakefile
	@mkdir -p "$$(dirname $@)"
	@$(CC) $(CFLAGS) -c $< -o $@

obj/test/%.c.o: test/%.c GNUmakefile
	@mkdir -p "$$(dirname $@)"
	@$(CC) $(CFLAGS) -c $< -o $@

# Generate struct-field offsets header used by .S files.
# Compiles asm-offsets.c to assembly, extracts "=> NAME VALUE" lines.
#
# -MMD IS LOAD-BEARING HERE, and this rule went without it until 2026-08-23.
# The prerequisites used to be `src/asm-offsets.c GNUmakefile` alone — the
# GENERATOR, but not the HEADERS whose struct layouts it measures. So changing
# a struct that assembly reaches into (thread_t, task_t, core_local_storage_t)
# left this header untouched, and every .S file assembled against offsets for
# a layout that no longer existed.
#
# It bit on the day the signals work shrank thread_t by 264 bytes:
# THREAD_OWNERTASK_OFFSET stayed at its old 384, task_exit_asm.S read
# `ownerTask` from the middle of some other field, and the garbage pointer
# surfaced as a #PF in a handle closer three frames away — a fault with no
# visible connection to the change that caused it. A clean build "fixed" it,
# which is the classic shape of this bug and the reason it is worth a comment
# this long.
#
# This is the same species as the -MMD lesson already in SUCCESSION.md's
# fingerprint table ("a struct field reads NULL/garbage in ONE binary while
# everything else tests green"), which cost two days across the kernel and
# userland in July. A generated header is a build artifact like any other: it
# depends on everything it reads.
include/asm-offsets.h: src/asm-offsets.c GNUmakefile
	@mkdir -p obj include
	@$(CC) $(CFLAGS) -isystem freestnd-c-hdrs-0bsd -MMD -MP -MF obj/asm-offsets.d -MT $@ -S -o obj/asm-offsets.s $<
	@echo "/* auto-generated from src/asm-offsets.c — do not edit */" > $@
	@awk '/=>/ { print "#define", $$2, $$3 }' obj/asm-offsets.s >> $@

# ...and the dependency file that rule just wrote, so the header rebuilds when
# any struct it measures changes. Named separately from HEADER_DEPS because it
# must be included whether or not any .c/.S object exists yet.
-include obj/asm-offsets.d

# Compilation rules for *.S files (depend on asm-offsets.h so offsets stay current).
obj/driver/system/usb/bt_firmware.S.o: ../firmware/intel/ibt-0041-0041.sfi ../firmware/intel/ibt-0041-0041.ddc ../firmware/intel/LICENCE.ibt_firmware
obj/driver/net/ax210_firmware.S.o: ../firmware/intel/ax210-wifi/iwlwifi-ty-a0-gf-a0-77.ucode \
                                 ../firmware/intel/ax210-wifi/iwlwifi-ty-a0-gf-a0.pnvm \
                                 ../firmware/intel/ax210-wifi/LICENCE.iwlwifi_firmware

obj/%.S.o: src/%.S include/asm-offsets.h GNUmakefile
	@mkdir -p "$$(dirname $@)"
	@$(CC) $(CFLAGS) -c $< -o $@

# Compilation rules for *.asm (nasm) files.
obj/%.asm.o: src/%.asm GNUmakefile
	@mkdir -p "$$(dirname $@)"
	@nasm $(NASMFLAGS) $< -o $@

# Remove object files and the final executable.
.PHONY: clean
clean:
	rm -rf bin obj cc-runtime-x86_64 include/asm-offsets.h

# Remove everything built and generated including downloaded dependencies.
.PHONY: distclean
distclean: clean
	rm -rf freestnd-c-hdrs-0bsd cc-runtime src/limine.h

# Install the final built executable to its final on-root location.
.PHONY: install
install: all
	install -d "$(DESTDIR)$(PREFIX)/share/$(OUTPUT)"
	install -m 644 bin/$(OUTPUT) "$(DESTDIR)$(PREFIX)/share/$(OUTPUT)/"

# Try to undo whatever the "install" target did.
.PHONY: uninstall
uninstall:
	rm -f "$(DESTDIR)$(PREFIX)/share/$(OUTPUT)/$(OUTPUT)"
	-rmdir "$(DESTDIR)$(PREFIX)/share/$(OUTPUT)"

.PHONY: test-shlib
test-shlib:
	$(MAKE) -C test/shlib OUTPUT=../../bin/libtest.so CC="$(CC)" LD="$(LD)"

# dyn_consumer (built by test-elf below) links against libtest.so, so the
# library has to exist first.
.PHONY: test-elf
test-elf: test-shlib
	$(MAKE) -C test/elf OUTPUT=../../bin/test_elf CC="$(CC)" LD="$(LD)"
