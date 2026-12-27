/*
 * app.h - Cấu trúc dữ liệu và giao diện tích hợp dùng chung phía server
 *
 * Người phụ trách: Dùng chung cả nhóm (Khánh, Việt, Lộc)
 * Chức năng: định nghĩa trạng thái toàn cục (clients, rooms, db, udp_hub) và các hàm
 *            giao tiếp giữa server/main.c, server/match.c, server/tournament.c.
 * Quy ước kiến trúc: toàn bộ trạng thái khả biến (clients, rooms, db) thuộc sở hữu
 *                    duy nhất của event loop đơn luồng tại server/main.c để tránh tranh chấp đa luồng.
 */

#ifndef CHESS_APP_H
#define CHESS_APP_H

#include "protocol.h"
#include "chess.h"
#include "storage.h"
#include "log.h"
#include "udp.h"
#include "clock.h"
#include <time.h>

#define MAX_CLIENTS 128        /* Số kết nối TCP đồng thời tối đa trong event loop */
#define MAX_ROOMS 64           /* Số phòng đấu 1-1 hoạt động đồng thời tối đa */
#define MAX_POS_HISTORY 104    /* Số vị trí tối đa từ nước bất thuận nghịch gần nhất (luật lặp lại 3 lần) */
#define MAX_PENDING_INVITES 8  /* Số lời mời thách đấu tối đa trong hàng đợi của một client */

/* Một lời mời thách đấu đang chờ phản hồi trong hàng đợi của người nhận. */
typedef struct {
    int active;             /* 1 nếu slot lời mời đang hiệu lực, 0 nếu trống */
    int invite_id;          /* ID duy nhất của lời mời để ACCEPT/DECLINE chọn đích danh */
    int from_slot;          /* Chỉ số slot client của người gửi lời mời */
    char time_control[24];  /* Cấu hình đồng hồ đi kèm lời mời */
    char fen[128];          /* Chuỗi FEN tùy biến đi kèm lời mời (nếu có) */
    time_t created_at;      /* Mốc thời gian nhận lời mời để kiểm tra hết hạn (30s) */
} InviteItem;

/* Trạng thái một client đang kết nối TCP tới server. */
typedef struct {
    socket_t fd;                /* Socket TCP của client (NET_INVALID nếu slot trống) */
    Stream in;                  /* Bộ đệm đọc và tách frame JSON đến */
    Stream out;                 /* Bộ đệm hàng đợi frame JSON chờ gửi non-blocking */
    char name[25];              /* Tên hiển thị sau khi HELLO/LOGIN (rỗng nếu chưa định danh) */
    int user_id;                /* ID trong bảng users (>0 nếu đã đăng nhập, 0 nếu khách) */
    int elo;                    /* Điểm Elo hiện tại (mặc định 1200) */
    int wins;                   /* Tổng số ván thắng */
    int losses;                 /* Tổng số ván thua */
    int draws;                  /* Tổng số ván hòa */
    int latency_ms;             /* Độ trễ RTT gần nhất client báo cáo qua PING (ms) */
    char session_token[65];     /* Token phiên 64 ký tự hex để RESUME khi mất kết nối */
    int room;                   /* Chỉ số phòng đang chơi (0..MAX_ROOMS-1), -1 nếu ở sảnh chờ */
    int watching_room;          /* game_id phòng đang xem qua kênh khán giả (0 nếu không xem) */
    InviteItem invites[MAX_PENDING_INVITES]; /* Hàng đợi các lời mời thách đấu gửi tới client này */
    int closing;                /* Cờ đánh dấu ngắt kết nối an toàn sau khi xả hết hàng đợi gửi */
    time_t connected;           /* Mốc thời gian accept() để kiểm tra timeout HELLO (15s) */
    time_t last_activity;       /* Mốc nhận dữ liệu/lệnh gần nhất để kích hoạt server PING thăm dò */
    time_t ping_sent_at;        /* Mốc server chủ động gửi PING thăm dò (0 nếu chưa gửi) */
    int64_t ping_sent_ms;       /* Mốc CLOCK_MONOTONIC (ms) để tính RTT khi client phản hồi PONG */
    int awaiting_pong;          /* 1 nếu đang chờ client phản hồi PONG sau khi server gửi PING */
    char last_game_req_id[65];  /* request_id gần nhất đã commit MOVE/RESIGN (chống xử lý trùng) */
    int last_game_id;           /* ID ván đấu gần nhất (games.id) để phục vụ REMATCH */
    int last_opponent;          /* Slot đối thủ gần nhất (-1 nếu không có) */
    int last_side;              /* Màu quân ở ván gần nhất: 0 = Trắng, 1 = Đen */
    char last_time_control[24]; /* Cấu hình đồng hồ của ván gần nhất để dùng lại khi REMATCH */
    int rematch_from;           /* Slot đối thủ đang mời đấu lại (-1 nếu không có) */
    int rematch_game;           /* game_id gắn với lời mời đấu lại */
} Client;

