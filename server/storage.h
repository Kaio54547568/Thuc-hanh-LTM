/*
 * storage.h - Lớp truy cập cơ sở dữ liệu SQLite cho Chess Network Lab
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: quản lý kết nối SQLite, khởi tạo/nâng cấp lược đồ 6 bảng
 *                  (users, tournaments, games, moves, elo_history, tournament_matches)
 *                  và cung cấp API lưu/truy vấn an toàn bằng prepared statement + transaction.
 * Luồng xử lý chính:
 *   - Mở DB, bật khóa ngoại và tự động tạo bảng/bổ sung cột còn thiếu khi nâng cấp.
 *   - Ghi nước đi, kết quả ván và biến động Elo trong transaction nguyên tử.
 *   - Hỗ trợ bảng xếp hạng, lịch sử ván đấu (có phân trang), replay và giải đấu Knockout.
 */

#ifndef CHESS_STORAGE_H
#define CHESS_STORAGE_H

#include <sqlite3.h>

/* Quản lý kết nối SQLite chính của server và khóa độc quyền theo instance. */
typedef struct {
    sqlite3 *db;      /* Handle SQLite3 mở trong suốt vòng đời server */
    int lock_fd;      /* File descriptor khóa độc quyền .lock trên POSIX (-1 nếu không dùng) */
    void *lock_handle;/* Handle khóa độc quyền .lock trên Windows (NULL nếu không dùng) */
} Storage;

/* Thông tin chốt kết quả và cập nhật Elo nguyên tử cho một ván đấu. */
typedef struct {
    int white_id;         /* users.id của Trắng (<= 0 nếu guest/AI) */
    int black_id;         /* users.id của Đen (<= 0 nếu guest/AI) */
    int ranked;           /* 1 nếu cập nhật Elo + W/L/D + elo_history trong cùng giao dịch */
    int white_elo_before; /* Elo Trắng trước khi chốt (đầu ra) */
    int white_elo_after;  /* Elo Trắng sau khi chốt (đầu ra) */
    int black_elo_before; /* Elo Đen trước khi chốt (đầu ra) */
    int black_elo_after;  /* Elo Đen sau khi chốt (đầu ra) */
    int white_w, white_l, white_d; /* Delta W/L/D đã cộng cho Trắng */
    int black_w, black_l, black_d; /* Delta W/L/D đã cộng cho Đen */
} StorageSettlement;

/* Thông tin tài khoản người chơi và thống kê Elo. */
typedef struct {
    int id;                 /* Khóa chính trong bảng users */
    char username[32];      /* Tên đăng nhập duy nhất */
    char password_hash[128];/* Chuỗi băm mật khẩu (không lưu plain text) */
    int elo;                /* Điểm Elo hiện tại (mặc định 1200) */
    int wins;               /* Tổng số ván thắng */
    int losses;             /* Tổng số ván thua */
    int draws;              /* Tổng số ván hòa */
} StorageUser;

/* Thông tin tóm tắt một ván đấu phục vụ lịch sử và thống kê. */
typedef struct {
    int id;                 /* ID ván đấu (khóa chính bảng games) */
    char white[32];         /* Tên người cầm quân Trắng */
    char black[32];         /* Tên người cầm quân Đen */
    char mode[16];          /* Chế độ: pvp, vs_ai, custom, tournament */
    char time_control[24];  /* Cấu hình đồng hồ (vd "untimed", "3+2") */
    char initial_fen[128];  /* FEN bàn cờ ban đầu */
    char current_fen[128];  /* FEN hiện tại hoặc lúc kết thúc */
    char result[16];        /* Kết quả: '*', '1-0', '0-1', '1/2-1/2', 'aborted' */
    char reason[32];        /* Lý do kết thúc: checkmate, stalemate, resign... */
    int white_elo_before;   /* Elo Trắng trước ván */
    int white_elo_after;    /* Elo Trắng sau ván */
    int black_elo_before;   /* Elo Đen trước ván */
    int black_elo_after;    /* Elo Đen sau ván */
    char started_at[32];    /* Thời điểm bắt đầu ván */
    char ended_at[32];      /* Thời điểm kết thúc ván */
} StorageGame;

