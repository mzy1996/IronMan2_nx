// SQLite stubs (see sqlite3.h): every operation fails cleanly.
#include <stddef.h>
#include <sqlite3.h>

struct sqlite3 { int dummy; };
struct sqlite3_stmt { int dummy; };

int sqlite3_open_v2(const char *f, sqlite3 **db, int flags, const char *vfs) {
    (void)f; (void)flags; (void)vfs;
    if (db) *db = 0;
    return 14; // SQLITE_CANTOPEN
}
int sqlite3_close(sqlite3 *db) { (void)db; return 0; }
int sqlite3_prepare_v2(sqlite3 *db, const char *z, int n, sqlite3_stmt **s, const char **tail) {
    (void)db; (void)z; (void)n; (void)tail;
    if (s) *s = 0;
    return 1;
}
int sqlite3_step(sqlite3_stmt *s) { (void)s; return 101; }
int sqlite3_finalize(sqlite3_stmt *s) { (void)s; return 0; }
int sqlite3_column_count(sqlite3_stmt *s) { (void)s; return 0; }
const void *sqlite3_column_blob(sqlite3_stmt *s, int i) { (void)s; (void)i; return 0; }
int sqlite3_column_bytes(sqlite3_stmt *s, int i) { (void)s; (void)i; return 0; }
const unsigned char *sqlite3_column_text(sqlite3_stmt *s, int i) { (void)s; (void)i; return 0; }
int sqlite3_bind_blob(sqlite3_stmt *s, int i, const void *p, int n, void (*d)(void *)) {
    (void)s; (void)i; (void)p; (void)n; (void)d;
    return 1;
}
int sqlite3_bind_text(sqlite3_stmt *s, int i, const char *t, int n, void (*d)(void *)) {
    (void)s; (void)i; (void)t; (void)n; (void)d;
    return 1;
}
const char *sqlite3_errmsg(sqlite3 *db) { (void)db; return "sqlite3 no disponible"; }
void *sqlite3_malloc(int n) { (void)n; return 0; }
void sqlite3_free(void *p) { (void)p; }