/* Trạng thái một phòng đấu 1-1 trên server. */
typedef struct {
    int active;                             /* 1 nếu phòng đang hoạt động, 0 nếu trống */
    int players[2];                         /* Chỉ số client: players[0] = Trắng, players[1] = Đen */
    char player_names[2][25];               /* Tên cố định của Trắng/Đen (giữ nguyên khi tạm rớt mạng) */
    int player_user_ids[2];                 /* ID tài khoản của Trắng/Đen (0 nếu khách hoặc AI) */
    int player_elos[2];                     /* Điểm Elo lúc bắt đầu ván của Trắng/Đen */
    time_t disconnect_at[2];                /* Mốc rớt mạng của từng phe (0 nếu đang trực tuyến) */
    int game;                               /* ID ván đấu trong SQLite (games.id) */
    int ply;                                /* Số nửa nước đã đi (bắt đầu từ 0) */
    char last_move[8];                      /* Nước đi UCI gần nhất (để gửi lại khi RESUME) */
    Chess chess;                            /* Trạng thái bàn cờ chính thức phía server */
    char mode[16];                          /* Chế độ chơi: pvp, vs_ai, custom, tournament */
    char time_control[24];                  /* Cấu hình đồng hồ (mặc định "untimed") */
    char initial_fen[128];                  /* Chuỗi FEN khởi tạo của phòng */
    int timed;                              /* 1 nếu trận có giới hạn thời gian, 0 nếu không giới hạn */
    int64_t time_left_ms[2];                /* Thời gian còn lại của Trắng [0] và Đen [1] (ms) */
    int64_t increment_ms;                   /* Số ms cộng thêm sau mỗi nước đi hợp lệ */
    int64_t last_turn_ms;                   /* Mốc CLOCK_MONOTONIC lúc bắt đầu lượt hiện tại */
    int paused;                             /* 1 nếu trận đang tạm dừng, 0 nếu đang chạy */
    int pause_offer_side;                   /* Phe đang xin tạm dừng (-1 nếu không có, 0/1) */
    int draw_offer_side;                    /* Phe đang mời hòa (-1 nếu không có, 0/1) */
    int pos_count;                          /* Số vị trí đã lưu kể từ nước đi tốt hoặc ăn quân cuối */
    char pos_history[MAX_POS_HISTORY][96];  /* Khóa thế cờ để phát hiện hòa lặp lại 3 lần */
    int ai_difficulty;                      /* Độ sâu AI (1=easy, 2=medium, 3=hard), 0 nếu PvP */
    int ai_side;                            /* Phe của AI (-1 nếu không có AI, 0=Trắng, 1=Đen) */
    int ai_thinking;                        /* 1 nếu luồng pthread AI đang tính nước đi cho phòng */
    int last_eval_cp;                       /* Điểm đánh giá thế cờ mới nhất (centipawn theo phe Trắng) */
} Room;

extern Client clients[MAX_CLIENTS]; /* Bảng các slot kết nối TCP của server */
extern Room rooms[MAX_ROOMS];       /* Bảng các phòng đấu đang mở */
extern Storage db;                  /* Kết nối SQLite lưu tài khoản, ván đấu và Elo */
extern UdpHub udp_hub;              /* Kênh UDP phát trực tiếp bàn cờ cho khách vãng lai */

/**
 * @brief Xếp một bản tin JSON vào hàng đợi gửi của client i (đánh dấu đóng nếu tràn bộ đệm).
 * @param i Chỉ số slot client đích (0..MAX_CLIENTS-1).
 * @param j Đối tượng JSON cần xếp hàng gửi.
 */
void emit(int i, const cJSON *j);

/**
 * @brief Gửi bản tin phản hồi trực tiếp (kèm request_id và mã code tùy chọn) cho client i.
 * @param i Chỉ số slot client đích.
 * @param type Tên loại bản tin phản hồi.
 * @param req Bản tin yêu cầu gốc để trích request_id (có thể NULL).
 * @param code Mã trạng thái bổ sung (có thể NULL).
 */
void reply(int i, const char *type, const cJSON *req, const char *code);

/**
 * @brief Gửi bản tin ERROR kèm mã lỗi và request_id cho client i.
 * @param i Chỉ số slot client đích.
 * @param code Mã lỗi chuẩn theo giao thức.
 * @param req Bản tin yêu cầu gốc để trích request_id (có thể NULL).
 */
void error(int i, const char *code, const cJSON *req);

/**
 * @brief Phát danh sách người chơi trực tuyến (LOBBY) tới tất cả client đã định danh.
 */
void lobby(void);

/**
 * @brief Kiểm tra tên người chơi có hợp lệ (1..24 ký tự ASCII [A-Za-z0-9_]) hay không.
 * @param s Chuỗi tên cần kiểm tra.
 * @return 1 nếu hợp lệ, 0 nếu không hợp lệ.
 */
int valid_name(const char *s);

