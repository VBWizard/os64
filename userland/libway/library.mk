# libway is a browsing session (docs/completed/06-navigator.md): the history,
# how a page is loaded, and the judgements about what a page asks for,
# apart from whatever draws them. It records DT_NEEDED edges on libfetch
# (the I/O half), libpage (what a page asks), libhtml (the tree a page
# is) and libos64.
LIBWAY_SRCS := libway/session.c libway/load.c libway/jar.c libway/cache.c libway/origin.c \
               libway/frame_policy.c libway/opener_policy.c libway/suffix.c libway/sandbox.c libway/csp.c \
               libway/permissions_policy.c
# The public-suffix table is generated from the pinned list at build time
# (PUBLIC_SUFFIX.md) and never checked in, so it is an object of its own
# beside the sources'.
LIBWAY_SUFFIX_TABLE := $(OBJ)/pic/libway/suffix_table.c
LIBWAY_OBJS := $(patsubst %,$(OBJ)/pic/%.o,$(LIBWAY_SRCS)) $(LIBWAY_SUFFIX_TABLE).o
LIBWAY_SO := $(BIN)/libway.so
LIBWAY_CFLAGS = $(LIBOS64_CFLAGS) -O2 -fvisibility=hidden -I$(CURDIR)/libway/include
LIBWAY_BASE = $(patsubst libway.so=%,%,$(filter libway.so=%,$(LIB_BASE_PAIRS)))
LIBWAY_LDFLAGS = $(SHARED_LIB_LDFLAGS) -soname libway.so

# library.mk holds the object list and the link flags: removing a source
# creates no newer object, so without it the old library would look current.
$(LIBWAY_SO): $(LIBWAY_OBJS) $(LIBFETCH_SO) $(LIBPAGE_SO) $(LIBHTML_SO) $(LIBOS64_SO) \
              $(CURDIR)/link/lib.ld $(CURDIR)/tools/app_bases.py libway/library.mk
	@mkdir -p "$(BIN)"
	$(LD) --defsym LIB_BASE=$(LIBWAY_BASE) \
	      --defsym LIB_SLOT_SIZE=$(LIB_SLOT_SIZE) $(LIBWAY_LDFLAGS) --no-as-needed \
	      -o $@ $(LIBWAY_OBJS) $(LIBFETCH_SO) $(LIBPAGE_SO) $(LIBHTML_SO) $(LIBOS64_SO)
	@printf '  %-10s prelinked at %s\n' "libway.so" "$(LIBWAY_BASE)"

$(OBJ)/pic/libway/%.c.o: libway/%.c libway/library.mk GNUmakefile
	@mkdir -p "$(dir $@)"
	$(CC) $(LIBWAY_CFLAGS) -c $< -o $@

$(LIBWAY_SUFFIX_TABLE): libway/psl/public_suffix_list.dat tools/psl_table.py
	@mkdir -p "$(@D)"
	$(CURDIR)/tools/psl_table.py libway/psl/public_suffix_list.dat $@

$(LIBWAY_SUFFIX_TABLE).o: $(LIBWAY_SUFFIX_TABLE) libway/library.mk GNUmakefile
	$(CC) $(LIBWAY_CFLAGS) -I$(CURDIR)/libway -c $< -o $@

-include $(LIBWAY_OBJS:.o=.d)
