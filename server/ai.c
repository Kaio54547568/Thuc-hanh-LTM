/*
 * ai.c - Bộ máy AI cờ vua dùng Negamax + Alpha-Beta, Quiescence, MVV-LVA và bảng vị trí PST
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Luồng xử lý chính:
 *   - ai_eval(): kết hợp điểm vật chất chuẩn và bảng vị trí PST (board[0]=a8 .. board[63]=h1).
 *   - score_move_order() / sort_moves(): ưu tiên nước ăn quân (MVV-LVA) và phong cấp để cắt tỉa sớm.
 *   - negamax() + quiescence(): tìm kiếm Alpha-Beta, mở rộng nước ồn ào tránh hiệu ứng chân trời
 *     (horizon effect) và ưu tiên chiếu hết sớm thông qua điểm (AI_MATE_SCORE - ply).
 */

#include "ai.h"
#include <ctype.h>
#include <string.h>

#define AI_MATE_SCORE 30000   /* Điểm chiếu hết cơ sở; trừ ply để ưu tiên chiếu hết sớm và kéo dài khi bị chiếu */
#define AI_INF_SCORE  100000  /* Cận vô cực (±alpha/beta) khi khởi tạo cửa sổ tìm kiếm Alpha-Beta */
#define AI_MAX_NODES  200000  /* Giới hạn số nút duyệt tối đa để tránh chặn event loop server quá lâu */

/* Bảng vị trí PST cho quân Trắng (hàng 8 -> hàng 1); cộng thưởng/phạt centipawn theo ô đứng.
 * Quân Đen dùng chung bảng nhưng lật dọc bằng chỉ số (sq ^ 56) do 56 = 7 * 8. */
static const int PST_PAWN[64] = {
     0,  0,  0,  0,  0,  0,  0,  0,
    50, 50, 50, 50, 50, 50, 50, 50,
    10, 10, 20, 30, 30, 20, 10, 10,
     5,  5, 10, 25, 25, 10,  5,  5,
     0,  0,  0, 20, 20,  0,  0,  0,
     5, -5,-10,  0,  0,-10, -5,  5,
     5, 10, 10,-20,-20, 10, 10,  5,
     0,  0,  0,  0,  0,  0,  0,  0
};

static const int PST_KNIGHT[64] = {
   -50,-40,-30,-30,-30,-30,-40,-50,
   -40,-20,  0,  0,  0,  0,-20,-40,
   -30,  0, 10, 15, 15, 10,  0,-30,
   -30,  5, 15, 20, 20, 15,  5,-30,
   -30,  0, 15, 20, 20, 15,  0,-30,
   -30,  5, 10, 15, 15, 10,  5,-30,
   -40,-20,  0,  5,  5,  0,-20,-40,
   -50,-40,-30,-30,-30,-30,-40,-50
};

static const int PST_BISHOP[64] = {
   -20,-10,-10,-10,-10,-10,-10,-20,
   -10,  0,  0,  0,  0,  0,  0,-10,
   -10,  0,  5, 10, 10,  5,  0,-10,
   -10,  5,  5, 10, 10,  5,  5,-10,
   -10,  0, 10, 10, 10, 10,  0,-10,
   -10, 10, 10, 10, 10, 10, 10,-10,
   -10,  5,  0,  0,  0,  0,  5,-10,
   -20,-10,-10,-10,-10,-10,-10,-20
};

static const int PST_ROOK[64] = {
     0,  0,  0,  0,  0,  0,  0,  0,
     5, 10, 10, 10, 10, 10, 10,  5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
    -5,  0,  0,  0,  0,  0,  0, -5,
     0,  0,  0,  5,  5,  0,  0,  0
};

static const int PST_QUEEN[64] = {
   -20,-10,-10, -5, -5,-10,-10,-20,
   -10,  0,  0,  0,  0,  0,  0,-10,
   -10,  0,  5,  5,  5,  5,  0,-10,
    -5,  0,  5,  5,  5,  5,  0, -5,
     0,  0,  5,  5,  5,  5,  0, -5,
   -10,  5,  5,  5,  5,  5,  0,-10,
   -10,  0,  5,  0,  0,  0,  0,-10,
   -20,-10,-10, -5, -5,-10,-10,-20
};

static const int PST_KING[64] = {
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -20,-30,-30,-40,-40,-30,-30,-20,
   -10,-20,-20,-20,-20,-20,-20,-10,
    20, 20,  0,  0,  0,  0, 20, 20,
    20, 30, 10,  0,  0, 10, 30, 20
};