/**
 * @brief Kiểm tra client i có lời mời thách đấu đang chờ (gửi đi hoặc nhận vào) hay không.
 * @param i Chỉ số slot client cần kiểm tra.
 * @return 1 nếu có lời mời đang chờ, 0 nếu không.
 */
int lobby_has_invite(int i);

/**
 * @brief Lấy số giây giữ phòng chờ kết nối lại (CHESS_RECONNECT_GRACE_SEC, mặc định 15).
 * @return Số giây ân hạn trước khi xử thua do mất kết nối.
 */
int match_reconnect_grace_sec(void);

/**
 * @brief Tính thời gian còn lại hiện tại (ms) của phe side trong phòng room.
 * @param room Con trỏ phòng đấu cần tính (chỉ đọc).
 * @param side Phe cần tính: 0 = Trắng, 1 = Đen.
 * @param now_ms Mốc CLOCK_MONOTONIC hiện tại (ms).
 * @return Số mili-giây còn lại của phe side (>= 0).
 */
int64_t match_room_time_left_ms(const Room *room, int side, int64_t now_ms);

/**
 * @brief Gắn cấu hình AI (độ khó và phe của AI) cho một phòng đã tạo (ví dụ trận giải đấu fill_ai).
 * @param r Chỉ số phòng đấu (0..MAX_ROOMS-1).
 * @param ai_difficulty Độ sâu/cấp độ AI (1=easy, 2=medium, 3=hard).
 * @param ai_side Phe do AI điều khiển (0 = Trắng, 1 = Đen).
 */
void match_bind_ai(int r, int ai_difficulty, int ai_side);

/**
 * @brief Phát trạng thái bàn cờ chính thức (STATE) tới cả hai người chơi trong phòng r.
 * @param r Chỉ số phòng đấu.
 * @param last Nước đi UCI vừa thực hiện (có thể NULL).
 * @param request_id Mã request_id của lệnh gây thay đổi trạng thái (có thể NULL).
 */
void state(int r, const char *last, const char *request_id);

/**
 * @brief Chốt kết quả + Elo nguyên tử trong 1 giao dịch SQLite rồi đóng phòng đấu r.
 * @return 1 nếu commit và đóng phòng thành công, 0 nếu lỗi DB (phòng vẫn giữ nguyên).
 */
int match_settle_and_end_room(int r, const char *result, const char *reason);

/**
 * @brief Đóng phòng đấu r, gửi GAME_OVER cho hai bên và cập nhật lại danh sách LOBBY.
 *
 * Lưu ý: kết quả phải được ghi xuống CSDL thành công trước khi gọi hàm này.
 *
 * @param r Chỉ số phòng đấu cần đóng.
 * @param result Chuỗi kết quả ván đấu ("1-0", "0-1", "1/2-1/2").
 * @param reason Lý do kết thúc ván (ví dụ "checkmate", "resign", "timeout").
 */
void end_room(int r, const char *result, const char *reason);

/**
 * @brief Tạo phòng đấu mới giữa white_idx và black_idx, khởi tạo bản ghi DB và trả chỉ số phòng.
 * @param white_idx Slot client cầm quân Trắng.
 * @param black_idx Slot client cầm quân Đen (hoặc -1 nếu đấu với AI).
 * @param mode Chế độ trận đấu ("pvp", "vs_ai", "custom", "tournament").
 * @param time_control Chuỗi cấu hình đồng hồ (ví dụ "untimed", "5+0", "3+2").
 * @param custom_fen Chuỗi FEN khởi tạo tùy biến (NULL hoặc rỗng nếu dùng thế cờ chuẩn).
 * @return Chỉ số phòng (0..MAX_ROOMS-1), -1 nếu SERVER_FULL, -2 nếu STORAGE_ERROR,
 *         -3 nếu INVALID_FEN, -4 nếu BAD_TIME_CONTROL.
 */
int match_create_room(int white_idx, int black_idx, const char *mode,
                      const char *time_control, const char *custom_fen);

/**
 * @brief Kiểm tra đồng hồ của mọi phòng đang chạy, thu kết quả luồng AI pthread và xử timeout.
 */
void match_tick(void);

/**
 * @brief Chờ các luồng nền AI (nếu còn đang chạy) kết thúc an toàn trước khi tắt server.
 */
void match_wait_ai_jobs(void);

/**
 * @brief Kiểm tra tên lệnh JSON có thuộc nhóm trận đấu, AI, hồ sơ hoặc lịch sử (Tạ Hoàng Việt phụ trách) không.
 * @param type Tên loại lệnh JSON (trường "type").
 * @return 1 nếu thuộc nhóm lệnh xử lý bởi handle_game(), 0 nếu không.
 */
int match_is_command(const char *type);

/**
 * @brief Xử lý các lệnh trong trận đấu, AI, gợi ý nước đi và hồ sơ người chơi từ client i.
 * @param i Chỉ số slot client gửi yêu cầu.
 * @param req Đối tượng JSON bản tin yêu cầu.
 */
void handle_game(int i, cJSON *req);

#endif
