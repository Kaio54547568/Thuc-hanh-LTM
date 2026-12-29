/*
 * storage.c - Cài đặt tầng lưu trữ SQLite cho Chess Network Lab
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: khởi tạo và nâng cấp lược đồ 6 bảng SQLite, đảm bảo toàn vẹn
 *                  dữ liệu đa bảng bằng transaction (BEGIN IMMEDIATE / COMMIT / ROLLBACK)
 *                  và chống SQL injection bằng prepared statement.
 * Luồng xử lý chính:
 *   - storage_open(): mở DB, bật foreign_keys, tạo 6 bảng, chạy migration và dọn ván treo.
 *   - Nhóm ghi nghiệp vụ (users, games, moves, elo_history): luôn bind tham số an toàn.
 *   - Nhóm truy vấn (leaderboard, history, replay) và giải đấu (tournaments, matches).
 */

#include "storage.h"
#include "rating.h"
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

/* Chiếm khóa độc quyền trên file <path>.lock trước khi mở DB để chặn instance thứ 2. */
static int storage_acquire_lock(Storage *s, const char *path) {
    s->lock_fd = -1;
    s->lock_handle = NULL;
    if (!path || !*path || strcmp(path, ":memory:") == 0 ||
        strncmp(path, "file::memory:", 13) == 0) {
        return 1;
    }

    char lock_path[512];
    int written = snprintf(lock_path, sizeof(lock_path), "%s.lock", path);
    if (written <= 0 || (size_t)written >= sizeof(lock_path)) return 0;

#ifdef _WIN32
    HANDLE h = CreateFileA(lock_path, GENERIC_READ | GENERIC_WRITE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    OVERLAPPED ov;
    memset(&ov, 0, sizeof(ov));
    if (!LockFileEx(h, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY,
                    0, 1, 0, &ov)) {
        CloseHandle(h);
        fprintf(stderr, "SQLite: database '%s' is already locked by another server instance\n", path);
        return 0;
    }
    s->lock_handle = h;
    return 1;
#else
    int fd = open(lock_path, O_CREAT | O_RDWR, 0644);
    if (fd < 0) return 0;
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type = F_WRLCK;
    fl.l_whence = SEEK_SET;
    fl.l_start = 0;
    fl.l_len = 0;
    if (fcntl(fd, F_SETLK, &fl) < 0) {
        close(fd);
        fprintf(stderr, "SQLite: database '%s' is already locked by another server instance\n", path);
        return 0;
    }
    s->lock_fd = fd;
    return 1;
#endif
}

/**
 * @brief Giải phóng tệp khóa độc quyền `*.db.lock` khi đóng kết nối cơ sở dữ liệu.
 *
 * @param s Con trỏ tới đối tượng `Storage` đang nắm giữ khóa tệp.
 */
static void storage_release_lock(Storage *s) {
#ifdef _WIN32
    if (s->lock_handle) {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        UnlockFileEx((HANDLE)s->lock_handle, 0, 1, 0, &ov);
        CloseHandle((HANDLE)s->lock_handle);
        s->lock_handle = NULL;
    }
#else
    if (s->lock_fd >= 0) {
        close(s->lock_fd);
        s->lock_fd = -1;
    }
#endif
}

/**
 * @brief Thực thi một câu lệnh SQL không trả về tập kết quả (DDL/DML nội bộ cố định).
 * @param s Con trỏ Storage đang mở.
 * @param sql Chuỗi SQL hằng nội bộ (không ghép dữ liệu người dùng để tránh SQL injection).
 * @return 1 nếu SQLITE_OK, 0 nếu lỗi và đã in thông báo ra stderr.
 */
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

/**
 * @brief Sao chép an toàn giá trị cột TEXT từ câu lệnh đã step sang buffer cố định.
 * @param q Câu lệnh sqlite3_stmt đang trỏ tới dòng kết quả hợp lệ.
 * @param col Chỉ số cột cần đọc (bắt đầu từ 0).
 * @param dst Buffer đích nhận chuỗi kết thúc bằng '\0'.
 * @param cap Dung lượng tối đa của buffer dst (byte).
 */
static void copy_col_text(sqlite3_stmt *q, int col, char *dst, size_t cap) {
    const unsigned char *txt = sqlite3_column_text(q, col);
    if (!txt || cap == 0) {
        if (cap > 0) dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", (const char *)txt);
}

/**
 * @brief Kiểm tra và bổ sung cột còn thiếu cho DB cũ (migration nhẹ khi nâng cấp schema).
 * @param s Con trỏ Storage đang mở.
 * @param table Tên bảng cần kiểm tra bằng PRAGMA table_info.
 * @param column Tên cột cần đảm bảo tồn tại.
 * @param alter_sql Câu lệnh ALTER TABLE ADD COLUMN dùng khi cột chưa tồn tại.
 * @return 1 nếu cột đã tồn tại hoặc thêm thành công, 0 nếu lỗi DB.
 */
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

/**
 * @brief Mở file SQLite, khởi tạo/nâng cấp lược đồ 6 bảng và dọn các ván bị treo.
 * @param s Con trỏ đối tượng Storage cần khởi tạo.
 * @param path Đường dẫn file DB (hoặc ":memory:" cho unit test).
 * @return 1 nếu thành công, 0 nếu thất bại (đã đóng handle nếu lỗi giữa chừng).
 */
int storage_open(Storage *s, const char *path) {
    s->db = NULL;
    s->lock_fd = -1;
    s->lock_handle = NULL;

    /* Bước 0: Chiếm quyền sở hữu độc quyền theo instance TRƯỚC khi mở DB/recovery. */
    if (!storage_acquire_lock(s, path)) {
        return 0;
    }

    /* Bước 1: Mở kết nối SQLite và đặt busy_timeout 1000ms để tránh lỗi khóa tạm thời. */
    if (sqlite3_open(path, &s->db) != SQLITE_OK) {
        storage_close(s);
        return 0;
    }
    sqlite3_busy_timeout(s->db, 1000);

    /* Bước 2: Bật kiểm tra khóa ngoại và tạo đủ 6 bảng cốt lõi của hệ thống nếu chưa có. */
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

    /* Bước 3: Chạy migration tương thích ngược cho file DB cũ (bổ sung cột mới nếu còn thiếu). */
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

    /* Bước 4: Đánh dấu các ván đang chơi dở từ lần chạy trước là 'aborted' để không treo trạng thái. */
    if (!exec_sql(s, "UPDATE games SET result='aborted', reason='server_restart', "
                     "ended_at=CURRENT_TIMESTAMP WHERE result='*';")) {
        storage_close(s);
        return 0;
    }
    return 1;
}

/**
 * @brief Đóng kết nối SQLite an toàn và đặt lại con trỏ db về NULL.
 * @param s Con trỏ đối tượng Storage cần đóng.
 */
void storage_close(Storage *s) {
    if (s->db) sqlite3_close(s->db);
    s->db = NULL;
    storage_release_lock(s);
}

/**
 * @brief Tạo tài khoản người chơi mới bằng prepared statement để chống SQL injection.
 * @param s Con trỏ Storage.
 * @param username Tên đăng nhập duy nhất.
 * @param password_hash Chuỗi băm mật khẩu.
 * @param initial_elo Điểm Elo khởi tạo (nếu <= 0 sẽ dùng mặc định 1200).
 * @return user_id (> 0) nếu thành công, 0 nếu trùng tên hoặc lỗi DB.
 */
int storage_create_user(Storage *s, const char *username, const char *password_hash, int initial_elo) {
    if (!s || !s->db || !username || !*username || !password_hash || !*password_hash) return 0;
    int elo = initial_elo > 0 ? initial_elo : 1200;

    sqlite3_stmt *q = NULL;
    int id = 0;
    const char *sql = "INSERT INTO users(username, password_hash, elo) VALUES(?, ?, ?)";
    /* Dùng sqlite3_prepare_v2 + SQLITE_TRANSIENT để tách dữ liệu khỏi cú pháp SQL và an toàn bộ nhớ chuỗi. */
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

/**
 * @brief Tìm thông tin tài khoản người chơi theo username bằng prepared statement.
 * @param s Con trỏ Storage.
 * @param username Tên đăng nhập cần tìm.
 * @param out Cấu trúc StorageUser nhận kết quả.
 * @return 1 nếu tìm thấy, 0 nếu không tồn tại hoặc lỗi DB.
 */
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

/**
 * @brief Khởi tạo bản ghi ván đấu mới kèm user_id, chế độ, đồng hồ và Elo đầu trận.
 * @param s Con trỏ Storage.
 * @param white_id ID người cầm Trắng trong bảng users (<= 0 sẽ bind NULL cho guest/AI).
 * @param black_id ID người cầm Đen trong bảng users (<= 0 sẽ bind NULL cho guest/AI).
 * @param white Tên hiển thị bên Trắng.
 * @param black Tên hiển thị bên Đen.
 * @param mode Chế độ chơi (pvp, vs_ai, custom, tournament).
 * @param time_control Cấu hình đồng hồ (vd "untimed", "3+2").
 * @param white_elo Elo bên Trắng trước ván (<= 0 sẽ dùng 1200).
 * @param black_elo Elo bên Đen trước ván (<= 0 sẽ dùng 1200).
 * @param fen Chuỗi FEN ban đầu của ván cờ.
 * @return game_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
int storage_start_ex(Storage *s, int white_id, int black_id,
                     const char *white, const char *black,
                     const char *mode, const char *time_control,
                     int white_elo, int black_elo, const char *fen) {
    /* Bước 1: Kiểm tra con trỏ bắt buộc trước khi mở statement. */
    if (!s || !s->db || !white || !black || !fen) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *sql =
        "INSERT INTO games(white, black, white_id, black_id, mode, time_control, "
        "white_elo_before, white_elo_after, black_elo_before, black_elo_after, "
        "initial_fen, current_fen) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)";
    /* Bước 2: Dùng prepared statement bind toàn bộ tham số (giá trị <= 0 đổi thành NULL để không vi phạm khóa ngoại users). */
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
        /* Bước 3: Thực thi INSERT và lấy game_id tự tăng vừa sinh. */
        if (sqlite3_step(q) == SQLITE_DONE) {
            ok = (int)sqlite3_last_insert_rowid(s->db);
        }
    }
    sqlite3_finalize(q);
    return ok;
}

/**
 * @brief Khởi tạo ván đấu cơ bản (wrapper gọi storage_start_ex để tương thích v0.1).
 * @param s Con trỏ Storage.
 * @param w Tên người cầm quân Trắng.
 * @param b Tên người cầm quân Đen.
 * @param fen Chuỗi FEN ban đầu.
 * @return game_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
int storage_start(Storage *s, const char *w, const char *b, const char *fen) {
    return storage_start_ex(s, 0, 0, w, b, "pvp", "untimed", 1200, 1200, fen);
}

/**
 * @brief Cập nhật kết quả kết thúc cho ván đấu đang ở trạng thái '*' (chống ghi đè hai lần).
 * @param s Con trỏ Storage.
 * @param game ID ván đấu cần kết thúc.
 * @param result Kết quả ván ('1-0', '0-1', '1/2-1/2', 'aborted').
 * @param reason Lý do kết thúc.
 * @return 1 nếu cập nhật đúng 1 dòng, 0 nếu ván đã kết thúc hoặc lỗi DB.
 */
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

/* Thực hiện chốt kết quả + cập nhật Elo/W-L-D/elo_history cho cả hai bên BÊN TRONG transaction đang mở. */
static int settle_in_tx(Storage *s, int game, const char *result, const char *reason,
                        StorageSettlement *settle) {
    /* Bước 1: Chốt dòng games (chỉ thành công nếu result vẫn là '*' -> chống cộng trùng). */
    if (!storage_finish(s, game, result, reason)) return 0;
    if (!settle || !settle->ranked || settle->white_id <= 0 || settle->black_id <= 0) return 1;

    double w_score = -1.0;
    int ww = 0, wl = 0, wd = 0, bw = 0, bl = 0, bd = 0;
    if (strcmp(result, "1-0") == 0) {
        w_score = 1.0; ww = 1; bl = 1;
    } else if (strcmp(result, "0-1") == 0) {
        w_score = 0.0; wl = 1; bw = 1;
    } else if (strcmp(result, "1/2-1/2") == 0) {
        w_score = 0.5; wd = 1; bd = 1;
    } else {
        return 1;
    }

    int uids[2] = {settle->white_id, settle->black_id};
    int old_elos[2] = {ELO_DEFAULT, ELO_DEFAULT};
    for (int side = 0; side < 2; side++) {
        sqlite3_stmt *q = NULL;
        int found = 0;
        if (sqlite3_prepare_v2(s->db, "SELECT elo FROM users WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(q, 1, uids[side]);
            if (sqlite3_step(q) == SQLITE_ROW) {
                old_elos[side] = sqlite3_column_int(q, 0);
                found = 1;
            }
        }
        sqlite3_finalize(q);
        if (!found) return 0;
    }

    int new_w = old_elos[0], new_b = old_elos[1];
    rating_calc_elo_dynamic(old_elos[0], old_elos[1], w_score, &new_w, &new_b);
    int new_elos[2] = {new_w, new_b};
    int dw[2] = {ww, bw}, dl[2] = {wl, bl}, dd[2] = {wd, bd};

    for (int side = 0; side < 2; side++) {
        sqlite3_stmt *q = NULL;
        int ok = 0;
        if (sqlite3_prepare_v2(s->db,
                "UPDATE users SET elo=?, wins=wins+?, losses=losses+?, draws=draws+? WHERE id=?",
                -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(q, 1, new_elos[side]);
            sqlite3_bind_int(q, 2, dw[side]);
            sqlite3_bind_int(q, 3, dl[side]);
            sqlite3_bind_int(q, 4, dd[side]);
            sqlite3_bind_int(q, 5, uids[side]);
            ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
        }
        sqlite3_finalize(q);
        if (!ok) return 0;

        q = NULL;
        ok = 0;
        if (sqlite3_prepare_v2(s->db,
                "INSERT INTO elo_history(user_id, game_id, old_elo, new_elo, delta) VALUES(?, ?, ?, ?, ?)",
                -1, &q, NULL) == SQLITE_OK) {
            sqlite3_bind_int(q, 1, uids[side]);
            sqlite3_bind_int(q, 2, game);
            sqlite3_bind_int(q, 3, old_elos[side]);
            sqlite3_bind_int(q, 4, new_elos[side]);
            sqlite3_bind_int(q, 5, new_elos[side] - old_elos[side]);
            ok = (sqlite3_step(q) == SQLITE_DONE);
        }
        sqlite3_finalize(q);
        if (!ok) return 0;
    }

    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(s->db,
            "UPDATE games SET white_elo_before=?, white_elo_after=?, "
            "black_elo_before=?, black_elo_after=? WHERE id=?",
            -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, old_elos[0]);
        sqlite3_bind_int(q, 2, new_elos[0]);
        sqlite3_bind_int(q, 3, old_elos[1]);
        sqlite3_bind_int(q, 4, new_elos[1]);
        sqlite3_bind_int(q, 5, game);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    if (!ok) return 0;

    settle->white_elo_before = old_elos[0];
    settle->white_elo_after = new_elos[0];
    settle->black_elo_before = old_elos[1];
    settle->black_elo_after = new_elos[1];
    settle->white_w = ww; settle->white_l = wl; settle->white_d = wd;
    settle->black_w = bw; settle->black_l = bl; settle->black_d = bd;
    return 1;
}

/**
 * @brief Quyết toán kết quả ván cờ và cập nhật Elo nguyên tử trong một giao dịch SQLite.
 *
 * @param s Con trỏ `Storage`.
 * @param game Mã ván đấu (`games.id`).
 * @param result Chuỗi kết quả ("1-0", "0-1", "1/2-1/2", "aborted").
 * @param reason Lý do kết thúc ván cờ.
 * @param settle Struct chứa thông tin xếp hạng và nhận lại Elo trước/sau (có thể NULL).
 * @return 1 nếu `COMMIT` thành công, 0 nếu lỗi và đã `ROLLBACK`.
 */
int storage_settle_game(Storage *s, int game, const char *result, const char *reason,
                        StorageSettlement *settle) {
    if (!s || !s->db || game <= 0 || !result || !reason) return 0;
    if (!exec_sql(s, "BEGIN IMMEDIATE")) return 0;
    if (settle_in_tx(s, game, result, reason, settle) && exec_sql(s, "COMMIT")) {
        return 1;
    }
    exec_sql(s, "ROLLBACK");
    return 0;
}

/**
 * @brief Lưu nước đi mở rộng và tùy chọn chốt kết quả + Elo cả hai bên trong 1 transaction nguyên tử.
 */
int storage_move_and_settle(Storage *s, int game, int ply, const char *uci, const char *san,
                            const char *fen, int time_left_ms, int eval_cp,
                            const char *result, const char *reason,
                            StorageSettlement *settle) {
    if (!s || !s->db || !uci || !fen) return 0;

    /* Bước 1: Mở transaction BEGIN IMMEDIATE để khóa ghi và đảm bảo moves, games, users luôn đồng bộ nguyên tử. */
    if (!exec_sql(s, "BEGIN IMMEDIATE")) return 0;

    /* Bước 2: Chèn bản ghi nước đi mới vào bảng moves bằng prepared statement. */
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

    /* Bước 3: Cập nhật current_fen trên bảng games (chỉ khi ván vẫn đang chơi, result = '*'). */
    if (ok && sqlite3_prepare_v2(s->db, "UPDATE games SET current_fen=? WHERE id=? AND result='*'",
                                 -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, fen, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 2, game);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    } else {
        ok = 0;
    }
    sqlite3_finalize(q);

    /* Bước 4: Nếu nước đi làm ván kết thúc thì cập nhật result/reason ngay trong cùng transaction. */
    if (ok && result) {
        ok = settle_in_tx(s, game, result, reason, settle);
    }
    /* Bước 5: Chỉ COMMIT khi mọi bước đều thành công; nếu không thì ROLLBACK để không lệch dữ liệu. */
    if (ok && exec_sql(s, "COMMIT")) return 1;

    exec_sql(s, "ROLLBACK");
    return 0;
}

/**
 * @brief Hàm bọc lưu nước đi mở rộng kèm tùy chọn chốt kết quả mà không trả về struct settlement.
 *
 * @param s Con trỏ `Storage`.
 * @param game Mã ván đấu.
 * @param ply Thứ tự nửa nước.
 * @param uci Ký hiệu nước đi UCI.
 * @param san Ký hiệu nước đi SAN.
 * @param fen Chuỗi FEN sau nước đi.
 * @param time_left_ms Thời gian còn lại của người vừa đi (ms).
 * @param eval_cp Điểm đánh giá thế cờ (centipawn).
 * @param result Kết quả kết thúc ván (NULL nếu chưa kết thúc).
 * @param reason Lý do kết thúc ván (NULL nếu chưa kết thúc).
 * @return 1 nếu thành công, 0 nếu lỗi và đã rollback.
 */
int storage_move_ex(Storage *s, int game, int ply, const char *uci, const char *san,
                    const char *fen, int time_left_ms, int eval_cp,
                    const char *result, const char *reason) {
    return storage_move_and_settle(s, game, ply, uci, san, fen,
                                   time_left_ms, eval_cp, result, reason, NULL);
}

/**
 * @brief Lưu nước đi cơ bản (wrapper gọi storage_move_ex với SAN rỗng và đồng hồ/eval bằng 0).
 * @param s Con trỏ Storage.
 * @param game ID ván đấu.
 * @param ply Thứ tự nửa nước.
 * @param uci Ký hiệu UCI.
 * @param fen Trạng thái FEN sau nước đi.
 * @param result Kết quả kết thúc ván (NULL nếu chưa kết thúc).
 * @param reason Lý do kết thúc ván (NULL nếu chưa kết thúc).
 * @return 1 nếu commit thành công, 0 nếu lỗi và đã rollback.
 */
int storage_move(Storage *s, int game, int ply, const char *uci, const char *fen,
                 const char *result, const char *reason) {
    return storage_move_ex(s, game, ply, uci, "", fen, 0, 0, result, reason);
}

/**
 * @brief Cập nhật điểm Elo, chỉ số thắng/thua/hòa và lịch sử Elo trong 1 transaction nguyên tử.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu liên quan (<= 0 nếu không gắn ván cụ thể).
 * @param user_id ID người chơi trong bảng users.
 * @param new_elo Điểm Elo mới sau trận.
 * @param win_delta Số trận thắng cộng thêm (0 hoặc 1).
 * @param loss_delta Số trận thua cộng thêm (0 hoặc 1).
 * @param draw_delta Số trận hòa cộng thêm (0 hoặc 1).
 * @return 1 nếu commit thành công, 0 nếu lỗi và đã rollback.
 */
int storage_record_elo(Storage *s, int game_id, int user_id, int new_elo,
                       int win_delta, int loss_delta, int draw_delta) {
    if (!s || !s->db || user_id <= 0) return 0;
    /* Mở transaction BEGIN IMMEDIATE để users, elo_history và games luôn nhất quán tuyệt đối. */
    if (!exec_sql(s, "BEGIN IMMEDIATE")) return 0;

    sqlite3_stmt *q = NULL;
    int old_elo = 1200;
    int ok = 0;

    /* Bước 1: Đọc Elo cũ của người chơi ngay trong transaction để tính delta chính xác (tránh race). */
    if (sqlite3_prepare_v2(s->db, "SELECT elo FROM users WHERE id=?", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, user_id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            old_elo = sqlite3_column_int(q, 0);
            ok = 1;
        }
    }
    sqlite3_finalize(q);
    q = NULL;

    /* Bước 2: Cập nhật Elo mới và cộng dồn thống kê thắng/thua/hòa vào bảng users. */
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

    /* Bước 3: Ghi dòng biến động vào bảng elo_history (game_id <= 0 bind NULL). */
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

    /* Bước 4: Nếu có game_id, đồng bộ Elo sau trận vào đúng cột trắng/đen trong bảng games. */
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

    /* Bước 5: COMMIT toàn bộ thay đổi nếu thành công, ngược lại ROLLBACK về trạng thái cũ. */
    if (ok && exec_sql(s, "COMMIT")) return 1;
    exec_sql(s, "ROLLBACK");
    return 0;
}

/**
 * @brief Lấy bảng xếp hạng người chơi sắp xếp theo Elo giảm dần, số trận thắng giảm dần.
 * @param s Con trỏ Storage.
 * @param out Mảng StorageUser nhận kết quả.
 * @param max_count Số người chơi tối đa cần lấy.
 * @return Số bản ghi thực tế đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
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

/**
 * @brief Đọc 15 cột chuẩn của bảng games từ câu lệnh SQL hiện hành vào StorageGame.
 * @param q Câu lệnh sqlite3_stmt đang trỏ tới dòng kết quả hợp lệ của bảng games.
 * @param out Cấu trúc StorageGame nhận dữ liệu đã sao chép.
 */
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

/**
 * @brief Lấy lịch sử các ván đấu gần nhất của một tài khoản theo user_id (có phân trang).
 */
int storage_user_games_by_id_paged(Storage *s, int user_id, int offset,
                                   StorageGame *out, int max_count) {
    if (!s || !s->db || user_id <= 0 || offset < 0 || !out || max_count <= 0) return -1;

    sqlite3_stmt *q = NULL;
    const char *sql =
        "SELECT id, white, black, mode, time_control, initial_fen, current_fen, "
        "result, reason, white_elo_before, white_elo_after, black_elo_before, "
        "black_elo_after, started_at, COALESCE(ended_at, '') "
        "FROM games WHERE white_id=? OR black_id=? ORDER BY id DESC LIMIT ? OFFSET ?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) != SQLITE_OK) return -1;

    sqlite3_bind_int(q, 1, user_id);
    sqlite3_bind_int(q, 2, user_id);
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

/**
 * @brief Lấy lịch sử các ván đấu gần nhất của một người chơi (có phân trang LIMIT/OFFSET).
 * @param s Con trỏ Storage.
 * @param username Tên người chơi (khớp bên Trắng hoặc Đen).
 * @param offset Vị trí bản ghi bắt đầu (>= 0).
 * @param out Mảng StorageGame nhận kết quả.
 * @param max_count Số lượng ván tối đa cần lấy.
 * @return Số bản ghi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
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

/**
 * @brief Lấy lịch sử ván đấu gần nhất của người chơi từ đầu danh sách (offset = 0).
 * @param s Con trỏ Storage.
 * @param username Tên người chơi.
 * @param out Mảng StorageGame nhận kết quả.
 * @param max_count Số lượng ván tối đa cần lấy.
 * @return Số bản ghi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_user_games(Storage *s, const char *username, StorageGame *out, int max_count) {
    return storage_user_games_paged(s, username, 0, out, max_count);
}

/**
 * @brief Lấy lịch sử biến động Elo của người chơi theo thứ tự thời gian tăng dần.
 * @param s Con trỏ Storage.
 * @param user_id ID người chơi trong bảng users.
 * @param out Mảng StorageEloPoint nhận kết quả.
 * @param max_count Số mốc tối đa cần lấy.
 * @return Số bản ghi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_elo_history(Storage *s, int user_id, StorageEloPoint *out, int max_count) {
    if (!s || !s->db || user_id <= 0 || !out || max_count <= 0) return -1;

    /* Lấy max_count mốc mới nhất ở subquery rồi sắp lại tăng dần để vẽ biểu đồ từ trái sang phải. */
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

/**
 * @brief Cập nhật mốc thời gian đăng nhập gần nhất (last_login_at) cho người chơi.
 * @param s Con trỏ Storage.
 * @param user_id ID người chơi trong bảng users.
 * @return 1 nếu cập nhật đúng 1 dòng, 0 nếu không tìm thấy hoặc lỗi DB.
 */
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

/**
 * @brief Lấy danh sách nước đi của một ván đấu theo thứ tự ply tăng dần (phục vụ Replay).
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần phát lại.
 * @param out Mảng StorageMove nhận kết quả.
 * @param max_count Sức chứa tối đa của mảng out.
 * @return Số nước đi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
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

/**
 * @brief Lấy thông tin chi tiết một ván đấu theo game_id.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần truy vấn.
 * @param out Cấu trúc StorageGame nhận kết quả.
 * @return 1 nếu tìm thấy, 0 nếu không tồn tại hoặc lỗi DB.
 */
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

/**
 * @brief Lưu chuỗi biên bản PGN vào bản ghi ván đấu trong bảng games.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần cập nhật.
 * @param pgn Chuỗi PGN đã sinh.
 * @return 1 nếu cập nhật đúng 1 dòng, 0 nếu lỗi DB.
 */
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

/**
 * @brief Gắn tournament_id cho một ván đấu thuộc giải Knockout.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần gắn.
 * @param tournament_id ID giải đấu trong bảng tournaments.
 * @return 1 nếu thực thi thành công, 0 nếu lỗi DB.
 */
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

/**
 * @brief Tạo một giải đấu mới trong bảng tournaments với trạng thái 'waiting'.
 * @param s Con trỏ Storage.
 * @param name Tên giải đấu.
 * @param max_players Số suất tối đa (4 hoặc 8).
 * @param time_control Cấu hình đồng hồ của giải.
 * @return tournament_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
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

/**
 * @brief Lưu hoặc cập nhật (upsert) kết quả một cặp đấu trong bảng tournament_matches.
 * @param s Con trỏ Storage.
 * @param tournament_id ID giải đấu.
 * @param round_num Số thứ tự vòng đấu (1, 2, 3...).
 * @param slot_num Vị trí cặp đấu trong vòng (0..).
 * @param white_id user_id bên Trắng (<= 0 bind NULL nếu là AI/chưa xác định).
 * @param black_id user_id bên Đen (<= 0 bind NULL nếu là AI/chưa xác định).
 * @param game_id ID ván đấu gắn với cặp này (<= 0 bind NULL nếu walkover/AI vs AI).
 * @param winner_id user_id người thắng (<= 0 bind NULL nếu chưa xong hoặc AI thắng).
 * @param status Trạng thái cặp đấu ("pending", "playing", "done").
 * @return 1 nếu thành công, 0 nếu lỗi DB.
 */
int storage_tournament_save_match(Storage *s, int tournament_id, int round_num, int slot_num,
                                  int white_id, int black_id, int game_id, int winner_id,
                                  const char *status) {
    if (!s || !s->db || tournament_id <= 0 || round_num <= 0 || !status) return 0;

    /* Bước 1 (upsert): Thử UPDATE bản ghi theo khóa logic (tournament_id, round_num, slot_num) trước. */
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

    /* Bước 2 (upsert): Không có dòng để cập nhật thì INSERT bản ghi mới (tránh trùng do bảng không có UNIQUE composite). */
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

/**
 * @brief Cập nhật trạng thái hoạt động của một giải đấu (ví dụ "waiting", "running").
 *
 * @param s Con trỏ `Storage`.
 * @param tournament_id Mã giải đấu cần cập nhật.
 * @param status Chuỗi trạng thái mới.
 * @return 1 nếu cập nhật đúng 1 bản ghi, 0 nếu lỗi hoặc không tìm thấy.
 */
int storage_tournament_set_status(Storage *s, int tournament_id, const char *status) {
    if (!s || !s->db || tournament_id <= 0 || !status) return 0;

    sqlite3_stmt *q = NULL;
    int ok = 0;
    const char *sql = "UPDATE tournaments SET status=? WHERE id=?";
    if (sqlite3_prepare_v2(s->db, sql, -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_text(q, 1, status, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(q, 2, tournament_id);
        ok = (sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(s->db) == 1);
    }
    sqlite3_finalize(q);
    return ok;
}

/**
 * @brief Đánh dấu giải đấu đã kết thúc kèm nhà vô địch và mốc thời gian ended_at.
 * @param s Con trỏ Storage.
 * @param tournament_id ID giải đấu cần cập nhật.
 * @param winner_id user_id nhà vô địch (<= 0 bind NULL nếu AI vô địch).
 * @param status Trạng thái kết thúc (thường là "finished").
 * @return 1 nếu cập nhật đúng 1 dòng, 0 nếu lỗi DB.
 */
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