/* Thông tin một nước đi lưu trong bảng moves phục vụ phát lại (replay). */
typedef struct {
    int ply;                /* Thứ tự nửa nước (1, 2, 3...) */
    char uci[8];            /* Ký hiệu UCI (vd "e2e4") */
    char san[16];           /* Ký hiệu đại số SAN (nếu có) */
    char fen[128];          /* Trạng thái FEN ngay sau nước đi này */
    int time_left_ms;       /* Thời gian còn lại của bên vừa đi (ms) */
    int eval_cp;            /* Điểm đánh giá thế cờ (centipawn) */
} StorageMove;

/* Một mốc biến động điểm Elo trong lịch sử người chơi (bảng elo_history). */
typedef struct {
    int game_id;            /* ID ván đấu liên quan (0 nếu không gắn ván) */
    int old_elo;            /* Elo trước khi cập nhật */
    int new_elo;            /* Elo sau khi cập nhật */
    int delta;              /* Mức thay đổi (+/-) */
    char recorded_at[32];   /* Thời điểm ghi nhận */
} StorageEloPoint;

/**
 * @brief Mở file SQLite, bật foreign_keys, khởi tạo/nâng cấp 6 bảng và dọn ván treo.
 * @param s Con trỏ đối tượng Storage cần khởi tạo.
 * @param path Đường dẫn file DB (hoặc ":memory:" cho unit test).
 * @return 1 nếu thành công, 0 nếu thất bại.
 */
int storage_open(Storage *s, const char *path);

/**
 * @brief Đóng kết nối SQLite an toàn và đặt lại con trỏ db về NULL.
 * @param s Con trỏ đối tượng Storage cần đóng.
 */
void storage_close(Storage *s);

/**
 * @brief Tạo tài khoản người chơi mới với mật khẩu đã băm.
 * @param s Con trỏ Storage.
 * @param username Tên đăng nhập duy nhất.
 * @param password_hash Chuỗi băm mật khẩu (đã hash bằng OpenSSL).
 * @param initial_elo Điểm Elo khởi tạo (nếu <= 0 sẽ dùng mặc định 1200).
 * @return user_id (> 0) nếu thành công, 0 nếu trùng tên hoặc lỗi DB.
 */
int storage_create_user(Storage *s, const char *username, const char *password_hash, int initial_elo);

/**
 * @brief Tìm thông tin người chơi theo tên đăng nhập (username).
 * @param s Con trỏ Storage.
 * @param username Tên đăng nhập cần tìm.
 * @param out Cấu trúc StorageUser nhận kết quả.
 * @return 1 nếu tìm thấy, 0 nếu không tồn tại hoặc lỗi DB.
 */
int storage_find_user(Storage *s, const char *username, StorageUser *out);

