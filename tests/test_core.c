/*
 * test_core.c - Bo kiem thu don vi (Unit Test) doc lap cho mang, framing, luat co va SQLite
 *
 * File: tests/test_core.c
 * Vai trò trong kiến trúc CheckNet (Chess Network Lab):
 *   Bộ kiểm thử đơn vị (Unit Test) chạy độc lập không cần mở server hoàn chỉnh,
 *   xác minh tính đúng đắn của toàn bộ lớp lõi dùng chung (shared) và máy chủ:
 *   luật cờ vua (chess), giao thức đóng khung TCP/JSON & UDP/DNS (protocol),
 *   lưu trữ SQLite (storage), AI & hệ số Elo (ai, rating), đồng hồ thi đấu (clock)
 *   và hàm băm/ngẫu nhiên mật mã (crypto).
 * Luồng xử lý chính:
 *   Hàm main() lần lượt chạy 6 nhóm kiểm thử độc lập; mỗi điều kiện sử dụng macro
 *   CHECK(expr) để đếm số lượng kiểm tra và thoát ngay với mã lỗi 1 nếu thất bại,
 *   cuối cùng in ra tổng số phép kiểm tra đã vượt qua.
 */

#include "chess.h"
#include "protocol.h"
#include "storage.h"
#include "ai.h"
#include "rating.h"
#include "clock.h"
#include "crypto.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Biến đếm toàn cục (phạm vi file) ghi nhận tổng số phép kiểm tra CHECK đã thực thi */
static int checks;

/**
 * @brief Macro kiểm tra điều kiện khẳng định (assertion) trong bộ unit test.
 * @param expr Biểu thức điều kiện cần kiểm tra (khác 0 là đạt, 0 là lỗi).
 * @details Tăng biến đếm checks lên 1; nếu expr sai thì in thông tin file, dòng
 *          và biểu thức lỗi ra stderr rồi kết thúc tiến trình với mã lỗi 1.
 */
#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

/**
 * @brief Thực hiện nhanh một nước đi UCI trên bàn cờ trong ngữ cảnh kiểm thử.
 * @param g   Con trỏ tới cấu trúc trạng thái bàn cờ Chess cần cập nhật.
 * @param s   Chuỗi nước đi định dạng UCI (ví dụ: "e2e4", "e7e8n").
 * @return 1 nếu nước đi hợp lệ và đã áp dụng vào bàn cờ, 0 nếu không hợp lệ.
 */
static int move(Chess *g, const char *s) {
    /* Bộ đệm chứa lý do từ chối nước đi từ chess_move (không dùng khi test chỉ cần kết quả boolean) */
    char why[100];
    return chess_move(g, s, why, sizeof(why));
}

/**
 * @brief Xóa sạch toàn bộ quân trên bàn cờ để thiết lập thế cờ tùy chỉnh cho test.
 * @param g Con trỏ tới cấu trúc Chess cần đưa về bàn cờ trống.
 * @return Không trả về (void).
 */
static void empty(Chess *g) {
    /* Bước 1: Điền ký tự '.' đại diện cho ô trống vào toàn bộ 64 ô bàn cờ */
    memset(g->board, '.', 64);
    /* Bước 2: Đặt lại lượt đi cho Trắng (0), xóa quyền nhập thành và ô bắt tốt qua đường */
    g->turn = 0;
    g->castling = 0;
    g->ep = -1;
    /* Bước 3: Đặt lại bộ đếm 50 nước hòa và số thứ tự nước đi ban đầu */
    g->halfmove = 0;
    g->fullmove = 1;
}

/**
 * @brief Đặt một quân cờ cụ thể lên một ô xác định theo ký hiệu đại số.
 * @param g      Con trỏ tới cấu trúc Chess đang thiết lập.
 * @param square Tên ô cờ dạng đại số 2 ký tự (ví dụ: "e1", "h8").
 * @param piece  Ký tự biểu diễn quân cờ theo chuẩn FEN ('K', 'Q', 'p', ...).
 * @return Không trả về (void).
 */
