/*
 * ai.c - Bo may AI co vua dung Minimax + Alpha-Beta, MVV-LVA va Piece-Square Tables (Viet phu trach)
 *
 * Luong xu ly:
 *   - ai_eval(): ket hop gia tri chat quan va bang vi tri PST (board[0]=a8 .. board[63]=h1).
 *   - order_moves(): sap xep nuoc an quan (MVV-LVA) va phong cap de tang toc cat tia Alpha-Beta.
 *   - negamax() + quiescence(): tim kiem co cat tia Alpha-Beta, uu tien chieu het nhanh (30000 - ply).
 */

#include "ai.h"
#include <ctype.h>
#include <string.h>

#define AI_MATE_SCORE 30000
#define AI_INF_SCORE  100000
#define AI_MAX_NODES  200000

/* Bang vi tri cho quan Trang (hang 8 -> hang 1); quan Den doi xung doc bang chi so (sq ^ 56). */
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

int ai_parse_difficulty(const char *diff) {
    if (!diff || !*diff || strcmp(diff, "medium") == 0) return 2;
    if (strcmp(diff, "easy") == 0) return 1;
    if (strcmp(diff, "hard") == 0) return 3;
    return 0;
}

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

/* Cham diem uu tien cho nuoc di theo MVV-LVA + phong cap de tang hieu qua cat tia. */
static int score_move_order(const Chess *g, const char *uci) {
    int from = chess_square(uci);
    int to = chess_square(uci + 2);
    if (from < 0 || to < 0) return 0;

    char attacker = g->board[from];
    char victim = g->board[to];
    int score = 0;

    if (victim != '.') {
        score += 10000 + 10 * piece_value(victim) - piece_value(attacker);
    } else if (tolower((unsigned char)attacker) == 'p' && to == g->ep) {
        score += 10000 + 10 * 100 - 100;
    }
    if (uci[4] != '\0') {
        score += 9000 + piece_value(uci[4]);
    }
    return score;
}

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

static int quiescence(const Chess *g, int alpha, int beta, int qply, int ply, int *nodes) {
    (*nodes)++;
    int sign = (g->turn == 0) ? 1 : -1;
    int stand_pat = sign * ai_eval(g);

    if (qply >= 4 || *nodes >= AI_MAX_NODES) return stand_pat;
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;

    char moves[256][6];
    int total = chess_legal_moves(g, moves, 256);
    if (total == 0) {
        return chess_in_check(g, g->turn) ? -(AI_MATE_SCORE - ply) : 0;
    }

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

static int negamax(const Chess *g, int depth, int ply, int alpha, int beta, int use_qsearch, int *nodes) {
    if (chess_is_insufficient_material(g) || chess_is_fifty_move_draw(g)) return 0;

    if (depth <= 0 || *nodes >= AI_MAX_NODES) {
        if (use_qsearch && *nodes < AI_MAX_NODES) {
            return quiescence(g, alpha, beta, 0, ply, nodes);
        }
        (*nodes)++;
        int sign = (g->turn == 0) ? 1 : -1;
        return sign * ai_eval(g);
    }

    char moves[256][6];
    int count = chess_legal_moves(g, moves, 256);
    if (count == 0) {
        (*nodes)++;
        return chess_in_check(g, g->turn) ? -(AI_MATE_SCORE - ply) : 0;
    }

    sort_moves(g, moves, count, 0, NULL);

    int best = -AI_INF_SCORE;
    for (int i = 0; i < count; i++) {
        Chess next = *g;
        if (!chess_move(&next, moves[i], NULL, 0)) continue;
        int score = -negamax(&next, depth - 1, ply + 1, -beta, -alpha, use_qsearch, nodes);
        if (score > best) best = score;
        if (score > alpha) alpha = score;
        if (alpha >= beta || *nodes >= AI_MAX_NODES) break;
    }
    return best;
}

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
        /* Quy chieu diem tu goc nhin Negamax ve goc nhin Trang (>0 la Trang uu the). */
        *out_eval_cp = (g->turn == 0) ? best_score : -best_score;
    }
    return 1;
}