/**
 * @brief Khởi tạo một ván đấu mới (chế độ cơ bản, tương thích v0.1).
 * @param s Con trỏ Storage.
 * @param white Tên người cầm quân Trắng.
 * @param black Tên người cầm quân Đen.
 * @param fen Chuỗi FEN ban đầu của ván cờ.
 * @return game_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
int storage_start(Storage *s, const char *white, const char *black, const char *fen);

/**
 * @brief Khởi tạo một ván đấu mới với đầy đủ thông tin user_id, chế độ, Elo và đồng hồ.
 * @param s Con trỏ Storage.
 * @param white_id ID người cầm Trắng trong bảng users (truyền <= 0 nếu là guest/AI).
 * @param black_id ID người cầm Đen trong bảng users (truyền <= 0 nếu là guest/AI).
 * @param white Tên hiển thị bên Trắng.
 * @param black Tên hiển thị bên Đen.
 * @param mode Chế độ chơi (pvp, vs_ai, custom, tournament).
 * @param time_control Chuỗi cấu hình đồng hồ (vd "untimed", "3+2").
 * @param white_elo Điểm Elo bên Trắng trước ván (<= 0 sẽ dùng 1200).
 * @param black_elo Điểm Elo bên Đen trước ván (<= 0 sẽ dùng 1200).
 * @param fen Chuỗi FEN ban đầu của ván cờ.
 * @return game_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
int storage_start_ex(Storage *s, int white_id, int black_id,
                     const char *white, const char *black,
                     const char *mode, const char *time_control,
                     int white_elo, int black_elo, const char *fen);

/**
 * @brief Lưu một nước đi (và tùy chọn kết thúc ván) trong 1 transaction nguyên tử.
 * @param s Con trỏ Storage.
 * @param game ID ván đấu cần ghi.
 * @param ply Thứ tự nửa nước (1, 2, 3...).
 * @param uci Ký hiệu nước đi dạng UCI.
 * @param fen Trạng thái FEN ngay sau nước đi.
 * @param result Kết quả kết thúc ván (NULL nếu ván chưa kết thúc).
 * @param reason Lý do kết thúc ván (NULL nếu ván chưa kết thúc).
 * @return 1 nếu commit thành công, 0 nếu lỗi và đã rollback.
 */
int storage_move(Storage *s, int game, int ply, const char *uci, const char *fen,
                 const char *result, const char *reason);

/**
 * @brief Phiên bản mở rộng của storage_move, lưu thêm SAN, đồng hồ và điểm đánh giá.
 * @param s Con trỏ Storage.
 * @param game ID ván đấu cần ghi.
 * @param ply Thứ tự nửa nước (1, 2, 3...).
 * @param uci Ký hiệu nước đi dạng UCI.
 * @param san Ký hiệu nước đi dạng SAN (có thể truyền NULL hoặc chuỗi rỗng).
 * @param fen Trạng thái FEN ngay sau nước đi.
 * @param time_left_ms Thời gian còn lại của bên vừa đi (ms).
 * @param eval_cp Điểm đánh giá thế cờ của engine (centipawn).
 * @param result Kết quả kết thúc ván (NULL nếu ván vẫn đang chơi).
 * @param reason Lý do kết thúc ván (bắt buộc khác NULL khi result khác NULL).
 * @return 1 nếu commit thành công, 0 nếu lỗi và đã rollback.
 */
int storage_move_ex(Storage *s, int game, int ply, const char *uci, const char *san,
                    const char *fen, int time_left_ms, int eval_cp,
                    const char *result, const char *reason);

/**
 * @brief Cập nhật kết quả kết thúc cho ván đấu đang chơi (result = '*').
 * @param s Con trỏ Storage.
 * @param game ID ván đấu cần kết thúc.
 * @param result Chuỗi kết quả ('1-0', '0-1', '1/2-1/2', 'aborted').
 * @param reason Lý do kết thúc ván (checkmate, resign, timeout...).
 * @return 1 nếu cập nhật thành công đúng 1 dòng, 0 nếu ván đã kết thúc hoặc lỗi.
 */
int storage_finish(Storage *s, int game, const char *result, const char *reason);

/**
 * @brief Chốt kết quả ván đấu, cập nhật Elo + W/L/D cho cả hai người chơi và ghi elo_history
 *        trong DUY NHẤT một giao dịch SQLite nguyên tử (all-or-nothing).
 * @param settle Tùy chọn (có thể NULL nếu không tính Elo); nếu ranked=1 sẽ điền Elo before/after.
 * @return 1 nếu COMMIT thành công, 0 nếu thất bại (toàn bộ giao dịch đã ROLLBACK).
 */
int storage_settle_game(Storage *s, int game, const char *result, const char *reason,
                        StorageSettlement *settle);

