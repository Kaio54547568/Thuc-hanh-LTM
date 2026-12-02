/*
 * chess.c - Cai dat luat co vua chuan FIDE phia server
 *
 * Chuc nang: kiem tra duong di cua 6 loai quan, an toan cua Vua, cac luat dac biet
 *            (nhap thanh, bat tot qua duong, phong cap), chieu het, stalemate,
 *            luat hoa (50 nuoc, thieu luc luong, khoa lap 3 lan), nhap/xuat FEN.
 */

#include "chess.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Xac dinh phe cua mot quan co: 0 = Trang, 1 = Den, -1 = o trong. */
static int piece_side(char p) {
    if (p == '.') return -1;
    return islower((unsigned char)p) ? 1 : 0;
}

static int fail(char *e, unsigned n, const char *s) {
    if (e && n > 0) snprintf(e, n, "%s", s);
    return 0;
}

void chess_init(Chess *g) {
    memcpy(g->board, "rnbqkbnrpppppppp................................PPPPPPPPRNBQKBNR", 64);
    g->turn = 0;
    g->castling = 15; /* KQkq */
    g->ep = -1;
    g->halfmove = 0;
    g->fullmove = 1;
}

int chess_square(const char *s) {
    if (!s || s[0] < 'a' || s[0] > 'h' || s[1] < '1' || s[1] > '8') return -1;
    return ('8' - s[1]) * 8 + (s[0] - 'a');
}

/* Kiem tra doan thang noi giua o a va o b co bi quan nao chan o giua khong. */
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

/* Kiem tra o target co dang bi quan nao cua phe 'by' tan cong hay khong. */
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

int chess_in_check(const Chess *g, int who) {
    char king = who ? 'k' : 'K';
    for (int i = 0; i < 64; i++) {
        if (g->board[i] == king) return attacked(g, i, 1 - who);
    }
    return 1;
}

