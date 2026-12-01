/*
 * ai.c - Khung cai dat AI co vua (Viet phu trach)
 *
 * Huong dan trien khai:
 *   - Dung chess_legal_moves() va chess_move() tren ban sao de sinh nhanh tim kiem.
 *   - Mo rong bang Alpha-Beta pruning + sap xep nuoc an quan (MVV-LVA) + bang vi tri PST.
 */

#include "ai.h"
#include <ctype.h>
#include <string.h>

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

int ai_eval(const Chess *g) {
    int score = 0;
    for (int i = 0; i < 64; i++) {
        char p = g->board[i];
        int val = piece_value(p);
        if (val == 0) continue;
        score += isupper((unsigned char)p) ? val : -val;
    }
    return score;
}

int ai_best_move(const Chess *g, int depth, char out_uci[6], int *out_eval_cp) {
    /* TODO(Viet): Thay bang Minimax + cat tia Alpha-Beta o do sau 'depth'. */
    (void)depth;
    char moves[256][6];
    int count = chess_legal_moves(g, moves, 256);
    if (count <= 0) {
        out_uci[0] = '\0';
        if (out_eval_cp) *out_eval_cp = ai_eval(g);
        return 0;
    }

    int best_idx = 0;
    int best_score = (g->turn == 0) ? -1000000 : 1000000;
    for (int i = 0; i < count; i++) {
        Chess next = *g;
        if (!chess_move(&next, moves[i], NULL, 0)) continue;
        int score = ai_eval(&next);
        if ((g->turn == 0 && score > best_score) || (g->turn == 1 && score < best_score)) {
            best_score = score;
            best_idx = i;
        }
    }

    memcpy(out_uci, moves[best_idx], 6);
    if (out_eval_cp) *out_eval_cp = best_score;
    return 1;
}
