/*
 * chess.c - Cài đặt luật cờ vua chuẩn FIDE phía server
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Chức năng: kiểm tra đường đi của 6 loại quân, an toàn của Vua, các luật đặc biệt
 *            (nhập thành, bắt tốt qua đường, phong cấp), chiếu hết, hòa pat (stalemate),
 *            luật hòa (50 nước, thiếu lực lượng, khóa lặp 3 lần), nhập/xuất FEN và SAN.
 * Luồng xử lý chính:
 *   - Mọi nước đi đều được thử trên bản sao cục bộ 'next' rồi mới kiểm tra chiếu Vua;
 *     chỉ khi hoàn toàn hợp lệ mới ghi đè trạng thái gốc *g (đảm bảo tính nguyên tử).
 */

#include "chess.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/**
 * @brief Xác định phe sở hữu một quân cờ theo quy ước chữ hoa/thường.
 * @param p Ký tự quân cờ trên bàn ('.' là ô trống, chữ HOA = Trắng, chữ thường = Đen).
 * @return 0 nếu là quân Trắng, 1 nếu là quân Đen, -1 nếu ô trống.
 */
static int piece_side(char p) {
    if (p == '.') return -1;
    return islower((unsigned char)p) ? 1 : 0;
}

/**
 * @brief Ghi thông điệp lỗi vào bộ đệm (nếu được cấp) và trả về 0 để gọi dạng early return.
 * @param e Bộ đệm nhận chuỗi lỗi (có thể NULL).
 * @param n Kích thước bộ đệm e.
 * @param s Chuỗi mô tả lý do lỗi.
 * @return Luôn trả về 0 (báo thất bại).
 */
static int fail(char *e, unsigned n, const char *s) {
    if (e && n > 0) snprintf(e, n, "%s", s);
    return 0;
}

/**
 * @brief Khởi tạo bàn cờ ở thế xuất phát chuẩn (64 ký tự từ hàng 8 xuống hàng 1).
 * @param g Con trỏ trạng thái bàn cờ cần khởi tạo.
 */
void chess_init(Chess *g) {
    memcpy(g->board, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 64);
    g->turn = 0;
    g->castling = 15; /* KQkq: bật đủ 4 quyền nhập thành ban đầu (0b1111) */
    g->ep = -1;
    g->halfmove = 0;
    g->fullmove = 1;
}

/**
 * @brief Chuyển ký hiệu ô đại số (vd "e2") sang chỉ số mảng 0..63 (a8=0, h1=63).
 * @param s Chuỗi tọa độ có ít nhất 2 ký tự ('a'..'h', '1'..'8').
 * @return Chỉ số ô 0..63 nếu hợp lệ, -1 nếu sai định dạng.
 */