static void put(Chess *g, const char *square, char piece) {
    g->board[chess_square(square)] = piece;
}

/**
 * @brief Đếm số lượng nút lá (Perft) ở độ sâu nhất định để kiểm chứng bộ sinh/kiểm tra nước đi.
 * @param g     Con trỏ hằng tới trạng thái bàn cờ hiện tại.
 * @param depth Độ sâu tìm kiếm còn lại (số nửa nước - ply).
 * @return Tổng số thế cờ hợp lệ đạt được ở độ sâu depth.
 */
static unsigned long perft(const Chess *g, int depth) {
    /* Điều kiện dừng đệ quy: ở độ sâu 0, thế cờ hiện tại tính là 1 nút lá */
    if (!depth) return 1;
    unsigned long count = 0;
    /* Bước 1: Duyệt mọi cặp ô nguồn (a) và ô đích (b) trong 64 ô bàn cờ */
    for (int a = 0; a < 64; a++) {
        for (int b = 0; b < 64; b++) {
            /* Chuyển chỉ số ô 0..63 sang chuỗi tọa độ UCI 4 ký tự đầu + chỗ cho quân phong cấp */
            char uci[6] = {
                (char)('a' + a % 8),
                (char)('8' - a / 8),
                (char)('a' + b % 8),
                (char)('8' - b / 8),
                0,
                0
            };
            /* Xác định xem nước đi có phải là Tốt tiến tới hàng cuối (hàng 8 hoặc hàng 1) để phong cấp */
            int promotion = (g->board[a] == 'P' || g->board[a] == 'p') && (b / 8 == 0 || b / 8 == 7);
            /* Bước 2: Nếu phong cấp thì thử đủ 4 quân ('q', 'r', 'b', 'n'), ngược lại chỉ thử 1 lần */
            for (int p = 0; p < (promotion ? 4 : 1); p++) {
                Chess next = *g;
                uci[4] = promotion ? "qrbn"[p] : 0;
                /* Bước 3: Thử đi nước UCI trên bản sao next; nếu hợp lệ thì cộng dồn cây con */
                if (move(&next, uci)) count += perft(&next, depth - 1);
            }
        }
    }
    return count;
}

