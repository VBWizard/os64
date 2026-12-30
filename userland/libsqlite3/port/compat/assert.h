#ifndef NDEBUG
#error The SQLite release build expects NDEBUG
#endif
#define assert(expr) ((void)0)
