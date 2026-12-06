#include "sqlite3.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#define ARCA_SQLITE_MAX_POOL 16

typedef struct {
    sqlite3* conns[ARCA_SQLITE_MAX_POOL];
    int in_use[ARCA_SQLITE_MAX_POOL];
    int size;
    char path[512];
    pthread_mutex_t lock;
} ArcaSqlitePool;

typedef struct {
    sqlite3* db;
    int active;
} ArcaSqliteTx;

static void apply_production_pragmas(sqlite3* db) {
    sqlite3_exec(db, "PRAGMA journal_mode=WAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA synchronous=NORMAL;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA foreign_keys=ON;", NULL, NULL, NULL);
    sqlite3_exec(db, "PRAGMA temp_store=MEMORY;", NULL, NULL, NULL);
    sqlite3_busy_timeout(db, 5000);
}

int64_t arca_sqlite_open(const char* path) {
    sqlite3* db = NULL;
    if (!path || sqlite3_open(path, &db) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return 0;
    }
    apply_production_pragmas(db);
    return (int64_t)(intptr_t)db;
}

const char* arca_sqlite_errmsg(int64_t handle) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    return db ? sqlite3_errmsg(db) : "null database handle";
}

int32_t arca_sqlite_exec(int64_t handle, const char* sql) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (!db || !sql) return -1;
    return sqlite3_exec(db, sql, NULL, NULL, NULL) == SQLITE_OK ? 0 : -1;
}

int64_t arca_sqlite_changes(int64_t handle) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    return db ? (int64_t)sqlite3_changes(db) : 0;
}

int64_t arca_sqlite_last_insert_rowid(int64_t handle) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    return db ? (int64_t)sqlite3_last_insert_rowid(db) : 0;
}

int64_t arca_sqlite_prepare(int64_t handle, const char* sql) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (!db || !sql) return 0;
    sqlite3_stmt* stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return 0;
    return (int64_t)(intptr_t)stmt;
}

int32_t arca_sqlite_bind_i64(int64_t stmt_h, int32_t idx, int64_t val) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt && sqlite3_bind_int64(stmt, idx, val) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_bind_f64(int64_t stmt_h, int32_t idx, double val) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt && sqlite3_bind_double(stmt, idx, val) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_bind_null(int64_t stmt_h, int32_t idx) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt && sqlite3_bind_null(stmt, idx) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_bind_str(int64_t stmt_h, int32_t idx, const char* text) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return -1;
    return sqlite3_bind_text(stmt, idx, text ? text : "", -1, SQLITE_TRANSIENT) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_bind_blob(int64_t stmt_h, int32_t idx, const uint8_t* data, int32_t len) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return -1;
    return sqlite3_bind_blob(stmt, idx, data, len, SQLITE_TRANSIENT) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_step(int64_t stmt_h) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return -1;
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_ROW) return 1;
    if (rc == SQLITE_DONE) return 0;
    return -1;
}

int32_t arca_sqlite_reset(int64_t stmt_h) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return -1;
    sqlite3_clear_bindings(stmt);
    return sqlite3_reset(stmt) == SQLITE_OK ? 0 : -1;
}

int32_t arca_sqlite_col_count(int64_t stmt_h) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt ? sqlite3_column_count(stmt) : 0;
}

int32_t arca_sqlite_col_is_null(int64_t stmt_h, int32_t col) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return 1;
    return sqlite3_column_type(stmt, col) == SQLITE_NULL ? 1 : 0;
}

int64_t arca_sqlite_col_i64(int64_t stmt_h, int32_t col) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt ? sqlite3_column_int64(stmt, col) : 0;
}

double arca_sqlite_col_f64(int64_t stmt_h, int32_t col) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    return stmt ? sqlite3_column_double(stmt, col) : 0.0;
}

#define ARCA_SQLITE_STR_SLOTS 32

const char* arca_sqlite_col_str(int64_t stmt_h, int32_t col) {
    static __thread char* slots[ARCA_SQLITE_STR_SLOTS];
    static __thread size_t caps[ARCA_SQLITE_STR_SLOTS];
    static __thread size_t next = 0;

    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (!stmt) return "";
    const unsigned char* txt = sqlite3_column_text(stmt, col);
    if (!txt) return "";

    size_t len = strlen((const char*)txt);
    size_t slot = next;
    next = (next + 1) % ARCA_SQLITE_STR_SLOTS;
    if (caps[slot] < len + 1) {
        size_t new_cap = len + 1;
        if (new_cap < 256) new_cap = 256;
        char* grown = (char*)realloc(slots[slot], new_cap);
        if (!grown) return "";
        slots[slot] = grown;
        caps[slot] = new_cap;
    }
    memcpy(slots[slot], txt, len + 1);
    return slots[slot];
}

void arca_sqlite_finalize(int64_t stmt_h) {
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    if (stmt) sqlite3_finalize(stmt);
}

int64_t arca_sqlite_query_int(int64_t handle, const char* sql) {
    int64_t stmt = arca_sqlite_prepare(handle, sql);
    if (stmt == 0) return -1;
    int64_t val = 0;
    if (arca_sqlite_step(stmt) == 1) val = arca_sqlite_col_i64(stmt, 0);
    arca_sqlite_finalize(stmt);
    return val;
}