/**
 * @brief Ghi nước đi cuối cùng và chốt kết quả + Elo cả hai bên trong DUY NHẤT một giao dịch nguyên tử.
 * @return 1 nếu COMMIT thành công, 0 nếu thất bại (đã ROLLBACK).
 */
int storage_move_and_settle(Storage *s, int game, int ply, const char *uci, const char *san,
                            const char *fen, int time_left_ms, int eval_cp,
                            const char *result, const char *reason,
                            StorageSettlement *settle);

/**
 * @brief Cập nhật điểm Elo, thống kê thắng/thua/hòa và ghi lịch sử elo_history trong 1 transaction.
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
                       int win_delta, int loss_delta, int draw_delta);

/**
 * @brief Lấy danh sách bảng xếp hạng Top người chơi theo Elo giảm dần.
 * @param s Con trỏ Storage.
 * @param out Mảng StorageUser nhận kết quả.
 * @param max_count Số lượng bản ghi tối đa cần lấy.
 * @return Số bản ghi thực tế đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_leaderboard(Storage *s, StorageUser *out, int max_count);

/**
 * @brief Lấy lịch sử các ván đấu gần nhất của một tài khoản đã đăng ký theo user_id (có phân trang).
 * @param s Con trỏ Storage.
 * @param user_id ID bất biến trong bảng users (không trùng với guest cùng tên).
 * @param offset Vị trí bản ghi bắt đầu (>= 0).
 * @param out Mảng StorageGame nhận kết quả.
 * @param max_count Số lượng ván tối đa cần lấy.
 * @return Số bản ghi thực tế đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_user_games_by_id_paged(Storage *s, int user_id, int offset,
                                   StorageGame *out, int max_count);

/**
 * @brief Lấy danh sách lịch sử các ván đấu gần nhất của một người chơi (có phân trang).
 * @param s Con trỏ Storage.
 * @param username Tên người chơi (khớp bên Trắng hoặc Đen).
 * @param offset Vị trí bản ghi bắt đầu (>= 0).
 * @param out Mảng StorageGame nhận kết quả.
 * @param max_count Số lượng ván tối đa cần lấy.
 * @return Số bản ghi thực tế đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_user_games_paged(Storage *s, const char *username, int offset,
                             StorageGame *out, int max_count);

/**
 * @brief Lấy danh sách lịch sử các ván đấu gần nhất của một người chơi (từ offset 0).
 * @param s Con trỏ Storage.
 * @param username Tên người chơi (khớp bên Trắng hoặc Đen).
 * @param out Mảng StorageGame nhận kết quả.
 * @param max_count Số lượng ván tối đa cần lấy.
 * @return Số bản ghi thực tế đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_user_games(Storage *s, const char *username, StorageGame *out, int max_count);

/**
 * @brief Lấy lịch sử biến động Elo của người chơi theo thứ tự thời gian tăng dần.
 * @param s Con trỏ Storage.
 * @param user_id ID người chơi trong bảng users.
 * @param out Mảng StorageEloPoint nhận kết quả.
 * @param max_count Số mốc tối đa cần lấy.
 * @return Số bản ghi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_elo_history(Storage *s, int user_id, StorageEloPoint *out, int max_count);

/**
 * @brief Cập nhật mốc thời gian đăng nhập gần nhất (last_login_at) cho người chơi.
 * @param s Con trỏ Storage.
 * @param user_id ID người chơi trong bảng users.
 * @return 1 nếu cập nhật thành công đúng 1 dòng, 0 nếu không tìm thấy hoặc lỗi DB.
 */
int storage_touch_login(Storage *s, int user_id);

