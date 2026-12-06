#include "sqlite3.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define QB_SELECT 0
#define QB_INSERT 1
#define QB_UPDATE 2
#define QB_DELETE 3
#define QB_MAX_FIELDS 32

typedef struct {
    int is_int;
    int64_t i_val;
    char* s_val;
} QbParam;

typedef struct {
    int kind;
    char table[128];
    char cols[256];
    char set_cols[QB_MAX_FIELDS][64];
    QbParam set_params[QB_MAX_FIELDS];
    int set_count;
    char where_sql[QB_MAX_FIELDS][96];
    QbParam where_params[QB_MAX_FIELDS];
    int where_count;
    char order_col[64];
    int order_asc;
    int has_order;
    int64_t limit_val;
} ArcaQueryBuilder;

static void safe_ident(const char* in, char* out, size_t cap, int allow_list) {
    size_t j = 0;
    if (!in || cap == 0) { if (cap) out[0] = '\0'; return; }
    if (!allow_list) {
        int dots = 0;
        for (size_t i = 0; in[i] && j + 1 < cap; i++) {
            unsigned char c = (unsigned char)in[i];
            if (c == '.') {
                if (dots > 0 || j == 0) continue;
                dots++;
                out[j++] = '.';
            } else if (isalnum(c) || c == '_') {
                if (j == 0 && isdigit(c)) continue;
                out[j++] = (char)c;
            }
        }
        if (j > 0 && out[j - 1] == '.') j--;
        out[j] = '\0';
        return;
    }
    const char* p = in;
    while (*p && j + 1 < cap) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (!*p) break;
        if (j > 0) {
            if (j + 2 >= cap) break;
            out[j++] = ',';
            out[j++] = ' ';
        }
        if (*p == '*' && (p[1] == '\0' || p[1] == ',' || p[1] == ' ')) {
            out[j++] = '*';
            p++;
            continue;
        }
        int dots = 0;
        size_t seg_start = j;
        while (*p && *p != ',' && *p != ' ' && *p != '\t' && j + 1 < cap) {
            unsigned char c = (unsigned char)*p++;
            if (c == '.') {
                if (dots == 0 && j > seg_start) { dots++; out[j++] = '.'; }
            } else if (isalnum(c) || c == '_') {
                if (j == seg_start && isdigit(c)) continue;
                out[j++] = (char)c;
            }
        }
        if (j > seg_start && out[j - 1] == '.') j--;
        while (*p && *p != ',') p++;
    }
    out[j] = '\0';
}

static const char* safe_op(const char* op) {
    if (!op) return "=";
    if (strcmp(op, "=") == 0 || strcmp(op, "!=") == 0 || strcmp(op, "<") == 0
        || strcmp(op, ">") == 0 || strcmp(op, "<=") == 0 || strcmp(op, ">=") == 0
        || strcmp(op, "LIKE") == 0) {
        return op;
    }
    return "=";
}

int64_t arca_sqlite_qb_new(int32_t kind, const char* table, const char* cols) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)calloc(1, sizeof(ArcaQueryBuilder));
    if (!qb) return 0;
    qb->kind = kind;
    qb->limit_val = -1;
    safe_ident(table, qb->table, sizeof(qb->table), 0);
    if (cols && cols[0]) safe_ident(cols, qb->cols, sizeof(qb->cols), 1);
    else snprintf(qb->cols, sizeof(qb->cols), "*");
    return (int64_t)(intptr_t)qb;
}

void arca_sqlite_qb_set_str(int64_t qb_h, const char* col, const char* val) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || qb->set_count >= QB_MAX_FIELDS || !col) return;
    int idx = qb->set_count++;
    safe_ident(col, qb->set_cols[idx], 64, 0);
    qb->set_params[idx].is_int = 0;
    qb->set_params[idx].s_val = strdup(val ? val : "");
}

void arca_sqlite_qb_set_i64(int64_t qb_h, const char* col, int64_t val) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || qb->set_count >= QB_MAX_FIELDS || !col) return;
    int idx = qb->set_count++;
    safe_ident(col, qb->set_cols[idx], 64, 0);
    qb->set_params[idx].is_int = 1;
    qb->set_params[idx].i_val = val;
}

void arca_sqlite_qb_where_str(int64_t qb_h, const char* col, const char* op, const char* val) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || qb->where_count >= QB_MAX_FIELDS || !col) return;
    char scol[64];
    safe_ident(col, scol, sizeof(scol), 0);
    int idx = qb->where_count++;
    snprintf(qb->where_sql[idx], 96, "%s %s ?", scol, safe_op(op));
    qb->where_params[idx].is_int = 0;
    qb->where_params[idx].s_val = strdup(val ? val : "");
}

void arca_sqlite_qb_where_i64(int64_t qb_h, const char* col, const char* op, int64_t val) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || qb->where_count >= QB_MAX_FIELDS || !col) return;
    char scol[64];
    safe_ident(col, scol, sizeof(scol), 0);
    int idx = qb->where_count++;
    snprintf(qb->where_sql[idx], 96, "%s %s ?", scol, safe_op(op));
    qb->where_params[idx].is_int = 1;
    qb->where_params[idx].i_val = val;
}