/**
 * @brief Trả về giá trị vật chất chuẩn của một quân cờ tính bằng centipawn.
 * @param p Ký tự quân cờ (không phân biệt hoa/thường).
 * @return 100 (Tốt), 320 (Mã), 330 (Tượng), 500 (Xe), 900 (Hậu), hoặc 0 (Vua/trống).
 */
static int piece_value(char p) {
    switch (tolower((unsigned char)p)) {
    case 'p': return 100;
    case 'n': return 320;
    case 'b': return 330;
    case 'r': return 500;
    case 'q': return 900;
    default:  return 0;
    }
}

/**
 * @brief Tra cứu điểm vị trí từ bảng Piece-Square Table (PST) cho một quân tại ô sq.
 *
 * Dùng phép XOR (sq ^ 56) để lật dọc bàn cờ cho quân Đen: vì mỗi hàng có 8 ô (56 = 0b111000),
 * thao tác này đảo hàng r thành (7 - r) và giữ nguyên cột c mà không cần phép nhân/chia.
 *
 * @param p Ký tự quân cờ (chữ HOA = Trắng, chữ thường = Đen).
 * @param sq Chỉ số ô trên bàn cờ (0..63).
 * @return Điểm thưởng/phạt vị trí (centipawn) theo góc nhìn của phe sở hữu quân.
 */
static int piece_pst(char p, int sq) {
    int idx = isupper((unsigned char)p) ? sq : (sq ^ 56);
    switch (tolower((unsigned char)p)) {
    case 'p': return PST_PAWN[idx];
    case 'n': return PST_KNIGHT[idx];
    case 'b': return PST_BISHOP[idx];
    case 'r': return PST_ROOK[idx];
    case 'q': return PST_QUEEN[idx];
    case 'k': return PST_KING[idx];
    default:  return 0;
    }
}

/**
 * @brief Chuyển chuỗi tên độ khó thành độ sâu tìm kiếm cho AI.
 * @param diff Tên độ khó ("easy", "medium", "hard"); NULL hoặc rỗng mặc định là "medium".
 * @return 1 (easy), 2 (medium), 3 (hard), hoặc 0 nếu không hợp lệ.
 */
int ai_parse_difficulty(const char *diff) {
    if (!diff || !*diff || strcmp(diff, "medium") == 0) return 2;
    if (strcmp(diff, "easy") == 0) return 1;
    if (strcmp(diff, "hard") == 0) return 3;
    return 0;
}

/**
 * @brief Đánh giá tĩnh thế cờ hiện tại bằng tổng (vật chất + PST) của hai phe.
 * @param g Trạng thái bàn cờ cần đánh giá.
 * @return Điểm centipawn theo góc nhìn Trắng (>0: Trắng ưu thế, <0: Đen ưu thế).
 */
int ai_eval(const Chess *g) {
    int score = 0;
    for (int i = 0; i < 64; i++) {
        char p = g->board[i];
        if (p == '.') continue;
        int val = piece_value(p) + piece_pst(p, i);
        score += isupper((unsigned char)p) ? val : -val;
    }
    return score;
}

/**
 * @brief Chấm điểm ưu tiên sắp xếp nước đi theo MVV-LVA (nạn nhân giá trị nhất - quân tấn công rẻ nhất) và phong cấp.
 *
 * Việc duyệt các nước ăn quân lớn bằng quân nhỏ và nước phong cấp trước giúp Alpha-Beta
 * nhanh chóng tìm được cận tốt hơn, tăng mạnh tỷ lệ cắt tỉa nhánh.
 *
 * @param g Trạng thái bàn cờ hiện tại.
 * @param uci Chuỗi nước đi UCI cần chấm điểm.
 * @return Điểm ưu tiên (>0 với nước ăn quân/phong cấp, 0 với nước yên tĩnh).
 */
static int score_move_order(const Chess *g, const char *uci) {
    int from = chess_square(uci);
    int to = chess_square(uci + 2);
    if (from < 0 || to < 0) return 0;

    char attacker = g->board[from];
    char victim = g->board[to];
    int score = 0;

    if (victim != '.') {
        /* Nhân 10 giá trị nạn nhân để ăn quân lớn luôn xếp trên cách chọn quân tấn công. */
        score += 10000 + 10 * piece_value(victim) - piece_value(attacker);
    } else if (tolower((unsigned char)attacker) == 'p' && to == g->ep) {
        /* Bắt tốt qua đường: ô đích trống nhưng thực tế ăn một Tốt (100 cp). */
        score += 10000 + 10 * 100 - 100;
    }
    if (uci[4] != '\0') {
        score += 9000 + piece_value(uci[4]);
    }
    return score;
}