void arca_sqlite_close(int64_t handle) {
    sqlite3* db = (sqlite3*)(intptr_t)handle;
    if (db) sqlite3_close(db);
}

int64_t arca_sqlite_pool_create(const char* path, int32_t pool_size) {
    if (!path || pool_size <= 0) return 0;
    if (pool_size > ARCA_SQLITE_MAX_POOL) pool_size = ARCA_SQLITE_MAX_POOL;
    ArcaSqlitePool* pool = (ArcaSqlitePool*)calloc(1, sizeof(ArcaSqlitePool));
    if (!pool) return 0;
    pthread_mutex_init(&pool->lock, NULL);
    pool->size = pool_size;
    snprintf(pool->path, sizeof(pool->path), "%s", path);
    for (int i = 0; i < pool_size; i++) {
        if (sqlite3_open(path, &pool->conns[i]) == SQLITE_OK) {
            apply_production_pragmas(pool->conns[i]);
        }
    }
    return (int64_t)(intptr_t)pool;
}

int64_t arca_sqlite_pool_acquire(int64_t pool_handle) {
    ArcaSqlitePool* pool = (ArcaSqlitePool*)(intptr_t)pool_handle;
    if (!pool) return 0;
    pthread_mutex_lock(&pool->lock);
    int64_t conn = 0;
    for (int i = 0; i < pool->size; i++) {
        if (!pool->in_use[i] && pool->conns[i]) {
            pool->in_use[i] = 1;
            conn = (int64_t)(intptr_t)pool->conns[i];
            break;
        }
    }
    pthread_mutex_unlock(&pool->lock);
    return conn;
}

void arca_sqlite_pool_release(int64_t pool_handle, int64_t conn_handle) {
    ArcaSqlitePool* pool = (ArcaSqlitePool*)(intptr_t)pool_handle;
    sqlite3* db = (sqlite3*)(intptr_t)conn_handle;
    if (!pool || !db) return;
    pthread_mutex_lock(&pool->lock);
    for (int i = 0; i < pool->size; i++) {
        if (pool->conns[i] == db) { pool->in_use[i] = 0; break; }
    }
    pthread_mutex_unlock(&pool->lock);
}

void arca_sqlite_pool_close(int64_t pool_handle) {
    ArcaSqlitePool* pool = (ArcaSqlitePool*)(intptr_t)pool_handle;
    if (!pool) return;
    pthread_mutex_lock(&pool->lock);
    for (int i = 0; i < pool->size; i++) {
        if (pool->conns[i]) { sqlite3_close(pool->conns[i]); pool->conns[i] = NULL; }
    }
    pthread_mutex_unlock(&pool->lock);
    pthread_mutex_destroy(&pool->lock);
    free(pool);
}

int64_t arca_sqlite_tx_begin(int64_t db_h) {
    sqlite3* db = (sqlite3*)(intptr_t)db_h;
    if (!db) return 0;
    if (sqlite3_exec(db, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) return 0;
    ArcaSqliteTx* tx = (ArcaSqliteTx*)calloc(1, sizeof(ArcaSqliteTx));
    if (!tx) { sqlite3_exec(db, "ROLLBACK;", NULL, NULL, NULL); return 0; }
    tx->db = db;
    tx->active = 1;
    return (int64_t)(intptr_t)tx;
}

int32_t arca_sqlite_tx_exec(int64_t tx_h, const char* sql) {
    ArcaSqliteTx* tx = (ArcaSqliteTx*)(intptr_t)tx_h;
    if (!tx || !tx->active || !sql) return -1;
    if (sqlite3_exec(tx->db, sql, NULL, NULL, NULL) != SQLITE_OK) {
        sqlite3_exec(tx->db, "ROLLBACK;", NULL, NULL, NULL);
        tx->active = 0;
        return -1;
    }
    return 0;
}

int32_t arca_sqlite_tx_commit(int64_t tx_h) {
    ArcaSqliteTx* tx = (ArcaSqliteTx*)(intptr_t)tx_h;
    if (!tx || !tx->active) return -1;
    int rc = sqlite3_exec(tx->db, "COMMIT;", NULL, NULL, NULL);
    if (rc != SQLITE_OK) {
        sqlite3_exec(tx->db, "ROLLBACK;", NULL, NULL, NULL);
        tx->active = 0;
        return -1;
    }
    tx->active = 0;
    return 0;
}

int32_t arca_sqlite_tx_rollback(int64_t tx_h) {
    ArcaSqliteTx* tx = (ArcaSqliteTx*)(intptr_t)tx_h;
    if (!tx) return -1;
    if (tx->active) {
        sqlite3_exec(tx->db, "ROLLBACK;", NULL, NULL, NULL);
        tx->active = 0;
    }
    return 0;
}

void arca_sqlite_tx_auto_rollback(int64_t tx_h) {
    ArcaSqliteTx* tx = (ArcaSqliteTx*)(intptr_t)tx_h;
    if (!tx) return;
    if (tx->active) {
        sqlite3_exec(tx->db, "ROLLBACK;", NULL, NULL, NULL);
        tx->active = 0;
    }
    free(tx);
}