void arca_sqlite_qb_order(int64_t qb_h, const char* col, int32_t asc) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || !col) return;
    safe_ident(col, qb->order_col, sizeof(qb->order_col), 0);
    qb->order_asc = asc ? 1 : 0;
    qb->has_order = qb->order_col[0] != '\0';
}

void arca_sqlite_qb_limit(int64_t qb_h, int64_t limit) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (qb && limit >= 0) qb->limit_val = limit;
}

static void append_where_tail(ArcaQueryBuilder* qb, char* out, size_t cap) {
    if (qb->where_count > 0) {
        strncat(out, " WHERE ", cap - strlen(out) - 1);
        for (int i = 0; i < qb->where_count; i++) {
            if (i > 0) strncat(out, " AND ", cap - strlen(out) - 1);
            strncat(out, qb->where_sql[i], cap - strlen(out) - 1);
        }
    }
    if (qb->has_order) {
        strncat(out, " ORDER BY ", cap - strlen(out) - 1);
        strncat(out, qb->order_col, cap - strlen(out) - 1);
        strncat(out, qb->order_asc ? " ASC" : " DESC", cap - strlen(out) - 1);
    }
    if (qb->limit_val >= 0) {
        char lbuf[48];
        snprintf(lbuf, sizeof(lbuf), " LIMIT %lld", (long long)qb->limit_val);
        strncat(out, lbuf, cap - strlen(out) - 1);
    }
}

const char* arca_sqlite_qb_sql(int64_t qb_h) {
    static __thread char slots[8][2048];
    static __thread int idx = 0;
    char* out = slots[idx];
    idx = (idx + 1) & 7;
    out[0] = '\0';
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb || !qb->table[0]) return "";

    size_t cap = 2048;
    if (qb->kind == QB_SELECT) {
        snprintf(out, cap, "SELECT %s FROM %s", qb->cols, qb->table);
        append_where_tail(qb, out, cap);
    } else if (qb->kind == QB_INSERT) {
        snprintf(out, cap, "INSERT INTO %s (", qb->table);
        for (int i = 0; i < qb->set_count; i++) {
            if (i > 0) strncat(out, ", ", cap - strlen(out) - 1);
            strncat(out, qb->set_cols[i], cap - strlen(out) - 1);
        }
        strncat(out, ") VALUES (", cap - strlen(out) - 1);
        for (int i = 0; i < qb->set_count; i++) {
            strncat(out, i > 0 ? ", ?" : "?", cap - strlen(out) - 1);
        }
        strncat(out, ")", cap - strlen(out) - 1);
    } else if (qb->kind == QB_UPDATE) {
        snprintf(out, cap, "UPDATE %s SET ", qb->table);
        for (int i = 0; i < qb->set_count; i++) {
            if (i > 0) strncat(out, ", ", cap - strlen(out) - 1);
            strncat(out, qb->set_cols[i], cap - strlen(out) - 1);
            strncat(out, " = ?", cap - strlen(out) - 1);
        }
        append_where_tail(qb, out, cap);
    } else if (qb->kind == QB_DELETE) {
        snprintf(out, cap, "DELETE FROM %s", qb->table);
        append_where_tail(qb, out, cap);
    }
    return out;
}

static void bind_param(sqlite3_stmt* stmt, int bidx, const QbParam* p) {
    if (p->is_int) sqlite3_bind_int64(stmt, bidx, p->i_val);
    else sqlite3_bind_text(stmt, bidx, p->s_val ? p->s_val : "", -1, SQLITE_TRANSIENT);
}

int64_t arca_sqlite_qb_prepare(int64_t qb_h, int64_t db_h) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    sqlite3* db = (sqlite3*)(intptr_t)db_h;
    if (!qb || !db) return 0;
    const char* sql = arca_sqlite_qb_sql(qb_h);
    sqlite3_stmt* stmt = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) != SQLITE_OK) return 0;
    int bidx = 1;
    if (qb->kind == QB_INSERT || qb->kind == QB_UPDATE) {
        for (int i = 0; i < qb->set_count; i++) bind_param(stmt, bidx++, &qb->set_params[i]);
    }
    for (int i = 0; i < qb->where_count; i++) bind_param(stmt, bidx++, &qb->where_params[i]);
    return (int64_t)(intptr_t)stmt;
}

int32_t arca_sqlite_qb_exec(int64_t qb_h, int64_t db_h) {
    int64_t stmt_h = arca_sqlite_qb_prepare(qb_h, db_h);
    if (stmt_h == 0) return -1;
    sqlite3_stmt* stmt = (sqlite3_stmt*)(intptr_t)stmt_h;
    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);
    return (rc == SQLITE_DONE || rc == SQLITE_ROW) ? 0 : -1;
}

void arca_sqlite_qb_free(int64_t qb_h) {
    ArcaQueryBuilder* qb = (ArcaQueryBuilder*)(intptr_t)qb_h;
    if (!qb) return;
    for (int i = 0; i < qb->set_count; i++) free(qb->set_params[i].s_val);
    for (int i = 0; i < qb->where_count; i++) free(qb->where_params[i].s_val);
    free(qb);
}