/**
 * @brief Lấy toàn bộ chuỗi nước đi của một ván đấu theo thứ tự ply tăng dần (Replay).
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần phát lại.
 * @param out Mảng StorageMove nhận kết quả.
 * @param max_count Sức chứa tối đa của mảng out.
 * @return Số nước đi đã đọc (>= 0), -1 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_game_moves(Storage *s, int game_id, StorageMove *out, int max_count);

/**
 * @brief Lấy thông tin chi tiết một ván đấu theo game_id.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần truy vấn.
 * @param out Cấu trúc StorageGame nhận kết quả.
 * @return 1 nếu tìm thấy, 0 nếu không tồn tại hoặc lỗi DB.
 */
int storage_get_game(Storage *s, int game_id, StorageGame *out);

/**
 * @brief Lưu chuỗi biên bản PGN đã sinh vào dòng ván đấu tương ứng trong bảng games.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần cập nhật.
 * @param pgn Chuỗi biên bản ván cờ theo định dạng PGN.
 * @return 1 nếu cập nhật thành công đúng 1 dòng, 0 nếu lỗi DB.
 */
int storage_set_pgn(Storage *s, int game_id, const char *pgn);

/**
 * @brief Gắn tournament_id cho một ván đấu trong bảng games.
 * @param s Con trỏ Storage.
 * @param game_id ID ván đấu cần gắn.
 * @param tournament_id ID giải đấu trong bảng tournaments.
 * @return 1 nếu thực thi thành công, 0 nếu lỗi DB hoặc tham số không hợp lệ.
 */
int storage_game_set_tournament(Storage *s, int game_id, int tournament_id);

/**
 * @brief Tạo một giải đấu mới trong bảng tournaments với trạng thái ban đầu 'waiting'.
 * @param s Con trỏ Storage.
 * @param name Tên giải đấu.
 * @param max_players Số người chơi tối đa (4 hoặc 8).
 * @param time_control Chuỗi cấu hình đồng hồ cho các ván thuộc giải.
 * @return tournament_id (> 0) nếu thành công, 0 nếu lỗi DB.
 */
int storage_tournament_create(Storage *s, const char *name, int max_players, const char *time_control);

/**
 * @brief Lưu hoặc cập nhật (upsert) kết quả một cặp đấu trong bảng tournament_matches.
 * @param s Con trỏ Storage.
 * @param tournament_id ID giải đấu.
 * @param round_num Số thứ tự vòng đấu (1, 2, 3...).
 * @param slot_num Vị trí cặp đấu trong vòng (0..).
 * @param white_id user_id bên Trắng (<= 0 lưu NULL nếu là AI/chưa xác định).
 * @param black_id user_id bên Đen (<= 0 lưu NULL nếu là AI/chưa xác định).
 * @param game_id ID ván đấu gắn với cặp này (<= 0 lưu NULL nếu walkover/AI vs AI).
 * @param winner_id user_id người thắng (<= 0 lưu NULL nếu chưa xong hoặc AI thắng).
 * @param status Trạng thái cặp đấu ("pending", "playing", "done").
 * @return 1 nếu thành công, 0 nếu lỗi DB.
 */
int storage_tournament_save_match(Storage *s, int tournament_id, int round_num, int slot_num,
                                  int white_id, int black_id, int game_id, int winner_id,
                                  const char *status);

/**
 * @brief Cập nhật trạng thái giải đấu (vd waiting -> running) trong bảng tournaments.
 */
int storage_tournament_set_status(Storage *s, int tournament_id, const char *status);

/**
 * @brief Đánh dấu giải đấu đã kết thúc kèm nhà vô địch và thời điểm ended_at.
 * @param s Con trỏ Storage.
 * @param tournament_id ID giải đấu cần cập nhật.
 * @param winner_id user_id nhà vô địch (<= 0 lưu NULL nếu AI vô địch).
 * @param status Trạng thái kết thúc (thường là "finished").
 * @return 1 nếu cập nhật thành công đúng 1 dòng, 0 nếu lỗi DB.
 */
int storage_tournament_finish(Storage *s, int tournament_id, int winner_id, const char *status);

#endif
