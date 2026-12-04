/*
 * storage.c - Cai dat tang luu tru SQLite cho Chess Network Lab
 *
 * Chuc nang: tao va nang cap luoc do bang du lieu, dam bao toan ven giao dich
 *            (BEGIN IMMEDIATE / COMMIT / ROLLBACK) va chong SQL injection bang prepared statement.
 */

#include "storage.h"
#include <stdio.h>
#include <string.h>

/* Thuc thi mot cau lenh SQL khong tra ve tap ket qua va bao loi ra stderr neu that bai. */
static int exec_sql(Storage *s, const char *sql) {
    char *error = NULL;
    int rc = sqlite3_exec(s->db, sql, NULL, NULL, &error);
    if (rc != SQLITE_OK) {
        fprintf(stderr, "SQLite: %s\n", error ? error : "error");
        sqlite3_free(error);
        return 0;
    }
    return 1;
}

/* Sao chep an toan chuoi cot TEXT tu sqlite3_stmt vao buffer co dinh. */
static void copy_col_text(sqlite3_stmt *q, int col, char *dst, size_t cap) {
    const unsigned char *txt = sqlite3_column_text(q, col);
    if (!txt || cap == 0) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", (const char *)txt);
}

/* Kiem tra va bo sung cot con thieu cho DB cu (migration nhe nhang khi nang cap schema). */
static int ensure_column(Storage *s, const char *table, const char *column, const char *alter_sql) {
    char pragma[128];
    snprintf(pragma, sizeof(pragma), "PRAGMA table_info(%s);", table);

    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(s->db, pragma, -1, &q, NULL) != SQLITE_OK) return 0;

    int found = 0;
    while (sqlite3_step(q) == SQLITE_ROW) {
        const unsigned char *name = sqlite3_column_text(q, 1);
        if (name && strcmp((const char *)name, column) == 0) {
            found = 1;
            break;
        }
    }
    sqlite3_finalize(q);
    if (found) return 1;
    return exec_sql(s, alter_sql);
}

