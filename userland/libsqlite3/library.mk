LIBSQLITE3_SO := $(BIN)/libsqlite3.so
LIBSQLITE3_BASE := $(patsubst libsqlite3.so=%,%,$(filter libsqlite3.so=%,$(LIB_BASE_PAIRS)))
LIBSQLITE3_OBJS := $(OBJ)/pic/libsqlite3/upstream/sqlite3.c.o $(OBJ)/pic/libsqlite3/port/os64.c.o
# Single-threaded SQLite with in-memory temporary storage. VACUUM needs
# one attachment slot for its transient copy.
LIBSQLITE3_FLAGS := $(LIBOS64_CFLAGS) -fno-builtin -Ilibsqlite3/upstream \
    -DSQLITE_OS_OTHER=1 -DSQLITE_THREADSAFE=0 -DSQLITE_TEMP_STORE=3 \
    -DSQLITE_OMIT_LOAD_EXTENSION -DSQLITE_OMIT_WAL -DSQLITE_OMIT_LOCALTIME \
    -DSQLITE_DEFAULT_FOREIGN_KEYS=1 -DSQLITE_DQS=0 -DSQLITE_MAX_ATTACHED=1

$(OBJ)/pic/libsqlite3/upstream/sqlite3.c.o: LIBSQLITE3_FLAGS += -Ilibsqlite3/port/compat -DNDEBUG -Os \
    -Wno-implicit-fallthrough -Wno-unused-parameter
$(OBJ)/pic/libsqlite3/%.c.o: libsqlite3/%.c libsqlite3/library.mk GNUmakefile
	@mkdir -p "$(@D)"
	$(CC) $(LIBSQLITE3_FLAGS) -c $< -o $@

$(LIBSQLITE3_SO): $(LIBSQLITE3_OBJS) $(LIBMATH_SO) $(LIBOS64_SO) link/lib.ld tools/app_bases.py libsqlite3/exports.map
	$(LD) --defsym LIB_BASE=$(LIBSQLITE3_BASE) --defsym LIB_SLOT_SIZE=$(LIB_SLOT_SIZE) \
	    $(SHARED_LIB_LDFLAGS) -soname libsqlite3.so --no-undefined --no-as-needed \
	    --version-script=libsqlite3/exports.map -o $@ $(LIBSQLITE3_OBJS) $(LIBMATH_SO) $(LIBOS64_SO)

$(OBJ)/apps/sqlite3/%.c.o: CFLAGS += -Ilibsqlite3/upstream
$(OBJ)/tests/sqlitetest/%.c.o: CFLAGS += -Ilibsqlite3/upstream
-include $(LIBSQLITE3_OBJS:.o=.d)
.PHONY: sqlite3
sqlite3: $(BIN)/sqlite3