/**
 * @brief Kiểm thử toàn diện luật cờ vua, FEN, Perft, các trường hợp hòa và ký hiệu SAN.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_rules_and_draws(void) {
    /* Bước 1: Khởi tạo bàn cờ chuẩn, kiểm tra chuỗi FEN ban đầu và số nút Perft(1..3) */
    Chess g;
    chess_init(&g);
    char fen[128];
    chess_fen(&g, fen);
    CHECK(!strcmp(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"));
    CHECK(perft(&g, 1) == 20);
    CHECK(perft(&g, 2) == 400);
    CHECK(perft(&g, 3) == 8902);

    /* Bước 2: Đảm bảo các nước đi sai luật bị từ chối và không làm biến đổi trạng thái bàn cờ */
    Chess original = g;
    CHECK(!move(&g, "e2e5"));
    CHECK(!memcmp(&g, &original, sizeof(g)));
    CHECK(!move(&g, "a7a6"));
    CHECK(!move(&g, "a1a8"));
    CHECK(!move(&g, "e2e4q"));
    CHECK(!move(&g, "xx"));

    /* Bước 3: Kiểm tra đi sai lượt và cơ chế bắt tốt qua đường (en passant) */
    CHECK(move(&g, "e2e4"));
    CHECK(!move(&g, "d2d4"));
    CHECK(move(&g, "a7a6"));
    CHECK(move(&g, "e4e5"));
    CHECK(move(&g, "d7d5"));
    CHECK(move(&g, "e5d6"));
    CHECK(g.board[chess_square("d5")] == '.');
    CHECK(g.board[chess_square("d6")] == 'P');

    /* Bước 4: Kiểm tra thế chiếu hết nhanh nhất (Fool's mate) */
    chess_init(&g);
    CHECK(move(&g, "f2f3"));
    CHECK(move(&g, "e7e5"));
    CHECK(move(&g, "g2g4"));
    CHECK(move(&g, "d8h4"));
    CHECK(chess_in_check(&g, 0));
    CHECK(!chess_has_moves(&g));

    /* Bước 5: Kiểm tra nhập thành hợp lệ và cấm nhập thành đi qua ô đang bị chiếu */
    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "h1", 'R');
    put(&g, "e8", 'k');
    g.castling = 1;
    CHECK(move(&g, "e1g1"));
    CHECK(g.board[chess_square("f1")] == 'R');
    CHECK(g.board[chess_square("h1")] == '.');
    CHECK(g.castling == 0);

    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "h1", 'R');
    put(&g, "e8", 'k');
    put(&g, "f8", 'r');
    g.castling = 1;
    CHECK(!move(&g, "e1g1"));

    /* Bước 6: Kiểm tra quân bị ghim (pinned) không được phép rời khỏi đường ghim làm hở Vua */
    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "e2", 'R');
    put(&g, "a8", 'k');
    put(&g, "e8", 'r');
    CHECK(!move(&g, "e2f2"));

    /* Bước 7: Kiểm tra bắt buộc chỉ định quân phong cấp khi Tốt lên hàng cuối */
    empty(&g);
    put(&g, "a1", 'K');
    put(&g, "h8", 'k');
    put(&g, "e7", 'P');
    CHECK(!move(&g, "e7e8"));
    CHECK(move(&g, "e7e8n"));
    CHECK(g.board[4] == 'N');

    /* Bước 8: Kiểm tra bắt tốt qua đường làm hở Vua theo hàng ngang phải bị từ chối */
    empty(&g);
    put(&g, "e5", 'K');
    put(&g, "f5", 'P');
    put(&g, "g5", 'p');
    put(&g, "h5", 'r');
    put(&g, "a8", 'k');
    g.ep = chess_square("g6");
    CHECK(!move(&g, "f5g6"));

    /* Bước 9: Kiểm tra thế hòa hết nước đi (Stalemate): không bị chiếu nhưng không có nước hợp lệ */
    empty(&g);
    put(&g, "c6", 'K');
    put(&g, "b6", 'Q');
    put(&g, "a8", 'k');
    g.turn = 1;
    CHECK(!chess_in_check(&g, 1));
    CHECK(!chess_has_moves(&g));

    /* Bước 10: Kiểm tra hai Vua không được áp sát nhau hoặc ăn nhau trực tiếp */
    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "e3", 'k');
    CHECK(!move(&g, "e1e2"));

    empty(&g);
    put(&g, "a1", 'K');
    put(&g, "e1", 'R');
    put(&g, "e8", 'k');
    CHECK(!move(&g, "e1e8"));

    /* Bước 11: Kiểm tra hàm chess_legal_moves tại vị trí xuất phát trả về đúng 20 nước */
    chess_init(&g);
    char legal[256][6];
    CHECK(chess_legal_moves(&g, legal, 256) == 20);

    /* Bước 12: Kiểm tra nạp/xuất FEN hợp lệ và phát hiện các chuỗi FEN phi logic */
    char err[100];
    Chess custom;
    const char *mate1 = "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 12 30";
    CHECK(chess_from_fen(&custom, mate1, err, sizeof(err)));
    chess_fen(&custom, fen);
    CHECK(!strcmp(fen, mate1));
    CHECK(move(&custom, "e1e8"));
    CHECK(chess_in_check(&custom, 1) && !chess_has_moves(&custom));

    /* FEN sai: thiếu Vua Đen, Tốt nằm ở hàng 8, hoặc Vua đối phương bị chiếu sẵn khi tới lượt Trắng */
    CHECK(!chess_from_fen(&custom, "8/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_from_fen(&custom, "4k2P/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_from_fen(&custom, "4k3/8/8/8/8/8/8/4R1K1 w - - 0 1", err, sizeof(err)));

    /* Bước 13: Kiểm tra luật hòa 50 nước (halfmove >= 100) */
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/R7/4K3 w - - 100 60", err, sizeof(err)));
    CHECK(chess_is_fifty_move_draw(&custom));

    /* Bước 14: Kiểm tra hòa do thiếu lực lượng (K vs K, K+N vs K, K+B vs K+B cùng màu ô) */
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom));
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/5N2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom));
    CHECK(chess_from_fen(&custom, "4k3/8/5b2/8/8/8/5B2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom)); /* f6 và f2 cùng màu ô trắng */
    CHECK(chess_from_fen(&custom, "4k3/8/4b3/8/8/8/5B2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_is_insufficient_material(&custom)); /* e6 và f2 khác màu ô */

    /* Bước 15: Kiểm tra sinh ký hiệu đại số chuẩn (SAN): nhập thành, phân biệt quân trùng tên, phong cấp, chiếu/chiếu hết */
    char san[16];
    chess_init(&g);
    CHECK(chess_move_san(&g, "g1f3", san) && !strcmp(san, "Nf3"));
    CHECK(chess_move_san(&g, "f2f3", san) && !strcmp(san, "f3") && move(&g, "f2f3"));
    CHECK(chess_move_san(&g, "e7e5", san) && !strcmp(san, "e5") && move(&g, "e7e5"));
    CHECK(chess_move_san(&g, "g2g4", san) && !strcmp(san, "g4") && move(&g, "g2g4"));
    CHECK(chess_move_san(&g, "d8h4", san) && !strcmp(san, "Qh4#"));

    CHECK(chess_from_fen(&custom, "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", err, sizeof(err)));
    CHECK(chess_move_san(&custom, "e1g1", san) && !strcmp(san, "O-O"));
    CHECK(chess_move_san(&custom, "e1c1", san) && !strcmp(san, "O-O-O"));

    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/5N2/8/1N2K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_move_san(&custom, "b1d2", san) && !strcmp(san, "Nbd2"));
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/R7/8/R3K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_move_san(&custom, "a1a2", san) && !strcmp(san, "R1a2"));
    CHECK(chess_from_fen(&custom, "4k3/P7/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_move_san(&custom, "a7a8q", san) && !strcmp(san, "a8=Q+"));
}

/**
 * @brief Kiểm thử cơ chế đóng khung bản tin (4-byte length-prefix JSON) và truyền nhận UDP/poll/DNS.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_framing_and_udp(void) {
    /* Bước 1: Tạo gói tin JSON PING và đóng gói thành khung dữ liệu chuẩn vào bộ đệm wire */
    Stream s = {0}, wire = {0};
    cJSON *j = message("PING"), *parsed = NULL;
    cJSON_AddStringToObject(j, "request_id", "1");
    CHECK(stream_queue(&wire, j) == 0);
    cJSON_Delete(j);

    /* Bước 2: Mô phỏng TCP phân mảnh — nạp từng byte vào Stream và xác minh chỉ tách gói ở byte cuối */
    for (size_t i = 0; i < wire.size; i++) {
        CHECK(stream_feed(&s, wire.data + i, 1) == 0);
        int rc = stream_next(&s, &parsed);
        CHECK(rc == (i == wire.size - 1 ? 1 : 0));
    }
    CHECK(!strcmp(json_string(parsed, "type"), "PING"));
    cJSON_Delete(parsed);
    CHECK(s.size == 0);

    /* Bước 3: Mô phỏng gộp gói TCP (coalescing) — nạp 2 gói liên tiếp và tách lần lượt cả 2 */
    CHECK(stream_feed(&s, wire.data, wire.size) == 0);
    CHECK(stream_feed(&s, wire.data, wire.size) == 0);
    CHECK(stream_next(&s, &parsed) == 1);
    cJSON_Delete(parsed);
    CHECK(stream_next(&s, &parsed) == 1);
    cJSON_Delete(parsed);
    CHECK(s.size == 0);

    /* Bước 4: Kiểm tra phòng thủ gói lỗi — kích thước vượt quá FRAME_MAX phải trả về -1 */
    uint32_t bad = htonl(FRAME_MAX + 1);
    stream_feed(&s, &bad, 4);
    CHECK(stream_next(&s, &parsed) == -1);

    /* Bước 5: Từ chối payload JSON không phải đối tượng (ví dụ mảng "[]") */
    s.size = 0;
    bad = htonl(2);
    stream_feed(&s, &bad, 4);
    stream_feed(&s, "[]", 2);
    CHECK(stream_next(&s, &parsed) == -1);

    /* Bước 6: Từ chối payload chứa ký tự NUL nhúng giữa chuỗi ("{}\0x") */
    s.size = 0;
    bad = htonl(4);
    stream_feed(&s, &bad, 4);
    stream_feed(&s, "{}\0x", 4);
    CHECK(stream_next(&s, &parsed) == -1);

    /* Bước 7: Từ chối nạp dữ liệu vượt dung lượng STREAM_CAP của bộ đệm Stream */
    s.size = 0;
    CHECK(stream_feed(&s, "", STREAM_CAP + 1) == -1);

    /* Bước 8: Kiểm tra phân giải địa chỉ IPv4/DNS và gửi/nhận datagram UDP trên loopback */
    CHECK(net_init() == 0);
    struct sockaddr_in dst;
    CHECK(net_resolve_ipv4(&dst, "localhost", 5555) == 0);
    CHECK(net_resolve_ipv4(&dst, "", 5555) == -1);

    /* Mở socket UDP máy chủ gắn cổng động (0) trên 127.0.0.1 và socket UDP máy khách */
    socket_t srv = net_udp_bind("127.0.0.1", 0);
    socket_t cli = net_udp_open();
    CHECK(srv != NET_INVALID && cli != NET_INVALID);

    /* Lấy cổng thực tế hệ điều hành vừa cấp phát cho srv bằng getsockname */
    struct sockaddr_in bound;
#ifdef _WIN32
    int blen = sizeof(bound);
#else
    socklen_t blen = sizeof(bound);
#endif
    CHECK(getsockname(srv, (struct sockaddr *)&bound, &blen) == 0);
    /* Gửi thông điệp "UDP_OK" từ cli tới địa chỉ bound của srv */
    CHECK(net_udp_sendto(cli, "UDP_OK", 6, &bound) == 6);

    /* Bước 9: Dùng net_poll chờ sự kiện POLLIN trên srv rồi nhận và đối chiếu datagram */
    net_pollfd p = {0};
    p.fd = srv;
    p.events = POLLIN;
    CHECK(net_poll(&p, 1, 500) == 1);
    char buf[16] = {0};
    struct sockaddr_in from;
    CHECK(net_udp_recvfrom(srv, buf, sizeof(buf) - 1, &from) == 6);
    CHECK(!strcmp(buf, "UDP_OK"));
    /* Đóng hai socket UDP sau khi hoàn tất kiểm tra */
    net_close(cli);
    net_close(srv);
}

/**
 * @brief Kiểm thử lớp lưu trữ SQLite in-memory: người dùng, ván đấu, nước đi, Elo, PGN và giải đấu.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_storage(void) {
    /* Bước 1: Mở cơ sở dữ liệu SQLite tạm trong bộ nhớ RAM (":memory:") */
    Storage s;
    CHECK(storage_open(&s, ":memory:"));

    /* Bước 2: Tạo tài khoản người dùng, kiểm tra tìm kiếm và ràng buộc chống trùng username */
    int u1 = storage_create_user(&s, "Viet", "hash_v", 1200);
    int u2 = storage_create_user(&s, "Khanh", "hash_k", 1250);
    CHECK(u1 > 0 && u2 > 0);
    CHECK(storage_create_user(&s, "Viet", "dup", 1200) == 0);

    StorageUser user;
    CHECK(storage_find_user(&s, "Viet", &user));
    CHECK(user.id == u1 && user.elo == 1200 && !strcmp(user.password_hash, "hash_v"));

    /* Bước 3: Khởi tạo ván đấu, lưu nước đi và kiểm tra rollback khi trùng ply hoặc ván đã kết thúc */
    int id = storage_start_ex(&s, u1, u2, "Viet", "Khanh", "pvp", "5+0", 1200, 1250, "start");
    CHECK(id > 0);
    CHECK(storage_move(&s, id, 1, "e2e4", "after_e4", NULL, NULL));
    /* Trùng số thứ tự ply=1 phải thất bại và không ghi đè FEN hiện tại */
    CHECK(!storage_move(&s, id, 1, "d2d4", "bad", NULL, NULL));

    /* Truy vấn SQL trực tiếp để xác nhận current_fen trong bảng games vẫn là "after_e4" */
    sqlite3_stmt *q = NULL;
    CHECK(sqlite3_prepare_v2(s.db, "SELECT current_fen FROM games WHERE id=?", -1, &q, NULL) == SQLITE_OK);
    sqlite3_bind_int(q, 1, id);
    CHECK(sqlite3_step(q) == SQLITE_ROW);
    CHECK(!strcmp((const char *)sqlite3_column_text(q, 0), "after_e4"));
    sqlite3_finalize(q);

    /* Ghi nước kết thúc ván (1-0 checkmate), sau đó chặn kết thúc lại hoặc ghi thêm nước mới */
    CHECK(storage_move(&s, id, 2, "e7e5", "after_e5", "1-0", "checkmate"));
    CHECK(!storage_finish(&s, id, "0-1", "resign"));
    CHECK(!storage_move(&s, id, 3, "g1f3", "invalid", NULL, NULL));

    /* Xác nhận bảng moves chỉ có đúng 2 bản ghi hợp lệ cho ván đấu */
    CHECK(sqlite3_prepare_v2(s.db, "SELECT count(*) FROM moves WHERE game_id=?", -1, &q, NULL) == SQLITE_OK);
    sqlite3_bind_int(q, 1, id);
    CHECK(sqlite3_step(q) == SQLITE_ROW);
    CHECK(sqlite3_column_int(q, 0) == 2);
    sqlite3_finalize(q);

    /* Bước 4: Cập nhật điểm Elo và kiểm tra bảng xếp hạng, lịch sử ván và replay nước đi */
    CHECK(storage_record_elo(&s, id, u1, 1218, 1, 0, 0));
    CHECK(storage_record_elo(&s, id, u2, 1232, 0, 1, 0));

    StorageUser top[4];
    CHECK(storage_leaderboard(&s, top, 4) == 2);
    CHECK(!strcmp(top[0].username, "Khanh") && top[0].elo == 1232);
    CHECK(!strcmp(top[1].username, "Viet") && top[1].elo == 1218 && top[1].wins == 1);

    StorageGame hist[4];
    CHECK(storage_user_games(&s, "Viet", hist, 4) == 1);
    CHECK(hist[0].id == id && hist[0].white_elo_after == 1218 && !strcmp(hist[0].reason, "checkmate"));

    StorageMove replay[8];
    CHECK(storage_game_moves(&s, id, replay, 8) == 2);
    CHECK(!strcmp(replay[0].uci, "e2e4") && !strcmp(replay[1].uci, "e7e5"));

    /* Bước 5: Kiểm tra lấy chi tiết 1 ván, cập nhật PGN, dấu thời gian đăng nhập và phân trang */
    StorageGame one;
    CHECK(storage_get_game(&s, id, &one) && one.id == id && !strcmp(one.white, "Viet"));
    CHECK(storage_set_pgn(&s, id, "1. e4 e5 1-0"));
    CHECK(storage_touch_login(&s, u1));

    StorageEloPoint epts[4];
    CHECK(storage_elo_history(&s, u1, epts, 4) == 1);
    CHECK(epts[0].game_id == id && epts[0].old_elo == 1200 && epts[0].new_elo == 1218 && epts[0].delta == 18);

    StorageGame paged[2];
    CHECK(storage_user_games_paged(&s, "Viet", 0, paged, 1) == 1);
    CHECK(storage_user_games_paged(&s, "Viet", 1, paged, 1) == 0);

    /* Bước 6: Kiểm tra tạo giải đấu, gắn ván vào giải, lưu cặp đấu và kết thúc giải */
    int tid = storage_tournament_create(&s, "Weekend Cup", 4, "3+2");
    CHECK(tid > 0);
    CHECK(storage_game_set_tournament(&s, id, tid));
    CHECK(storage_tournament_save_match(&s, tid, 1, 0, u1, u2, id, 0, "playing"));
    CHECK(storage_tournament_save_match(&s, tid, 1, 0, u1, u2, id, u1, "done"));
    CHECK(storage_tournament_finish(&s, tid, u1, "finished"));

    /* Bước 7: Đóng kết nối SQLite */
    storage_close(&s);
}

/**
 * @brief Kiểm thử tính toán Elo (cố định, động, bậc hạng, biên độ ghép trận) và tìm nước đi AI.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_ai_and_rating(void) {
    /* Bước 1: Kiểm tra công thức Elo cân bằng, trường hợp lệch trình độ và ngưỡng sàn ELO_FLOOR */
    int nw = 0, nb = 0;
    rating_calc_elo(1200, 1200, 1.0, 32, &nw, &nb);
    CHECK(nw == 1216 && nb == 1184);
    rating_calc_elo(1200, 1200, 0.5, 32, &nw, &nb);
    CHECK(nw == 1200 && nb == 1200);
    rating_calc_elo(1000, 1400, 1.0, 32, &nw, &nb);
    CHECK(nw > 1025 && nb < 1375);
    rating_calc_elo(105, 1600, 0.0, 32, &nw, &nb);
    CHECK(nw >= ELO_FLOOR);

    /* Bước 2: Kiểm tra K-factor động theo ngưỡng Elo và ánh xạ tên bậc hạng Rank */
    CHECK(rating_k_factor(1200) == 32);
    CHECK(rating_k_factor(1650) == 24);
    CHECK(rating_k_factor(2100) == 16);
    rating_calc_elo_dynamic(1200, 1200, 1.0, &nw, &nb);
    CHECK(nw == 1216 && nb == 1184);
    rating_calc_elo_dynamic(2000, 2000, 1.0, &nw, &nb);
    CHECK(nw == 2008 && nb == 1992);
    CHECK(strcmp(rating_tier_name(1050), "bronze") == 0);
    CHECK(strcmp(rating_tier_name(1200), "silver") == 0);
    CHECK(strcmp(rating_tier_name(1350), "gold") == 0);
    CHECK(strcmp(rating_tier_name(1550), "platinum") == 0);
    CHECK(strcmp(rating_tier_name(1750), "master") == 0);

    /* Bước 3: Kiểm tra biên độ chênh lệch Elo mở rộng theo thời gian chờ ghép trận */
    CHECK(rating_match_window(0) == 100);
    CHECK(rating_match_window(5) == 150);
    CHECK(rating_match_window(15) == 250);
    CHECK(rating_match_window(30) == 400);
    CHECK(rating_match_window(60) == 400);

    /* Bước 4: Kiểm tra bộ phân tích chuỗi độ khó AI (easy/medium/hard/chuỗi rỗng/không hợp lệ) */
    CHECK(ai_parse_difficulty("easy") == 1);
    CHECK(ai_parse_difficulty("medium") == 2);
    CHECK(ai_parse_difficulty("") == 2);
    CHECK(ai_parse_difficulty("hard") == 3);
    CHECK(ai_parse_difficulty("impossible") == 0);

    /* Bước 5: Kiểm tra AI chọn nước ăn Hậu miễn phí, chiếu hết 1 nước, 2 nước và tránh bẫy mất Hậu */
    Chess g;
    char err[100], uci[6];
    int eval_cp = 0;
    CHECK(chess_from_fen(&g, "4k3/8/8/3q4/8/8/3Q4/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 1, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "d2d5") && eval_cp > 500);

    /* Chiếu hết trong 1 nước: Re8# */
    CHECK(chess_from_fen(&g, "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 2, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "e1e8") && eval_cp > 29000);

    /* Chiếu hết bắt buộc trong 2 nước: 1. Qe8+ Rxe8 2. Rxe8# */
    CHECK(chess_from_fen(&g, "3r2k1/5ppp/8/8/8/8/4Q1PP/4R1K1 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 3, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "e2e8") && eval_cp > 29000);

    /* Không lấy Hậu ăn Tốt đang được Mã bảo vệ (c3d5 -> Nxd5) */
    CHECK(chess_from_fen(&g, "4k3/8/5n2/3p4/8/2Q5/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 2, uci, &eval_cp) == 1);
    CHECK(strcmp(uci, "c3d5") != 0);
}

/**
 * @brief Kiểm thử đồng hồ đơn điệu, thời gian epoch và phân tích chuỗi time control.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_clock(void) {
    int timed = -1;
    int64_t base_ms = -1, inc_ms = -1;

    /* Bước 1: Kiểm tra đồng hồ monotonic trả về giá trị dương và các cấu hình không giới hạn thời gian */
    CHECK(clock_now_ms() > 0);
    CHECK(clock_parse_control("untimed", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 0 && base_ms == 0 && inc_ms == 0);

    CHECK(clock_parse_control("", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 0);

    /* Bước 2: Kiểm tra định dạng phút+giây ("3+2", "10") và tiền tố giây ("sec:2+1") */
    CHECK(clock_parse_control("3+2", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 180000 && inc_ms == 2000);

    CHECK(clock_parse_control("10", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 600000 && inc_ms == 0);

    CHECK(clock_parse_control("sec:2+1", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 2000 && inc_ms == 1000);

    /* Bước 3: Kiểm tra từ chối chuỗi sai định dạng và kiểm tra giá trị epoch thực tế */
    CHECK(clock_parse_control("0+0", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("abc", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("sec:0+1", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("3+2x", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_epoch_ms() > 1700000000000LL);
}

/**
 * @brief Kiểm thử sinh token hex ngẫu nhiên và băm/xác thực mật khẩu PBKDF2.
 * @return Không trả về (void); dừng chương trình nếu bất kỳ CHECK nào thất bại.
 */
static void test_crypto(void) {
    /* Bước 1: Sinh hai chuỗi ngẫu nhiên 32 byte (64 ký tự hex) và đảm bảo chúng khác nhau */
    char tok1[65], tok2[65];
    CHECK(crypto_random_hex(tok1, 32) == 1);
    CHECK(crypto_random_hex(tok2, 32) == 1);
    CHECK(strlen(tok1) == 64 && strlen(tok2) == 64 && strcmp(tok1, tok2) != 0);

    /* Bước 2: Băm cùng một mật khẩu 2 lần, kiểm tra tiền tố PBKDF2 và salt ngẫu nhiên khác nhau */
    char h1[CRYPTO_HASH_MAX], h2[CRYPTO_HASH_MAX];
    CHECK(crypto_hash_password("secret123", h1, sizeof(h1)) == 1);
    CHECK(crypto_hash_password("secret123", h2, sizeof(h2)) == 1);
    CHECK(strncmp(h1, "pbkdf2$100000$", 14) == 0);
    CHECK(strcmp(h1, h2) != 0); /* Salt ngẫu nhiên mỗi lần băm */

    /* Bước 3: Kiểm tra xác thực mật khẩu đúng, mật khẩu sai, chuỗi hash lỗi và mật khẩu rỗng */
    CHECK(crypto_verify_password("secret123", h1) == 1);
    CHECK(crypto_verify_password("wrong_pass", h1) == 0);
    CHECK(crypto_verify_password("secret123", "invalid_format") == 0);
    CHECK(crypto_hash_password("", h1, sizeof(h1)) == 0);
}

/**
 * @brief Điểm vào chính của bộ kiểm thử đơn vị test_core.
 * @return 0 khi toàn bộ các phép kiểm tra CHECK đều thành công.
 */
int main(void) {
    /* Lần lượt thực thi 6 nhóm unit test cho các module cốt lõi */
    test_rules_and_draws();
    test_framing_and_udp();
    test_storage();
    test_ai_and_rating();
    test_clock();
    test_crypto();
    /* In báo cáo tổng số lượng CHECK đã vượt qua */
    printf("PASS %d checks (rules + draws + FEN + perft + UDP/DNS + framing + SQLite + AI/Elo + clock + crypto)\n", checks);
    return 0;
}