int chess_square(const char *s) {
    if (!s || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return -1;
    return ('8' - s[1]) * 8 + (s[0] - 'a');
}

/**
 * @brief Kiểm tra đoạn thẳng nối giữa ô a và ô b (ngang, dọc hoặc chéo) có thông thoáng không.
 * @param g Trạng thái bàn cờ hiện tại.
 * @param a Chỉ số ô xuất phát (không kiểm tra ô này).
 * @param b Chỉ số ô đích (không kiểm tra ô này).
 * @return 1 nếu không có quân nào chặn ở giữa, 0 nếu bị cản.
 */
static int clear_path(const Chess *g, int a, int b) {
    int r = a / 8, c = a % 8;
    int dr = (b / 8 > r) - (b / 8 < r);
    int dc = (b % 8 > c) - (b % 8 < c);
    r += dr;
    c += dc;
    while (r * 8 + c != b) {
        if (g->board[r * 8 + c] != '.') return 0;
        r += dr;
        c += dc;
    }
    return 1;
}

/**
 * @brief Kiểm tra ô target có đang bị bất kỳ quân nào của phe 'by' tấn công hay không.
 * @param g Trạng thái bàn cờ hiện tại.
 * @param target Chỉ số ô cần kiểm tra (0..63).
 * @param by Phe tấn công (0 = Trắng, 1 = Đen).
 * @return 1 nếu có ít nhất một quân của phe 'by' khống chế ô target, 0 nếu không.
 */
static int attacked(const Chess *g, int target, int by) {
    for (int a = 0; a < 64; a++) {
        char p = g->board[a];
        if (piece_side(p) != by) continue;
        int dr = target / 8 - a / 8;
        int dc = target % 8 - a % 8;
        int ar = abs(dr), ac = abs(dc);
        switch (tolower((unsigned char)p)) {
        case 'p':
            if (dr == (by ? 1 : -1) && ac == 1) return 1;
            break;
        case 'n':
            if (ar * ac == 2) return 1;
            break;
        case 'k':
            if (ar <= 1 && ac <= 1 && (ar + ac) > 0) return 1;
            break;
        case 'b':
            if (ar > 0 && ar == ac && clear_path(g, a, target)) return 1;
            break;
        case 'r':
            if ((dr == 0 || dc == 0) && a != target && clear_path(g, a, target)) return 1;
            break;
        case 'q':
            if (a != target && (ar == ac || dr == 0 || dc == 0) && clear_path(g, a, target)) return 1;
            break;
        }
    }
    return 0;
}

/**
 * @brief Tìm Vua của phe 'who' và kiểm tra xem Vua có đang bị phe đối phương chiếu hay không.
 * @param g Trạng thái bàn cờ hiện tại.
 * @param who Phe cần kiểm tra an toàn Vua (0 = Trắng, 1 = Đen).
 * @return 1 nếu Vua đang bị chiếu (hoặc thiếu Vua trên bàn), 0 nếu an toàn.
 */
int chess_in_check(const Chess *g, int who) {
    char king = who ? 'k' : 'K';
    for (int i = 0; i < 64; i++) {
        if (g->board[i] == king) return attacked(g, i, 1 - who);
    }
    return 1;
}

/**
 * @brief Kiểm tra và thử áp dụng nước đi (a -> b) trên bản sao cục bộ trước khi cập nhật *g.
 *
 * Luồng xử lý:
 *   - Bước 1: Xác minh quyền sở hữu quân và ô đích hợp lệ (không ăn quân mình hay Vua).
 *   - Bước 2: Kiểm tra hình học di chuyển, nhập thành, bắt tốt qua đường và phong cấp.
 *   - Bước 3: Áp dụng thử lên bản sao 'next' để chắc chắn Vua mình không bị lộ chiếu.
 *   - Bước 4: Cập nhật quyền nhập thành, ô en passant, đồng hồ 50 nước và đổi lượt đi.
 *
 * @param g Con trỏ trạng thái bàn cờ (chỉ sửa đổi khi nước đi hoàn toàn hợp lệ).
 * @param a Chỉ số ô xuất phát (0..63).
 * @param b Chỉ số ô đích (0..63).
 * @param promotion Ký tự quân phong cấp ('q', 'r', 'b', 'n') hoặc 0 nếu không phong cấp.
 * @param e Bộ đệm ghi lý do lỗi (có thể NULL).
 * @param n Kích thước bộ đệm e.
 * @return 1 nếu nước đi hợp lệ và đã cập nhật *g, 0 nếu bất hợp lệ.
 */
static int apply(Chess *g, int a, int b, char promotion, char *e, unsigned n) {
    if (a < 0 || b < 0 || a == b) return fail(e, n, "Invalid coordinates");

    char p = g->board[a];
    char captured = g->board[b];
    char kind = (char)tolower((unsigned char)p);
    int who = g->turn;
    int dr = b / 8 - a / 8;
    int dc = b % 8 - a % 8;
    int ar = abs(dr), ac = abs(dc);
    int dir = who ? 1 : -1;
    int capture_ep = 0, castle = 0, legal = 0;

    /* Bước 1: Kiểm tra quân đi thuộc phe đến lượt và không ăn quân mình hay Vua đối phương. */
    if (piece_side(p) != who) return fail(e, n, "Not your piece or turn");
    if (piece_side(captured) == who || tolower((unsigned char)captured) == 'k') {
        return fail(e, n, "Invalid destination");
    }

    /* Bước 2: Kiểm tra hình học nước đi và các luật đặc biệt theo từng loại quân. */
    switch (kind) {
    case 'p':
        if (dc == 0 && captured == '.' &&
            (dr == dir || (dr == 2 * dir && a / 8 == (who ? 1 : 6) && g->board[a + 8 * dir] == '.'))) {
            legal = 1;
        }
        if (ac == 1 && dr == dir && piece_side(captured) == 1 - who) legal = 1;
        if (ac == 1 && dr == dir && b == g->ep && captured == '.' &&
            g->board[b - 8 * dir] == (who ? 'P' : 'p')) {
            legal = 1;
            capture_ep = 1;
        }
        if (b / 8 == (who ? 7 : 0)) {
            if (!promotion || !strchr("qrbn", promotion)) {
                return fail(e, n, "Promotion requires q/r/b/n");
            }
        } else if (promotion) {
            return fail(e, n, "Unexpected promotion");
        }
        break;
    case 'n':
        legal = (ar * ac == 2);
        break;
    case 'b':
        legal = (ar == ac && clear_path(g, a, b));
        break;
    case 'r':
        legal = ((dr == 0 || dc == 0) && clear_path(g, a, b));
        break;
    case 'q':
        legal = ((ar == ac || dr == 0 || dc == 0) && clear_path(g, a, b));
        break;
    case 'k':
        legal = (ar <= 1 && ac <= 1);
        /* Nhập thành: Vua đi 2 ô ngang, chưa mất quyền, đường trống và không bị chiếu qua ô trung gian. */
        if (a == (who ? 4 : 60) && dr == 0 && ac == 2) {
            int right = who ? (dc > 0 ? 4 : 8) : (dc > 0 ? 1 : 2);
            int rook = dc > 0 ? a + 3 : a - 4;
            int step = dc > 0 ? 1 : -1;
            if ((g->castling & (unsigned)right) && g->board[rook] == (who ? 'r' : 'R') &&
                clear_path(g, a, rook) && !chess_in_check(g, who)) {
                /* Kiểm tra riêng ô trung gian vì luật FIDE cấm Vua đi xuyên qua ô đang bị chiếu. */
                Chess transit = *g;
                transit.board[a] = '.';
                transit.board[a + step] = p;
                if (!attacked(&transit, a + step, 1 - who)) {
                    legal = 1;
                    castle = 1;
                }
            }
        }
        break;
    }

    if (kind != 'p' && promotion) return fail(e, n, "Unexpected promotion");
    if (!legal) return fail(e, n, "Illegal piece movement");

    /* Bước 3: Thực hiện thử trên bản sao 'next' để tránh làm hỏng trạng thái gốc nếu Vua bị chiếu. */
    Chess next = *g;
    next.board[a] = '.';
    next.board[b] = p;
    if (capture_ep) next.board[b - 8 * dir] = '.';
    if (castle) {
        int rook = dc > 0 ? a + 3 : a - 4;
        next.board[rook] = '.';
        next.board[a + (dc > 0 ? 1 : -1)] = who ? 'r' : 'R';
    }
    if (kind == 'p' && promotion) {
        next.board[b] = who ? promotion : (char)toupper((unsigned char)promotion);
    }
    if (chess_in_check(&next, who)) return fail(e, n, "Move leaves king in check");

    /* Bước 4: Cập nhật quyền nhập thành, ô en passant, bộ đếm 50 nước và lượt đi. */
    if (kind == 'k') next.castling &= who ? ~12u : ~3u;
    const int rook_squares[4] = {63, 56, 7, 0}; /* h1, a1, h8, a8 */
    for (int i = 0; i < 4; i++) {
        /* Xóa quyền nếu Xe rời ô gốc hoặc bị ăn ngay trên ô gốc. */
        if (a == rook_squares[i] || b == rook_squares[i]) next.castling &= ~(1u << i);
    }
    next.ep = (kind == 'p' && ar == 2) ? (a + b) / 2 : -1;
    next.halfmove = (kind == 'p' || captured != '.' || capture_ep) ? 0 : g->halfmove + 1;
    next.fullmove = g->fullmove + who;
    next.turn = 1 - who;

    *g = next;
    return 1;
}

/**
 * @brief Phân tích chuỗi nước đi UCI (4 hoặc 5 ký tự) và áp dụng lên bàn cờ.
 * @param g Con trỏ trạng thái bàn cờ (chỉ thay đổi khi nước đi hợp lệ).
 * @param uci Chuỗi nước đi UCI (vd "e2e4", "e7e8q").
 * @param e Bộ đệm ghi lý do lỗi (có thể NULL).
 * @param n Kích thước bộ đệm e.
 * @return 1 nếu nước đi hợp lệ và đã áp dụng, 0 nếu sai cú pháp hoặc bất hợp lệ.
 */
int chess_move(Chess *g, const char *uci, char *e, unsigned n) {
    if (!uci || (strlen(uci) != 4 && strlen(uci) != 5)) {
        return fail(e, n, "Use UCI, e.g. e2e4 or e7e8q");
    }
    return apply(g, chess_square(uci), chess_square(uci + 2), uci[4], e, n);
}

/**
 * @brief Kiểm tra bên đang đến lượt còn ít nhất một nước đi hợp lệ nào không.
 * @param g Trạng thái bàn cờ cần kiểm tra.
 * @return 1 nếu còn nước đi hợp lệ, 0 nếu hết nước (chiếu hết hoặc hòa pat).
 */
int chess_has_moves(const Chess *g) {
    for (int a = 0; a < 64; a++) {
        if (piece_side(g->board[a]) != g->turn) continue;
        for (int b = 0; b < 64; b++) {
            Chess copy = *g;
            /* Nếu Tốt đến hàng cuối chỉ cần thử phong Hậu vì 4 lựa chọn đều cùng tính hợp lệ về an toàn Vua. */
            char promo = (tolower((unsigned char)g->board[a]) == 'p' && (b / 8 == 0 || b / 8 == 7)) ? 'q' : 0;
            if (apply(&copy, a, b, promo, NULL, 0)) return 1;
        }
    }
    return 0;
}

/**
 * @brief Sinh toàn bộ nước đi hợp lệ của bên đến lượt dưới dạng chuỗi UCI (phục vụ AI, gợi ý và SAN).
 * @param g Trạng thái bàn cờ hiện tại.
 * @param out Mảng đầu ra nhận các chuỗi UCI (mỗi phần tử ít nhất 6 byte; có thể NULL nếu chỉ cần đếm).
 * @param max_moves Số nước tối đa ghi vào mảng out.
 * @return Tổng số nước đi hợp lệ tìm được (có thể lớn hơn max_moves).
 */
int chess_legal_moves(const Chess *g, char out[][6], int max_moves) {
    int count = 0;
    for (int a = 0; a < 64; a++) {
        if (piece_side(g->board[a]) != g->turn) continue;
        for (int b = 0; b < 64; b++) {
            int is_promo = (tolower((unsigned char)g->board[a]) == 'p' && (b / 8 == 0 || b / 8 == 7));
            int variants = is_promo ? 4 : 1;
            for (int v = 0; v < variants; v++) {
                Chess copy = *g;
                char promo = is_promo ? "qrbn"[v] : 0;
                if (!apply(&copy, a, b, promo, NULL, 0)) continue;
                if (out && count < max_moves) {
                    out[count][0] = (char)('a' + a % 8);
                    out[count][1] = (char)('8' - a / 8);
                    out[count][2] = (char)('a' + b % 8);
                    out[count][3] = (char)('8' - b / 8);
                    out[count][4] = promo;
                    out[count][5] = '\0';
                }
                count++;
            }
        }
    }
    return count;
}

/* Kiểm tra bên đến lượt có thực sự sở hữu nước bắt tốt qua đường hợp lệ (an toàn Vua) hay không. */
static int has_legal_ep_capture(const Chess *g) {
    if (g->ep < 0 || g->ep >= 64) return 0;
    int ep_r = g->ep / 8;
    int ep_c = g->ep % 8;
    int who = g->turn;
    int pawn_r = ep_r + (who ? -1 : 1);
    if (pawn_r < 0 || pawn_r > 7) return 0;
    char my_pawn = who ? 'p' : 'P';

    for (int dc = -1; dc <= 1; dc += 2) {
        int c = ep_c + dc;
        if (c < 0 || c > 7) continue;
        int from = pawn_r * 8 + c;
        if (g->board[from] != my_pawn) continue;
        Chess copy = *g;
        if (apply(&copy, from, g->ep, 0, NULL, 0)) return 1;
    }
    return 0;
}

/**
 * @brief Định dạng 4 trường đầu của thế cờ (mảng quân, lượt đi, quyền nhập thành, ô bắt tốt qua đường).
 *
 * @param g Con trỏ trạng thái bàn cờ cần xuất.
 * @param out Bộ đệm đích nhận chuỗi kết quả.
 * @param ep_only_if_legal Nếu khác 0, chỉ xuất ô bắt tốt qua đường khi có nước bắt hợp lệ.
 */
static void format_position_fields(const Chess *g, char out[96], int ep_only_if_legal) {
    char *p = out;
    for (int r = 0; r < 8; r++) {
        int empty = 0;
        for (int c = 0; c < 8; c++) {
            char v = g->board[r * 8 + c];
            if (v == '.') {
                empty++;
            } else {
                if (empty) {
                    *p++ = (char)('0' + empty);
                    empty = 0;
                }
                *p++ = v;
            }
        }
        if (empty) *p++ = (char)('0' + empty);
        if (r != 7) *p++ = '/';
    }
    *p++ = ' ';
    *p++ = g->turn ? 'b' : 'w';
    *p++ = ' ';
    if (!g->castling) {
        *p++ = '-';
    } else {
        for (int i = 0; i < 4; i++) {
            if (g->castling & (1u << i)) *p++ = "KQkq"[i];
        }
    }
    *p++ = ' ';
    int show_ep = (g->ep >= 0) && (!ep_only_if_legal || has_legal_ep_capture(g));
    if (!show_ep) {
        *p++ = '-';
    } else {
        *p++ = (char)('a' + g->ep % 8);
        *p++ = (char)('8' - g->ep / 8);
    }
    *p = '\0';
}

/**
 * @brief Xuất 4 trường đầu của FEN làm khóa định danh thế cờ để phát hiện hòa lặp lại 3 lần.
 *
 * Chỉ giữ ô en passant trong khóa lặp khi thực sự có nước bắt tốt qua đường hợp lệ an toàn Vua.
 *
 * @param g Trạng thái bàn cờ hiện tại.
 * @param out Bộ đệm nhận chuỗi khóa (ít nhất 96 byte).
 */
void chess_position_key(const Chess *g, char out[96]) {
    format_position_fields(g, out, 1);
}

/**
 * @brief Xuất trạng thái bàn cờ đầy đủ ra chuỗi FEN chuẩn 6 trường.
 * @param g Trạng thái bàn cờ hiện tại.
 * @param out Bộ đệm nhận chuỗi FEN (ít nhất 128 byte).
 */
void chess_fen(const Chess *g, char out[128]) {
    char key[96];
    format_position_fields(g, key, 0);
    snprintf(out, 128, "%s %d %d", key, g->halfmove, g->fullmove);
}

/**
 * @brief Phân tích cú pháp và nạp chuỗi FEN (4 hoặc 6 trường) vào cấu trúc bàn cờ.
 *
 * Luồng xử lý:
 *   - Bước 1: Đọc 8 hàng x 8 cột, kiểm tra không có Tốt ở hàng 1/8 và đủ 1 Vua mỗi bên.
 *   - Bước 2: Đọc lượt đi ('w' hoặc 'b').
 *   - Bước 3: Đọc quyền nhập thành ('-' hoặc tổ hợp KQkq).
 *   - Bước 4: Đọc ô bắt tốt qua đường ('-' hoặc ô thuộc hàng 3/6).
 *   - Bước 5: Đọc tùy chọn halfmove và fullmove (mặc định 0 và 1 nếu lược bỏ).
 *   - Bước 6: Kiểm tra Vua đối phương không bị chiếu sẵn (tránh thế cờ phi logic).
 *
 * @param g Con trỏ trạng thái bàn cờ đầu ra (chỉ ghi đè khi FEN hoàn toàn hợp lệ).
 * @param fen Chuỗi FEN đầu vào.
 * @param error Bộ đệm ghi chi tiết lỗi (có thể NULL).
 * @param error_size Kích thước bộ đệm error.
 * @return 1 nếu nạp thành công, 0 nếu sai cú pháp hoặc không hợp lệ về luật cờ.
 */
int chess_from_fen(Chess *g, const char *fen, char *error, unsigned error_size) {
    if (!g || !fen || !*fen) return fail(error, error_size, "Empty FEN");

    Chess parsed;
    memset(parsed.board, '.', 64);
    parsed.turn = 0;
    parsed.castling = 0;
    parsed.ep = -1;
    parsed.halfmove = 0;
    parsed.fullmove = 1;

    /* Bước 1: Đọc và kiểm tra 8 hàng x 8 cột của trường vị trí quân cờ. */
    const char *p = fen;
    while (*p == ' ') p++;

    int r = 0, c = 0;
    int white_kings = 0, black_kings = 0;
    while (*p && *p != ' ') {
        if (*p == '/') {
            if (c != 8 || r >= 7) return fail(error, error_size, "Invalid FEN rank layout");
            r++;
            c = 0;
        } else if (*p >= '1' && *p <= '8') {
            int skip = *p - '0';
            if (c + skip > 8) return fail(error, error_size, "FEN rank exceeds 8 files");
            c += skip;
        } else if (strchr("PNBRQKpnbrqk", *p)) {
            if (c >= 8) return fail(error, error_size, "FEN rank exceeds 8 files");
            if ((*p == 'P' || *p == 'p') && (r == 0 || r == 7)) {
                return fail(error, error_size, "Pawn cannot be on rank 1 or 8");
            }
            if (*p == 'K') white_kings++;
            if (*p == 'k') black_kings++;
            parsed.board[r * 8 + c] = *p;
            c++;
        } else {
            return fail(error, error_size, "Invalid character in FEN board");
        }
        p++;
    }
    if (r != 7 || c != 8) return fail(error, error_size, "Incomplete FEN board");
    if (white_kings != 1 || black_kings != 1) return fail(error, error_size, "FEN must have exactly one king per side");

    /* Bước 2: Đọc lượt đi ('w' hoặc 'b'). */
    while (*p == ' ') p++;
    if (*p == 'w') parsed.turn = 0;
    else if (*p == 'b') parsed.turn = 1;
    else return fail(error, error_size, "Invalid FEN turn");
    p++;
    if (*p != ' ') return fail(error, error_size, "Missing FEN castling field");

    /* Bước 3: Đọc quyền nhập thành ('-' hoặc tổ hợp KQkq). */
    while (*p == ' ') p++;
    if (*p == '-') {
        p++;
    } else {
        while (*p && *p != ' ') {
            if (*p == 'K') parsed.castling |= 1u;
            else if (*p == 'Q') parsed.castling |= 2u;
            else if (*p == 'k') parsed.castling |= 4u;
            else if (*p == 'q') parsed.castling |= 8u;
            else return fail(error, error_size, "Invalid FEN castling flag");
            p++;
        }
    }
    if (*p != ' ') return fail(error, error_size, "Missing FEN en passant field");

    /* Bước 4: Đọc và kiểm tra ô bắt tốt qua đường ('-' hoặc ô đúng hàng theo lượt đi). */
    while (*p == ' ') p++;
    if (*p == '-') {
        p++;
    } else {
        int sq = chess_square(p);
        int expected_rank = parsed.turn ? 5 : 2; /* Den di -> hang 3 (row 5), Trang di -> hang 6 (row 2) */
        if (sq < 0 || sq / 8 != expected_rank) {
            return fail(error, error_size, "Invalid FEN en passant square");
        }
        int origin_sq = parsed.turn ? (sq + 8) : (sq - 8);
        int victim_sq = parsed.turn ? (sq - 8) : (sq + 8);
        char expected_pawn = parsed.turn ? 'P' : 'p';
        if (parsed.board[sq] != '.' || parsed.board[origin_sq] != '.' ||
            parsed.board[victim_sq] != expected_pawn) {
            return fail(error, error_size, "Inconsistent FEN en passant square");
        }
        parsed.ep = sq;
        p += 2;
    }

    /* Bước 5: Đọc tùy chọn halfmove và fullmove (nếu có). */
    while (*p == ' ') p++;
    if (*p) {
        char *end = NULL;
        long hm = strtol(p, &end, 10);
        if (end == p || hm < 0) return fail(error, error_size, "Invalid FEN halfmove clock");
        p = end;
        while (*p == ' ') p++;
        if (!*p) return fail(error, error_size, "Missing FEN fullmove number");
        long fm = strtol(p, &end, 10);
        if (end == p || fm < 1) return fail(error, error_size, "Invalid FEN fullmove number");
        p = end;
        while (*p == ' ') p++;
        if (*p) return fail(error, error_size, "Trailing characters in FEN");
        parsed.halfmove = (int)hm;
        parsed.fullmove = (int)fm;
    }

    /* Bước 6: Kiểm tra logic cờ vua: bên vừa đi xong không thể đang để Vua mình bị chiếu. */
    if (chess_in_check(&parsed, 1 - parsed.turn)) {
        return fail(error, error_size, "Opponent king cannot already be in check");
    }

    *g = parsed;
    return 1;
}

/**
 * @brief Kiểm tra điều kiện hòa theo luật 50 nước của FIDE (100 nửa nước liên tiếp không ăn quân/đi tốt).
 * @param g Trạng thái bàn cờ hiện tại.
 * @return 1 nếu halfmove >= 100, 0 nếu chưa.
 */
int chess_is_fifty_move_draw(const Chess *g) {
    return g->halfmove >= 100;
}

/**
 * @brief Kiểm tra điều kiện hòa do hai bên không đủ lực lượng chiếu hết.
 * @param g Trạng thái bàn cờ hiện tại.
 * @return 1 nếu thuộc trường hợp thiếu lực lượng (K vs K, K+N vs K, K+B vs K, K+B vs K+B cùng màu ô), 0 nếu còn đủ.
 */
int chess_is_insufficient_material(const Chess *g) {
    int knights = 0;
    int white_bishops = 0, black_bishops = 0;
    int bishop_color = -1;

    for (int i = 0; i < 64; i++) {
        char p = g->board[i];
        char k = (char)tolower((unsigned char)p);
        if (p == '.' || k == 'k') continue;
        /* Chỉ cần còn Tốt, Xe hoặc Hậu là ván cờ vẫn có khả năng chiếu hết. */
        if (k == 'p' || k == 'r' || k == 'q') return 0;
        if (k == 'n') {
            knights++;
        } else if (k == 'b') {
            int color = (i / 8 + i % 8) & 1;
            if (bishop_color < 0) bishop_color = color;
            else if (bishop_color != color) return 0; /* Hai Tượng khác màu ô vẫn có thể phối hợp chiếu hết */
            if (p == 'B') white_bishops++;
            else black_bishops++;
        }
    }

    /* Neu chi con Vua (va 0 Ma + bao nhieu Tuong cung 1 mau o, hoac 1 Ma khong Tuong) -> the chet. */
    int total_bishops = white_bishops + black_bishops;
    if (knights == 0) return 1; /* K vs K, hoac chi con Vua va cac Tuong cung 1 mau o (moi so luong/phe) */
    if (knights == 1 && total_bishops == 0) return 1; /* K+N vs K */
    return 0;
}

/**
 * @brief Kiểm tra phe side có khả năng chiếu hết đối phương hay không (FIDE 6.9 khi đối thủ hết giờ).
 */
int chess_side_can_mate(const Chess *g, int side) {
    if (!g || (side != 0 && side != 1)) return 0;
    if (chess_is_insufficient_material(g)) return 0;
    for (int i = 0; i < 64; i++) {
        char p = g->board[i];
        if (piece_side(p) != side) continue;
        if (tolower((unsigned char)p) != 'k') return 1;
    }
    return 0; /* Chỉ còn Vua đơn độc -> không thể chiếu hết bằng bất kỳ chuỗi nước nào */
}

/**
 * @brief Chuyển nước đi UCI hợp lệ sang ký hiệu đại số chuẩn SAN (vd "Nf3", "O-O", "exd6", "e8=Q#").
 *
 * Luồng xử lý:
 *   - Bước 1: Xử lý riêng nhập thành ngắn ("O-O") và nhập thành dài ("O-O-O").
 *   - Bước 2: Định dạng nước Tốt (cột xuất phát khi ăn quân, hậu tố '=Q/R/B/N' khi phong cấp).
 *   - Bước 3: Định dạng quân N/B/R/Q/K và thêm ký tự phân biệt cột/hàng khi nhiều quân cùng đến ô đích.
 *
 * @param before Trạng thái bàn cờ trước khi thực hiện nước đi.
 * @param uci Chuỗi nước đi UCI cần chuyển.
 * @param out Bộ đệm nhận chuỗi SAN (ít nhất 16 byte).
 * @return 1 nếu nước đi hợp lệ và chuyển đổi thành công, 0 nếu nước đi bất hợp lệ.
 */
int chess_move_san(const Chess *before, const char *uci, char out[16]) {
    if (!before || !uci || !out) return 0;

    Chess after = *before;
    if (!chess_move(&after, uci, NULL, 0)) return 0;

    int from = chess_square(uci);
    int to = chess_square(uci + 2);
    char piece = before->board[from];
    char kind = (char)tolower((unsigned char)piece);
    char promo = uci[4];

    /* Xác định hậu tố chiếu ('+') hoặc chiếu hết ('#') sau khi áp dụng nước đi. */
    char check_suffix = '\0';
    if (chess_in_check(&after, after.turn)) {
        check_suffix = chess_has_moves(&after) ? '+' : '#';
    }

    char *w = out;
    int capture = (before->board[to] != '.') ||
                  (kind == 'p' && to == before->ep && abs(to % 8 - from % 8) == 1);

    /* Bước 1: Trường hợp nhập thành gần/xa. */
    if (kind == 'k' && abs(to % 8 - from % 8) == 2) {
        if (to % 8 > from % 8) {
            memcpy(w, "O-O", 3);
            w += 3;
        } else {
            memcpy(w, "O-O-O", 5);
            w += 5;
        }
        if (check_suffix) *w++ = check_suffix;
        *w = '\0';
        return 1;
    }

    /* Bước 2: Nước đi của Tốt (ăn quân ghi cột xuất phát, phong cấp ghi '=Q/R/B/N'). */
    if (kind == 'p') {
        if (capture) {
            *w++ = (char)('a' + from % 8);
            *w++ = 'x';
        }
        *w++ = uci[2];
        *w++ = uci[3];
        if (promo) {
            *w++ = '=';
            *w++ = (char)toupper((unsigned char)promo);
        }
        if (check_suffix) *w++ = check_suffix;
        *w = '\0';
        return 1;
    }

    /* Bước 3: Nước đi của quân N/B/R/Q/K và xử lý trùng tên quân cùng đi đến ô đích. */
    *w++ = (char)toupper((unsigned char)kind);
    if (kind != 'k') {
        char legal[256][6];
        int count = chess_legal_moves(before, legal, 256);
        int ambig = 0, same_file = 0, same_rank = 0;

        for (int i = 0; i < count; i++) {
            int other_from = chess_square(legal[i]);
            int other_to = chess_square(legal[i] + 2);
            if (other_from == from || other_to != to) continue;
            if (before->board[other_from] != piece) continue;
            ambig = 1;
            if (other_from % 8 == from % 8) same_file = 1;
            if (other_from / 8 == from / 8) same_rank = 1;
        }

        if (ambig) {
            if (!same_file) *w++ = uci[0];
            else if (!same_rank) *w++ = uci[1];
            else {
                *w++ = uci[0];
                *w++ = uci[1];
            }
        }
    }

    if (capture) *w++ = 'x';
    *w++ = uci[2];
    *w++ = uci[3];
    if (check_suffix) *w++ = check_suffix;
    *w = '\0';
    return 1;
}
