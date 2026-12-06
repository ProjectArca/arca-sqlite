#include <sqlite3.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

int64_t arca_sqlite_open(const char* path) {
    sqlite3* db = NULL;
    if (sqlite3_open(path, &db) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    // Production-ready defaults per Arca Master Plan 7.3
    sqlite3_exec(db, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA synchronous=NORMAL;", NULL, NULL, NULL);
    sqlite3_busy_timeout(db, 5000);
    return (int64_t)(intptr_t)db;
}

int32_t arca_sqlite_exec(int64_t handle, const char* sql) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (!db || !sql) return -1;
    return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

int64_t arca_sqlite_query_int(int64_t handle, const char* sql) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (!db || !sql) return -1;
    sqlite3_stmt* stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return -1;
    int64_t val = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        val = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return val;
}

void arca_sqlite_close(int64_t handle) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (db) sqlite3_close(db);
}