int storage_open(Storage *s, const char *path) {
    s->db = NULL;
    if (sqlite3_open(path, &s->db) != SQLITE_OK) {
        storage_close(s);
        return 0;
    }
    sqlite3_busy_timeout(s->db, 1000);

    /* Buoc 1: Bat khoa ngoai va khoi tao day du 6 bang du lieu chinh cua he thong. */
    const char *schema_sql =
        "PRAGMA foreign_keys=ON;"
        "PRAGMA journal_mode=DELETE;"
        "CREATE TABLE IF NOT EXISTS users("
        "  id INTEGER PRIMARY KEY,"
        "  username TEXT NOT NULL UNIQUE,"
        "  password_hash TEXT NOT NULL,"
        "  elo INTEGER NOT NULL DEFAULT 1200,"
        "  wins INTEGER NOT NULL DEFAULT 0,"
        "  losses INTEGER NOT NULL DEFAULT 0,"
        "  draws INTEGER NOT NULL DEFAULT 0,"
        "  created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  last_login_at TEXT"
        ");"
        "CREATE TABLE IF NOT EXISTS tournaments("
        "  id INTEGER PRIMARY KEY,"
        "  name TEXT NOT NULL,"
        "  max_players INTEGER NOT NULL DEFAULT 4,"
        "  time_control TEXT NOT NULL DEFAULT 'untimed',"
        "  status TEXT NOT NULL DEFAULT 'waiting',"
        "  winner_id INTEGER REFERENCES users(id),"
        "  created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  ended_at TEXT"
        ");"
        "CREATE TABLE IF NOT EXISTS games("
        "  id INTEGER PRIMARY KEY,"
        "  white TEXT NOT NULL,"
        "  black TEXT NOT NULL,"
        "  white_id INTEGER REFERENCES users(id),"
        "  black_id INTEGER REFERENCES users(id),"
        "  mode TEXT NOT NULL DEFAULT 'pvp',"
        "  time_control TEXT NOT NULL DEFAULT 'untimed',"
        "  white_elo_before INTEGER NOT NULL DEFAULT 1200,"
        "  white_elo_after INTEGER NOT NULL DEFAULT 1200,"
        "  black_elo_before INTEGER NOT NULL DEFAULT 1200,"
        "  black_elo_after INTEGER NOT NULL DEFAULT 1200,"
        "  tournament_id INTEGER REFERENCES tournaments(id),"
        "  initial_fen TEXT NOT NULL,"
        "  current_fen TEXT NOT NULL,"
        "  pgn TEXT NOT NULL DEFAULT '',"
        "  result TEXT NOT NULL DEFAULT '*',"
        "  reason TEXT NOT NULL DEFAULT '',"
        "  started_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  ended_at TEXT"
        ");"
        "CREATE TABLE IF NOT EXISTS moves("
        "  game_id INTEGER NOT NULL REFERENCES games(id),"
        "  ply INTEGER NOT NULL,"
        "  uci TEXT NOT NULL,"
        "  san TEXT NOT NULL DEFAULT '',"
        "  fen TEXT NOT NULL,"
        "  time_left_ms INTEGER NOT NULL DEFAULT 0,"
        "  eval_cp INTEGER NOT NULL DEFAULT 0,"
        "  created_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,"
        "  PRIMARY KEY(game_id, ply)"
        ");"
        "CREATE TABLE IF NOT EXISTS elo_history("
        "  id INTEGER PRIMARY KEY,"
        "  user_id INTEGER NOT NULL REFERENCES users(id),"
        "  game_id INTEGER REFERENCES games(id),"
        "  old_elo INTEGER NOT NULL,"
        "  new_elo INTEGER NOT NULL,"
        "  delta INTEGER NOT NULL,"
        "  recorded_at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP"
        ");"
        "CREATE TABLE IF NOT EXISTS tournament_matches("
        "  id INTEGER PRIMARY KEY,"
        "  tournament_id INTEGER NOT NULL REFERENCES tournaments(id),"
        "  round_num INTEGER NOT NULL,"
        "  slot_num INTEGER NOT NULL,"
        "  white_id INTEGER REFERENCES users(id),"
        "  black_id INTEGER REFERENCES users(id),"
        "  game_id INTEGER REFERENCES games(id),"
        "  winner_id INTEGER REFERENCES users(id),"
        "  status TEXT NOT NULL DEFAULT 'pending'"
        ");";

    if (!exec_sql(s, schema_sql)) {
        storage_close(s);
        return 0;
    }

    /* Buoc 2: Tuong thich nguoc neu mo file DB cu tu moc v0.1 (bo sung cot moi neu thieu). */
    if (!ensure_column(s, "games", "white_id", "ALTER TABLE games ADD COLUMN white_id INTEGER REFERENCES users(id);") ||
        !ensure_column(s, "games", "black_id", "ALTER TABLE games ADD COLUMN black_id INTEGER REFERENCES users(id);") ||
        !ensure_column(s, "games", "mode", "ALTER TABLE games ADD COLUMN mode TEXT NOT NULL DEFAULT 'pvp';") ||
        !ensure_column(s, "games", "time_control", "ALTER TABLE games ADD COLUMN time_control TEXT NOT NULL DEFAULT 'untimed';") ||
        !ensure_column(s, "games", "white_elo_before", "ALTER TABLE games ADD COLUMN white_elo_before INTEGER NOT NULL DEFAULT 1200;") ||
        !ensure_column(s, "games", "white_elo_after", "ALTER TABLE games ADD COLUMN white_elo_after INTEGER NOT NULL DEFAULT 1200;") ||
        !ensure_column(s, "games", "black_elo_before", "ALTER TABLE games ADD COLUMN black_elo_before INTEGER NOT NULL DEFAULT 1200;") ||
        !ensure_column(s, "games", "black_elo_after", "ALTER TABLE games ADD COLUMN black_elo_after INTEGER NOT NULL DEFAULT 1200;") ||
        !ensure_column(s, "games", "tournament_id", "ALTER TABLE games ADD COLUMN tournament_id INTEGER REFERENCES tournaments(id);") ||
        !ensure_column(s, "games", "pgn", "ALTER TABLE games ADD COLUMN pgn TEXT NOT NULL DEFAULT '';") ||
        !ensure_column(s, "moves", "san", "ALTER TABLE moves ADD COLUMN san TEXT NOT NULL DEFAULT '';") ||
        !ensure_column(s, "moves", "time_left_ms", "ALTER TABLE moves ADD COLUMN time_left_ms INTEGER NOT NULL DEFAULT 0;") ||
        !ensure_column(s, "moves", "eval_cp", "ALTER TABLE moves ADD COLUMN eval_cp INTEGER NOT NULL DEFAULT 0;")) {
        storage_close(s);
        return 0;
    }

    /* Buoc 3: Danh dau cac van dang do o lan chay truoc la 'aborted' de tranh treo du lieu. */
    if (!exec_sql(s, "UPDATE games SET result='aborted', reason='server_restart', "
                     "ended_at=CURRENT_TIMESTAMP WHERE result='*';")) {
        storage_close(s);
        return 0;
    }
    return 1;
}