/**
 * @brief Sắp xếp danh sách nước đi giảm dần theo điểm MVV-LVA (dùng selection sort gọn nhẹ cho <=256 nước).
 * @param g Trạng thái bàn cờ hiện tại.
 * @param moves Mảng chuỗi nước đi UCI sẽ được sắp xếp tại chỗ.
 * @param count Số lượng nước đi trong mảng.
 * @param only_noisy_first Nếu khác 0, chỉ dồn và sắp xếp các nước ồn ào (score > 0) lên đầu cho Quiescence.
 * @param noisy_count Con trỏ nhận số lượng nước ồn ào (có thể NULL).
 */
static void sort_moves(const Chess *g, char moves[][6], int count, int only_noisy_first, int *noisy_count) {
    int scores[256];
    int n_noisy = 0;

    for (int i = 0; i < count; i++) {
        scores[i] = score_move_order(g, moves[i]);
        if (only_noisy_first && scores[i] > 0) {
            if (i != n_noisy) {
                char tmp_m[6];
                memcpy(tmp_m, moves[n_noisy], 6);
                memcpy(moves[n_noisy], moves[i], 6);
                memcpy(moves[i], tmp_m, 6);
                int tmp_s = scores[n_noisy];
                scores[n_noisy] = scores[i];
                scores[i] = tmp_s;
            }
            n_noisy++;
        }
    }

    int limit = only_noisy_first ? n_noisy : count;
    for (int i = 0; i < limit; i++) {
        int best = i;
        for (int j = i + 1; j < limit; j++) {
            if (scores[j] > scores[best]) best = j;
        }
        if (best != i) {
            char tmp_m[6];
            memcpy(tmp_m, moves[i], 6);
            memcpy(moves[i], moves[best], 6);
            memcpy(moves[best], tmp_m, 6);
            int tmp_s = scores[i];
            scores[i] = scores[best];
            scores[best] = tmp_s;
        }
    }
    if (noisy_count) *noisy_count = n_noisy;
}

/**
 * @brief Tìm kiếm tĩnh (Quiescence Search) chỉ duyệt các nước ăn quân và phong cấp tại lá.
 *
 * Mục tiêu: tránh hiệu ứng chân trời (horizon effect) khi AI dừng đánh giá đúng lúc
 * giữa một chuỗi đổi quân dang dở. Điểm 'stand_pat' giả định bên đến lượt có thể
 * không cần ăn tiếp nếu thế cờ hiện tại đã đủ tốt (>= beta).
 *
 * @param g Trạng thái bàn cờ hiện tại.
 * @param alpha Cận dưới cửa sổ Alpha-Beta (góc nhìn bên đến lượt).
 * @param beta Cận trên cửa sổ Alpha-Beta (góc nhìn bên đến lượt).
 * @param qply Độ sâu riêng của nhánh Quiescence (giới hạn tối đa 4 ply).
 * @param ply Độ sâu tính từ nút gốc (dùng tính điểm chiếu hết sớm).
 * @param nodes Con trỏ bộ đếm số nút đã duyệt.
 * @return Điểm đánh giá tĩnh ổn định theo góc nhìn bên đang đến lượt.
 */
static int quiescence(const Chess *g, int alpha, int beta, int qply, int ply, int *nodes) {
    (*nodes)++;

    /* Luon uu tien xet chieu het / stalemate truoc khi cat nhanh stand_pat hoac luat 50 nuoc. */
    char moves[256][6];
    int total = chess_legal_moves(g, moves, 256);
    if (total == 0) {
        return chess_in_check(g, g->turn) ? -(AI_MATE_SCORE - ply) : 0;
    }
    if (chess_is_insufficient_material(g) || chess_is_fifty_move_draw(g)) return 0;

    int sign = (g->turn == 0) ? 1 : -1;
    int stand_pat = sign * ai_eval(g);

    if (qply >= 4 || *nodes >= AI_MAX_NODES) return stand_pat;
    /* Stand-pat cutoff: nếu không làm gì đã vượt beta thì đối thủ sẽ không để đi tới nhánh này. */
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;

    int noisy = 0;
    sort_moves(g, moves, total, 1, &noisy);
    for (int i = 0; i < noisy; i++) {
        Chess next = *g;
        if (!chess_move(&next, moves[i], NULL, 0)) continue;
        int score = -quiescence(&next, -beta, -alpha, qply + 1, ply + 1, nodes);
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
        if (*nodes >= AI_MAX_NODES) break;
    }
    return alpha;
}