/* Thu ap dung nuoc di (a -> b) tren ban sao; chi cap nhat *g khi nuoc di hoan toan hop le. */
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

    /* Buoc 1: Kiem tra quan di thuoc phe den luot va khong an quan minh hay Vua doi phuong. */
    if (piece_side(p) != who) return fail(e, n, "Not your piece or turn");
    if (piece_side(captured) == who || tolower((unsigned char)captured) == 'k') {
        return fail(e, n, "Invalid destination");
    }

    /* Buoc 2: Kiem tra hinh hoc nuoc di va cac luat dac biet theo tung loai quan. */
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
        /* Nhap thanh: Vua di 2 o ngang, chua mat quyen, duong trong, khong bi chieu qua o trung gian. */
        if (a == (who ? 4 : 60) && dr == 0 && ac == 2) {
            int right = who ? (dc > 0 ? 4 : 8) : (dc > 0 ? 1 : 2);
            int rook = dc > 0 ? a + 3 : a - 4;
            int step = dc > 0 ? 1 : -1;
            if ((g->castling & (unsigned)right) && g->board[rook] == (who ? 'r' : 'R') &&
                clear_path(g, a, rook) && !chess_in_check(g, who)) {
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

    /* Buoc 3: Thuc hien thu tren ban sao 'next' va dam bao Vua minh khong bi chieu. */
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

    /* Buoc 4: Cap nhat quyen nhap thanh, o en passant, bo dem 50 nuoc va luot di. */
    if (kind == 'k') next.castling &= who ? ~12u : ~3u;
    const int rook_squares[4] = {63, 56, 7, 0}; /* h1, a1, h8, a8 */
    for (int i = 0; i < 4; i++) {
        if (a == rook_squares[i] || b == rook_squares[i]) next.castling &= ~(1u << i);
    }
    next.ep = (kind == 'p' && ar == 2) ? (a + b) / 2 : -1;
    next.halfmove = (kind == 'p' || captured != '.' || capture_ep) ? 0 : g->halfmove + 1;
    next.fullmove = g->fullmove + who;
    next.turn = 1 - who;

    *g = next;
    return 1;
}

int chess_move(Chess *g, const char *uci, char *e, unsigned n) {
    if (!uci || (strlen(uci) != 4 && strlen(uci) != 5)) {
        return fail(e, n, "Use UCI, e.g. e2e4 or e7e8q");
    }
    return apply(g, chess_square(uci), chess_square(uci + 2), uci[4], e, n);
}

int chess_has_moves(const Chess *g) {
    for (int a = 0; a < 64; a++) {
        if (piece_side(g->board[a]) != g->turn) continue;
        for (int b = 0; b < 64; b++) {
            Chess copy = *g;
            char promo = (tolower((unsigned char)g->board[a]) == 'p' && (b / 8 == 0 || b / 8 == 7)) ? 'q' : 0;
            if (apply(&copy, a, b, promo, NULL, 0)) return 1;
        }
    }
    return 0;
}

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

void chess_position_key(const Chess *g, char out[96]) {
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
    if (g->ep < 0) {
        *p++ = '-';
    } else {
        *p++ = (char)('a' + g->ep % 8);
        *p++ = (char)('8' - g->ep / 8);
    }
    *p = '\0';
}

void chess_fen(const Chess *g, char out[128]) {
    char key[96];
    chess_position_key(g, key);
    snprintf(out, 128, "%s %d %d", key, g->halfmove, g->fullmove);
}

int chess_from_fen(Chess *g, const char *fen, char *error, unsigned error_size) {
    if (!g || !fen || !*fen) return fail(error, error_size, "Empty FEN");

    Chess parsed;
    memset(parsed.board, '.', 64);
    parsed.turn = 0;
    parsed.castling = 0;
    parsed.ep = -1;
    parsed.halfmove = 0;
    parsed.fullmove = 1;

    /* Buoc 1: Doc va kiem tra 8 hang x 8 cot cua truong vi tri quan co. */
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

    /* Buoc 2: Doc luot di ('w' hoac 'b'). */
    while (*p == ' ') p++;
    if (*p == 'w') parsed.turn = 0;
    else if (*p == 'b') parsed.turn = 1;
    else return fail(error, error_size, "Invalid FEN turn");
    p++;
    if (*p != ' ') return fail(error, error_size, "Missing FEN castling field");

    /* Buoc 3: Doc quyen nhap thanh ('-' hoac to hop KQkq). */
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

    /* Buoc 4: Doc o bat tot qua duong ('-' hoac o hang 3/6). */
    while (*p == ' ') p++;
    if (*p == '-') {
        p++;
    } else {
        int sq = chess_square(p);
        if (sq < 0 || (sq / 8 != 2 && sq / 8 != 5)) {
            return fail(error, error_size, "Invalid FEN en passant square");
        }
        parsed.ep = sq;
        p += 2;
    }

    /* Buoc 5: Doc tuy chon halfmove va fullmove (neu co). */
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

    /* Buoc 6: Kiem tra hop le logic co vua: ben vua di xong khong duoc de Vua bi chieu. */
    if (chess_in_check(&parsed, 1 - parsed.turn)) {
        return fail(error, error_size, "Opponent king cannot already be in check");
    }

    *g = parsed;
    return 1;
}

int chess_is_fifty_move_draw(const Chess *g) {
    return g->halfmove >= 100;
}

int chess_is_insufficient_material(const Chess *g) {
    int knights = 0;
    int white_bishops = 0, black_bishops = 0;
    int bishop_color = -1;

    for (int i = 0; i < 64; i++) {
        char p = g->board[i];
        char k = (char)tolower((unsigned char)p);
        if (p == '.' || k == 'k') continue;
        /* Chi can con Tot, Xe hoac Hau la van co kha nang chieu het. */
        if (k == 'p' || k == 'r' || k == 'q') return 0;
        if (k == 'n') {
            knights++;
        } else if (k == 'b') {
            int color = (i / 8 + i % 8) & 1;
            if (bishop_color < 0) bishop_color = color;
            else if (bishop_color != color) return 0; /* Hai Tuong khac mau o van co the phoi hop chieu het */
            if (p == 'B') white_bishops++;
            else black_bishops++;
        }
    }

    int total_bishops = white_bishops + black_bishops;
    if (knights == 0 && total_bishops == 0) return 1; /* K vs K */
    if (knights == 1 && total_bishops == 0) return 1; /* K+N vs K */
    if (knights == 0 && total_bishops == 1) return 1; /* K+B vs K */
    if (knights == 0 && white_bishops == 1 && black_bishops == 1) return 1; /* K+B vs K+B cung mau o */
    return 0;
}

int chess_move_san(const Chess *before, const char *uci, char out[16]) {
    if (!before || !uci || !out) return 0;

    Chess after = *before;
    if (!chess_move(&after, uci, NULL, 0)) return 0;

    int from = chess_square(uci);
    int to = chess_square(uci + 2);
    char piece = before->board[from];
    char kind = (char)tolower((unsigned char)piece);
    char promo = uci[4];

    /* Xac dinh hau to chieu ('+') hoac chieu het ('#') sau nuoc di. */
    char check_suffix = '\0';
    if (chess_in_check(&after, after.turn)) {
        check_suffix = chess_has_moves(&after) ? '+' : '#';
    }

    char *w = out;
    int capture = (before->board[to] != '.') ||
                  (kind == 'p' && to == before->ep && abs(to % 8 - from % 8) == 1);

    /* Buoc 1: Truong hop nhap thanh gan/xa. */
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

    /* Buoc 2: Nuoc di cua Tot (an quan ghi cot xuat phat, phong cap ghi '=Q/R/B/N'). */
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

    /* Buoc 3: Nuoc di cua quan N/B/R/Q/K va xu ly trung ten quan cung den o dich. */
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