void storage_close(Storage *s) {
    if (s->db) sqlite3_close(s->db);
    s->db = NULL;
}

int storage_create_user(Storage *s, const char *username, const char *password_hash, int initial_elo) {
    if (!s || !s->db || !username || !*username || !password_hash || !*password_hash) return 0;
    int elo = initial_elo > 0 ? initial_elo : 1200;

    sqlite3_stmt *q = NULL;
    int id = 0;
    const char *sql = "INSERT INTO users(username, password_hash, elo) VALUES(?, ?, ?)";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, username, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 2, password_hash, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 3, elo);
        if (sqlite3_step(q) == SQLITE_DONE) {
            id = (int)sqlite3_last_insert_rowid(s->db);
        }
    }
    sqlite3_finalize(q);
    return id;
}

int storage_find_user(Storage *s, const char *username, StorageUser *out) {
    if (!s || !s->db || !username || !out) return 0;
    memset(out, 0, sizeof(*out));

    sqlite3_stmt *q = NULL;
    int found = 0;
    const char *sql =
        "SELECT id, username, password_hash, elo, wins, losses, draws "
        "FROM users WHERE username = ?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, username, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(q) == SQLITE_ROW) {
            out->id = sqlite3_column_int(q, 0);
            copy_col_text(q, 1, out->username, sizeof(out->username));
            copy_col_text(q, 2, out->password_hash, sizeof(out->password_hash));
            out->elo = sqlite3_column_int(q, 3);
            out->wins = sqlite3_column_int(q, 4);
            out->losses = sqlite3_column_int(q, 5);
            out->draws = sqlite3_column_int(q, 6);
            found = 1;
        }
    }
    sqlite3_finalize(q);
    return found;
}

