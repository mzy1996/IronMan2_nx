// SQLite stubs: the iOS5 runtime state APIs would use it; the Switch port has no sqlite3 for ARM32.
// Every call reports failure so callers take their error path.
#pragma once
#include <stdint.h>

typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;

int sqlite3_open_v2(const char *filename, sqlite3 **ppDb, int flags, const char *zVfs);
int sqlite3_close(sqlite3 *db);
int sqlite3_prepare_v2(sqlite3 *db, const char *zSql, int nByte, sqlite3_stmt **ppStmt, const char **pzTail);
int sqlite3_step(sqlite3_stmt *stmt);
int sqlite3_finalize(sqlite3_stmt *stmt);
int sqlite3_column_count(sqlite3_stmt *stmt);
const void *sqlite3_column_blob(sqlite3_stmt *stmt, int i);
int sqlite3_column_bytes(sqlite3_stmt *stmt, int i);
const unsigned char *sqlite3_column_text(sqlite3_stmt *stmt, int i);
int sqlite3_bind_blob(sqlite3_stmt *stmt, int i, const void *p, int n, void (*xDel)(void *));
int sqlite3_bind_text(sqlite3_stmt *stmt, int i, const char *s, int n, void (*xDel)(void *));
const char *sqlite3_errmsg(sqlite3 *db);
void *sqlite3_malloc(int n);
void sqlite3_free(void *p);