/**
 * @brief Tìm kiếm Negamax kết hợp cắt tỉa Alpha-Beta (tận dụng tính đối xứng của trò chơi tổng bằng không).
 *
 * Điểm chiếu hết được mã hóa là -(AI_MATE_SCORE - ply) để AI luôn ưu tiên chiếu hết
 * trong ít nước nhất và cố trì hoãn nếu đang ở thế bị chiếu hết.
 *
 * @param g Trạng thái bàn cờ hiện tại.
 * @param depth Độ sâu còn lại cần tìm kiếm.
 * @param ply Độ sâu đã đi từ nút gốc.
 * @param alpha Cận dưới tốt nhất đã đảm bảo cho bên đến lượt.
 * @param beta Cận trên mà đối thủ sẽ cắt nhánh nếu vượt qua.
 * @param use_qsearch Khác 0 để gọi quiescence() tại lá thay vì dừng cứng ở ai_eval().
 * @param nodes Con trỏ bộ đếm số nút đã duyệt.
 * @return Điểm tốt nhất theo góc nhìn bên đang đến lượt.
 */
static int negamax(const Chess *g, int depth, int ply, int alpha, int beta, int use_qsearch, int *nodes) {
    /* Buoc 1: Uu tien chieu het/stalemate truoc hoa 50 nuoc (khop thu tu xu ly tren server). */
    char moves[256][6];
    int count = chess_legal_moves(g, moves, 256);
    if (count == 0) {
        (*nodes)++;
        return chess_in_check(g, g->turn) ? -(AI_MATE_SCORE - ply) : 0;
    }
    if (chess_is_insufficient_material(g) || chess_is_fifty_move_draw(g)) return 0;

    if (depth <= 0 || *nodes >= AI_MAX_NODES) {
        if (use_qsearch && *nodes < AI_MAX_NODES) {
            return quiescence(g, alpha, beta, 0, ply, nodes);
        }
        (*nodes)++;
        int sign = (g->turn == 0) ? 1 : -1;
        return sign * ai_eval(g);
    }

    sort_moves(g, moves, count, 0, NULL);

    int best = -AI_INF_SCORE;
    for (int i = 0; i < count; i++) {
        Chess next = *g;
        if (!chess_move(&next, moves[i], NULL, 0)) continue;
        /* Đảo dấu điểm và hoán đổi cửa sổ (-beta, -alpha) khi chuyển sang lượt đối thủ. */
        int score = -negamax(&next, depth - 1, ply + 1, -beta, -alpha, use_qsearch, nodes);
        if (score > best) best = score;
        if (score > alpha) alpha = score;
        if (alpha >= beta || *nodes >= AI_MAX_NODES) break;
    }
    return best;
}

/**
 * @brief Tìm nước đi tốt nhất ở nút gốc bằng Negamax Alpha-Beta (bật Quiescence khi depth >= 2).
 * @param g Trạng thái bàn cờ hiện tại.
 * @param depth Độ sâu yêu cầu (tự kẹp vào khoảng 1..4).
 * @param out_uci Bộ đệm nhận chuỗi nước đi UCI tốt nhất (ít nhất 6 byte).
 * @param out_eval_cp Con trỏ nhận điểm đánh giá quy chiếu về góc nhìn Trắng (có thể NULL).
 * @return 1 nếu tìm được nước đi hợp lệ, 0 nếu hết nước (chiếu hết hoặc hòa pat).
 */
int ai_best_move(const Chess *g, int depth, char out_uci[6], int *out_eval_cp) {
    char moves[256][6];
    int count = chess_legal_moves(g, moves, 256);
    if (count <= 0) {
        out_uci[0] = '\0';
        if (out_eval_cp) {
            *out_eval_cp = chess_in_check(g, g->turn)
                ? ((g->turn == 0) ? -AI_MATE_SCORE : AI_MATE_SCORE)
                : 0;
        }
        return 0;
    }

    int d = depth;
    if (d < 1) d = 1;
    if (d > 4) d = 4;
    int use_qsearch = (d >= 2);

    sort_moves(g, moves, count, 0, NULL);

    int best_idx = 0;
    int best_score = -AI_INF_SCORE;
    int alpha = -AI_INF_SCORE;
    int beta = AI_INF_SCORE;
    int nodes = 0;

    for (int i = 0; i < count; i++) {
        Chess next = *g;
        if (!chess_move(&next, moves[i], NULL, 0)) continue;
        int score = -negamax(&next, d - 1, 1, -beta, -alpha, use_qsearch, &nodes);
        if (score > best_score) {
            best_score = score;
            best_idx = i;
        }
        if (score > alpha) alpha = score;
        if (nodes >= AI_MAX_NODES) break;
    }

    memcpy(out_uci, moves[best_idx], 6);
    if (out_eval_cp) {
        /* Quy chiếu điểm từ góc nhìn Negamax (bên đến lượt) về góc nhìn Trắng (>0 là Trắng ưu thế). */
        *out_eval_cp = (g->turn == 0) ? best_score : -best_score;
    }
    return 1;
}