int storage_start_ex(Storage *s, int white_id, int black_id,
                     const char *white, const char *black,
                     const char *mode, const char *time_control,
                     int white_elo, int black_elo, const char *fen) {
    if (!s || !s->db || !white || !black || !fen) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *sql =
        "INSERT INTO games(white, black, white_id, black_id, mode, time_control, "
        "white_elo_before, white_elo_after, black_elo_before, black_elo_after, "
        "initial_fen, current_fen) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, white, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 2, black, -1, SQLITE_TRANSIENT);
        if (white_id > 0) sqlite3_bind_int(q, 3, white_id);
        else sqlite3_bind_null(q, 3);
        if (black_id > 0) sqlite3_bind_int(q, 4, black_id);
        else sqlite3_bind_null(q, 4);
        sqlite3_bind_text(q, 5, mode ? mode : "pvp", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 6, time_control ? time_control : "untimed", -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 7, white_elo > 0 ? white_elo : 1200);
        sqlite3_bind_int(q, 8, white_elo > 0 ? white_elo : 1200);
        sqlite3_bind_int(q, 9, black_elo > 0 ? black_elo : 1200);
        sqlite3_bind_int(q, 10, black_elo > 0 ? black_elo : 1200);
        sqlite3_bind_text(q, 11, fen, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 12, fen, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(q) == SQLITE_DONE) {
            ok = (int)sqlite3_last_insert_rowid(s->db);
        }
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_start(Storage *s, const char *w, const char *b, const char *fen) {
    return storage_start_ex(s, 0, 0, w, b, "pvp", "untimed", 1200, 1200, fen);
}

int storage_finish(Storage *s, int game, const char *result, const char *reason) {
    if (!s || !s->db || !result || !reason) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *sql =
        "UPDATE games SET result=?, reason=?, ended_at=CURRENT_TIMESTAMP "
        "WHERE id=? AND result='*'";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, result, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 2, reason, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 3, game);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_move_ex(Storage *s, int game, int ply, const char *uci, const char *san,
                    const char *fen, int time_left_ms, int eval_cp,
                    const char *result, const char *reason) {
    if (!s || !s->db || !uci || !fen) return 0;

    /* Boc trong transaction de dam bao moves va games luon dong bo hoan toan. */
    if (!exec_sql(s, "BEGIN IMMEDIATE")) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *ins_sql =
        "INSERT INTO moves(game_id, ply, uci, san, fen, time_left_ms, eval_cp) "
        "VALUES(?, ?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(s->db, ins_sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, game);
        sqlite3_bind_int(q, 2, ply);
        sqlite3_bind_text(q, 3, uci, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 4, san ? san : "", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(q, 5, fen, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 6, time_left_ms);
        sqlite3_bind_int(q, 7, eval_cp);
        ok = (sqlite3_step(q) == SQLITE_DONE);
    }
    sqlite3_finalize(q);
    q = NULL;

    if (ok && sqlite3_prepare_v2(s->db, "UPDATE games SET current_fen=? WHERE id=? AND result='*'",
                                 -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, fen, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 2, game);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    } else {
        ok = 0;
    }
    sqlite3_finalize(q);

    if (ok && result) {
        ok = storage_finish(s, game, result, reason);
    }
    if (ok && exec_sql(s, "COMMIT")) return 1;

    exec_sql(s, "ROLLBACK");
    return 0;
}

int storage_move(Storage *s, int game, int ply, const char *uci, const char *fen,
                 const char *result, const char *reason) {
    return storage_move_ex(s, game, ply, uci, "", fen, 0, 0, result, reason);
}

int storage_record_elo(Storage *s, int game_id, int user_id, int new_elo,
                       int win_delta, int loss_delta, int draw_delta) {
    if (!s || !s->db || user_id <= 0) return 0;
    if (!exec_sql(s, "BEGIN IMMEDIATE")) return 0;

    sqlite3_stmt *q = NULL;
    int old_elo = 1200;
    int ok = 0;

    /* Buoc 1: Doc Elo cu cua nguoi choi trong transaction de tinh chenh lech chinh xac. */
    if (sqlite3_prepare_v2(s->db, "SELECT elo FROM users WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, user_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            old_elo = sqlite3_column_int(q, 0);
            ok = 1;
        }
    }
    sqlite3_finalize(q);
    q = NULL;

    /* Buoc 2: Cap nhat Elo va thong ke thang/thua/hoa vao bang users. */
    if (ok && sqlite3_prepare_v2(s->db,
            "UPDATE users SET elo=?, wins=wins+?, losses=losses+?, draws=draws+? WHERE id=?",
            -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, new_elo);
        sqlite3_bind_int(q, 2, win_delta);
        sqlite3_bind_int(q, 3, loss_delta);
        sqlite3_bind_int(q, 4, draw_delta);
        sqlite3_bind_int(q, 5, user_id);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    } else {
        ok = 0;
    }
    sqlite3_finalize(q);
    q = NULL;

    /* Buoc 3: Ghi dong lich su bien dong vao bang elo_history. */
    if (ok && sqlite3_prepare_v2(s->db,
            "INSERT INTO elo_history(user_id, game_id, old_elo, new_elo, delta) VALUES(?, ?, ?, ?, ?)",
            -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, user_id);
        if (game_id > 0) sqlite3_bind_int(q, 2, game_id);
        else sqlite3_bind_null(q, 2);
        sqlite3_bind_int(q, 3, old_elo);
        sqlite3_bind_int(q, 4, new_elo);
        sqlite3_bind_int(q, 5, new_elo - old_elo);
        ok = (sqlite3_step(q) == SQLITE_DONE);
    } else {
        ok = 0;
    }
    sqlite3_finalize(q);

    /* Buoc 4: Neu co game_id, cap nhat Elo sau tran tren dong games tuong ung. */
    if (ok && game_id > 0) {
        q = NULL;
        if (sqlite3_prepare_v2(s->db,
                "UPDATE games SET white_elo_after=CASE WHEN white_id=? THEN ? ELSE white_elo_after END, "
                "black_elo_after=CASE WHEN black_id=? THEN ? ELSE black_elo_after END WHERE id=?",
                -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(q, 1, user_id);
            sqlite3_bind_int(q, 2, new_elo);
            sqlite3_bind_int(q, 3, user_id);
            sqlite3_bind_int(q, 4, new_elo);
            sqlite3_bind_int(q, 5, game_id);
            ok = (sqlite3_step(q) == SQLITE_DONE);
        } else {
            ok = 0;
        }
        sqlite3_finalize(q);
    }

    if (ok && exec_sql(s, "COMMIT")) return 1;
    exec_sql(s, "ROLLBACK");
    return 0;
}

int storage_leaderboard(Storage *s, StorageUser *out, int max_count) {
    if (!s || !s->db || !out || max_count <= 0) return -1;

    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT id, username, '', elo, wins, losses, draws "
        "FROM users ORDER BY elo DESC, wins DESC, id ASC LIMIT ?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;

    sqlite3_bind_int(q, 1, max_count);
    int n = 0;
    while (n < max_count && sqlite3_step(q) == SQLITE_ROW) {
        memset(&out[n], 0, sizeof(out[n]));
        out[n].id = sqlite3_column_int(q, 0);
        copy_col_text(q, 1, out[n].username, sizeof(out[n].username));
        out[n].elo = sqlite3_column_int(q, 3);
        out[n].wins = sqlite3_column_int(q, 4);
        out[n].losses = sqlite3_column_int(q, 5);
        out[n].draws = sqlite3_column_int(q, 6);
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

/* Doc 15 cot chuan cua bang games vao cau truc StorageGame. */
static void read_game_row(sqlite3_stmt *q, StorageGame *out) {
    memset(out, 0, sizeof(*out));
    out->id = sqlite3_column_int(q, 0);
    copy_col_text(q, 1, out->white, sizeof(out->white));
    copy_col_text(q, 2, out->black, sizeof(out->black));
    copy_col_text(q, 3, out->mode, sizeof(out->mode));
    copy_col_text(q, 4, out->time_control, sizeof(out->time_control));
    copy_col_text(q, 5, out->initial_fen, sizeof(out->initial_fen));
    copy_col_text(q, 6, out->current_fen, sizeof(out->current_fen));
    copy_col_text(q, 7, out->result, sizeof(out->result));
    copy_col_text(q, 8, out->reason, sizeof(out->reason));
    out->white_elo_before = sqlite3_column_int(q, 9);
    out->white_elo_after = sqlite3_column_int(q, 10);
    out->black_elo_before = sqlite3_column_int(q, 11);
    out->black_elo_after = sqlite3_column_int(q, 12);
    copy_col_text(q, 13, out->started_at, sizeof(out->started_at));
    copy_col_text(q, 14, out->ended_at, sizeof(out->ended_at));
}

int storage_user_games_paged(Storage *s, const char *username, int offset,
                             StorageGame *out, int max_count) {
    if (!s || !s->db || !username || offset < 0 || !out || max_count <= 0) return -1;

    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT id, white, black, mode, time_control, initial_fen, current_fen, "
        "result, reason, white_elo_before, white_elo_after, black_elo_before, "
        "black_elo_after, started_at, COALESCE(ended_at, '') "
        "FROM games WHERE white=? OR black=? ORDER BY id DESC LIMIT ? OFFSET ?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;

    sqlite3_bind_text(q, 1, username, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(q, 2, username, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(q, 3, max_count);
    sqlite3_bind_int(q, 4, offset);

    int n = 0;
    while (n < max_count && sqlite3_step(q) == SQLITE_ROW) {
        read_game_row(q, &out[n]);
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

int storage_user_games(Storage *s, const char *username, StorageGame *out, int max_count) {
    return storage_user_games_paged(s, username, 0, out, max_count);
}

int storage_elo_history(Storage *s, int user_id, StorageEloPoint *out, int max_count) {
    if (!s || !s->db || user_id <= 0 || !out || max_count <= 0) return -1;

    /* Lay max_count moc moi nhat nhung tra ra theo thu tu thoi gian tang dan de ve bieu do. */
    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT game_id, old_elo, new_elo, delta, recorded_at FROM ("
        "  SELECT id, COALESCE(game_id, 0) AS game_id, old_elo, new_elo, delta, recorded_at "
        "  FROM elo_history WHERE user_id=? ORDER BY id DESC LIMIT ?"
        ") ORDER BY id ASC";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;

    sqlite3_bind_int(q, 1, user_id);
    sqlite3_bind_int(q, 2, max_count);

    int n = 0;
    while (n < max_count && sqlite3_step(q) == SQLITE_ROW) {
        memset(&out[n], 0, sizeof(out[n]));
        out[n].game_id = sqlite3_column_int(q, 0);
        out[n].old_elo = sqlite3_column_int(q, 1);
        out[n].new_elo = sqlite3_column_int(q, 2);
        out[n].delta = sqlite3_column_int(q, 3);
        copy_col_text(q, 4, out[n].recorded_at, sizeof(out[n].recorded_at));
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

int storage_touch_login(Storage *s, int user_id) {
    if (!s || !s->db || user_id <= 0) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(s->db,
            "UPDATE users SET last_login_at=CURRENT_TIMESTAMP WHERE id=?",
            -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, user_id);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_game_moves(Storage *s, int game_id, StorageMove *out, int max_count) {
    if (!s || !s->db || game_id <= 0 || !out || max_count <= 0) return -1;

    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT ply, uci, san, fen, time_left_ms, eval_cp "
        "FROM moves WHERE game_id=? ORDER BY ply ASC LIMIT ?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;

    sqlite3_bind_int(q, 1, game_id);
    sqlite3_bind_int(q, 2, max_count);

    int n = 0;
    while (n < max_count && sqlite3_step(q) == SQLITE_ROW) {
        memset(&out[n], 0, sizeof(out[n]));
        out[n].ply = sqlite3_column_int(q, 0);
        copy_col_text(q, 1, out[n].uci, sizeof(out[n].uci));
        copy_col_text(q, 2, out[n].san, sizeof(out[n].san));
        copy_col_text(q, 3, out[n].fen, sizeof(out[n].fen));
        out[n].time_left_ms = sqlite3_column_int(q, 4);
        out[n].eval_cp = sqlite3_column_int(q, 5);
        n++;
    }
    sqlite3_finalize(q);
    return n;
}

int storage_get_game(Storage *s, int game_id, StorageGame *out) {
    if (!s || !s->db || game_id <= 0 || !out) return 0;

    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT id, white, black, mode, time_control, initial_fen, current_fen, "
        "result, reason, white_elo_before, white_elo_after, black_elo_before, "
        "black_elo_after, started_at, COALESCE(ended_at, '') "
        "FROM games WHERE id=?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return 0;

    sqlite3_bind_int(q, 1, game_id);
    int found = 0;
    if (sqlite3_step(q) == SQLITE_ROW) {
        read_game_row(q, out);
        found = 1;
    }
    sqlite3_finalize(q);
    return found;
}

int storage_set_pgn(Storage *s, int game_id, const char *pgn) {
    if (!s || !s->db || game_id <= 0 || !pgn) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(s->db, "UPDATE games SET pgn=? WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, pgn, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 2, game_id);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_game_set_tournament(Storage *s, int game_id, int tournament_id) {
    if (!s || !s->db || game_id <= 0 || tournament_id <= 0) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(s->db, "UPDATE games SET tournament_id=? WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, tournament_id);
        sqlite3_bind_int(q, 2, game_id);
        ok = (sqlite3_step(q) == SQLITE_DONE);
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_tournament_create(Storage *s, const char *name, int max_players, const char *time_control) {
    if (!s || !s->db || !name || !*name) return 0;

    sqlite3_stmt *q = NULL;
    int tid = 0;
    const char *sql =
        "INSERT INTO tournaments(name, max_players, time_control, status) VALUES(?, ?, ?, 'waiting')";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 2, max_players);
        sqlite3_bind_text(q, 3, time_control ? time_control : "untimed", -1, SQLITE_TRANSIENT);
        if (sqlite3_step(q) == SQLITE_DONE) {
            tid = (int)sqlite3_last_insert_rowid(s->db);
        }
    }
    sqlite3_finalize(q);
    return tid;
}

int storage_tournament_save_match(Storage *s, int tournament_id, int round_num, int slot_num,
                                  int white_id, int black_id, int game_id, int winner_id,
                                  const char *status) {
    if (!s || !s->db || tournament_id <= 0 || round_num <= 0 || !status) return 0;

    sqlite3_stmt *q = NULL;
    int updated = 0;
    const char *upd =
        "UPDATE tournament_matches SET white_id=?, black_id=?, game_id=?, winner_id=?, status=? "
        "WHERE tournament_id=? AND round_num=? AND slot_num=?";
    if (sqlite3_prepare_v2(s->db, upd, -1, &q, NULL) == SQLITE_OK) {
        if (white_id > 0) sqlite3_bind_int(q, 1, white_id); else sqlite3_bind_null(q, 1);
        if (black_id > 0) sqlite3_bind_int(q, 2, black_id); else sqlite3_bind_null(q, 2);
        if (game_id > 0) sqlite3_bind_int(q, 3, game_id); else sqlite3_bind_null(q, 3);
        if (winner_id > 0) sqlite3_bind_int(q, 4, winner_id); else sqlite3_bind_null(q, 4);
        sqlite3_bind_text(q, 5, status, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 6, tournament_id);
        sqlite3_bind_int(q, 7, round_num);
        sqlite3_bind_int(q, 8, slot_num);
        if (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) > 0) updated = 1;
    }
    sqlite3_finalize(q);
    if (updated) return 1;

    q = NULL;
    int ok = 0;
    const char *ins =
        "INSERT INTO tournament_matches(tournament_id, round_num, slot_num, white_id, black_id, game_id, winner_id, status) "
        "VALUES(?, ?, ?, ?, ?, ?, ?, ?)";
    if (sqlite3_prepare_v2(s->db, ins, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, tournament_id);
        sqlite3_bind_int(q, 2, round_num);
        sqlite3_bind_int(q, 3, slot_num);
        if (white_id > 0) sqlite3_bind_int(q, 4, white_id); else sqlite3_bind_null(q, 4);
        if (black_id > 0) sqlite3_bind_int(q, 5, black_id); else sqlite3_bind_null(q, 5);
        if (game_id > 0) sqlite3_bind_int(q, 6, game_id); else sqlite3_bind_null(q, 6);
        if (winner_id > 0) sqlite3_bind_int(q, 7, winner_id); else sqlite3_bind_null(q, 7);
        sqlite3_bind_text(q, 8, status, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(q) == SQLITE_DONE);
    }
    sqlite3_finalize(q);
    return ok;
}

int storage_tournament_finish(Storage *s, int tournament_id, int winner_id, const char *status) {
    if (!s || !s->db || tournament_id <= 0 || !status) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *sql =
        "UPDATE tournaments SET status=?, winner_id=?, ended_at=CURRENT_TIMESTAMP WHERE id=?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, status, -1, SQLITE_TRANSIENT);
        if (winner_id > 0) sqlite3_bind_int(q, 2, winner_id); else sqlite3_bind_null(q, 2);
        sqlite3_bind_int(q, 3, tournament_id);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    return ok;
}
