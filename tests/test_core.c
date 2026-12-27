/*
 * test_core.c - Bo kiem thu don vi (Unit Test) doc lap cho mang, framing, luat co va SQLite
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

static int checks;

#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

static int move(Chess *g, const char *s) {
    char why[100];
    return chess_move(g, s, why, sizeof(why));
}

static void empty(Chess *g) {
    memset(g->board, '.', 64);
    g->turn = 0;
    g->castling = 0;
    g->ep = -1;
    g->halfmove = 0;
    g->fullmove = 1;
}

static void put(Chess *g, const char *square, char piece) {
    g->board[chess_square(square)] = piece;
}

static unsigned long perft(const Chess *g, int depth) {
    if (!depth) return 1;
    unsigned long count = 0;
    for (int a = 0; a < 64; a++) {
        for (int b = 0; b < 64; b++) {
            char uci[6] = {
                (char)('a' + a % 8),
                (char)('8' - a / 8),
                (char)('a' + b % 8),
                (char)('8' - b / 8),
                0,
                0
            };
            int promotion = (g->board[a] == 'P' || g->board[a] == 'p') && (b / 8 == 0 || b / 8 == 7);
            for (int p = 0; p < (promotion ? 4 : 1); p++) {
                Chess next = *g;
                uci[4] = promotion ? "qrbn"[p] : 0;
                if (move(&next, uci)) count += perft(&next, depth - 1);
            }
        }
    }
    return count;
}

static void test_rules_and_draws(void) {
    Chess g;
    chess_init(&g);
    char fen[128];
    chess_fen(&g, fen);
    CHECK(!strcmp(fen, "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"));
    CHECK(perft(&g, 1) == 20);
    CHECK(perft(&g, 2) == 400);
    CHECK(perft(&g, 3) == 8902);

    Chess original = g;
    CHECK(!move(&g, "e2e5"));
    CHECK(!memcmp(&g, &original, sizeof(g)));
    CHECK(!move(&g, "a7a6"));
    CHECK(!move(&g, "a1a8"));
    CHECK(!move(&g, "e2e4q"));
    CHECK(!move(&g, "xx"));

    CHECK(move(&g, "e2e4"));
    CHECK(!move(&g, "d2d4"));
    CHECK(move(&g, "a7a6"));
    CHECK(move(&g, "e4e5"));
    CHECK(move(&g, "d7d5"));
    CHECK(move(&g, "e5d6"));
    CHECK(g.board[chess_square("d5")] == '.');
    CHECK(g.board[chess_square("d6")] == 'P');

    /* Fool's mate */
    chess_init(&g);
    CHECK(move(&g, "f2f3"));
    CHECK(move(&g, "e7e5"));
    CHECK(move(&g, "g2g4"));
    CHECK(move(&g, "d8h4"));
    CHECK(chess_in_check(&g, 0));
    CHECK(!chess_has_moves(&g));

    /* Nhap thanh va nhap thanh qua o bi chieu */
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

    /* Quan bi ghim */
    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "e2", 'R');
    put(&g, "a8", 'k');
    put(&g, "e8", 'r');
    CHECK(!move(&g, "e2f2"));

    /* Phong cap bat buoc */
    empty(&g);
    put(&g, "a1", 'K');
    put(&g, "h8", 'k');
    put(&g, "e7", 'P');
    CHECK(!move(&g, "e7e8"));
    CHECK(move(&g, "e7e8n"));
    CHECK(g.board[4] == 'N');

    /* En passant lam ho Vua khong hop le */
    empty(&g);
    put(&g, "e5", 'K');
    put(&g, "f5", 'P');
    put(&g, "g5", 'p');
    put(&g, "h5", 'r');
    put(&g, "a8", 'k');
    g.ep = chess_square("g6");
    CHECK(!move(&g, "f5g6"));

    /* Stalemate */
    empty(&g);
    put(&g, "c6", 'K');
    put(&g, "b6", 'Q');
    put(&g, "a8", 'k');
    g.turn = 1;
    CHECK(!chess_in_check(&g, 1));
    CHECK(!chess_has_moves(&g));

    /* Hai Vua khong duoc ap sat hay an nhau */
    empty(&g);
    put(&g, "e1", 'K');
    put(&g, "e3", 'k');
    CHECK(!move(&g, "e1e2"));

    empty(&g);
    put(&g, "a1", 'K');
    put(&g, "e1", 'R');
    put(&g, "e8", 'k');
    CHECK(!move(&g, "e1e8"));

    /* Kiem tra chess_legal_moves o vi tri xuat phat = 20 nuoc */
    chess_init(&g);
    char legal[256][6];
    CHECK(chess_legal_moves(&g, legal, 256) == 20);

    /* Kiem tra chess_from_fen hop le va phi logic */
    char err[100];
    Chess custom;
    const char *mate1 = "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 12 30";
    CHECK(chess_from_fen(&custom, mate1, err, sizeof(err)));
    chess_fen(&custom, fen);
    CHECK(!strcmp(fen, mate1));
    CHECK(move(&custom, "e1e8"));
    CHECK(chess_in_check(&custom, 1) && !chess_has_moves(&custom));

    /* FEN sai: thieu Vua, tot o hang 8, Vua doi phuong bi chieu san */
    CHECK(!chess_from_fen(&custom, "8/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_from_fen(&custom, "4k2P/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_from_fen(&custom, "4k3/8/8/8/8/8/8/4R1K1 w - - 0 1", err, sizeof(err)));

    /* Luat hoa 50 nuoc */
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/R7/4K3 w - - 100 60", err, sizeof(err)));
    CHECK(chess_is_fifty_move_draw(&custom));

    /* Hoa do thieu luc luong (K vs K, K+N vs K, K+B vs K+B cung mau o) */
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom));
    CHECK(chess_from_fen(&custom, "4k3/8/8/8/8/8/5N2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom));
    CHECK(chess_from_fen(&custom, "4k3/8/5b2/8/8/8/5B2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(chess_is_insufficient_material(&custom)); /* f6 va f2 cung mau o trang */
    CHECK(chess_from_fen(&custom, "4k3/8/4b3/8/8/8/5B2/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(!chess_is_insufficient_material(&custom)); /* e6 va f2 khac mau o */

    /* Kiem tra sinh SAN: nhap thanh, bat tot qua duong, phong cap, trung ten quan, chieu het */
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

static void test_framing_and_udp(void) {
    Stream s = {0}, wire = {0};
    cJSON *j = message("PING"), *parsed = NULL;
    cJSON_AddStringToObject(j, "request_id", "1");
    CHECK(stream_queue(&wire, j) == 0);
    cJSON_Delete(j);

    for (size_t i = 0; i < wire.size; i++) {
        CHECK(stream_feed(&s, wire.data + i, 1) == 0);
        int rc = stream_next(&s, &parsed);
        CHECK(rc == (i == wire.size - 1 ? 1 : 0));
    }
    CHECK(!strcmp(json_string(parsed, "type"), "PING"));
    cJSON_Delete(parsed);
    CHECK(s.size == 0);

    CHECK(stream_feed(&s, wire.data, wire.size) == 0);
    CHECK(stream_feed(&s, wire.data, wire.size) == 0);
    CHECK(stream_next(&s, &parsed) == 1);
    cJSON_Delete(parsed);
    CHECK(stream_next(&s, &parsed) == 1);
    cJSON_Delete(parsed);
    CHECK(s.size == 0);

    uint32_t bad = htonl(FRAME_MAX + 1);
    stream_feed(&s, &bad, 4);
    CHECK(stream_next(&s, &parsed) == -1);

    s.size = 0;
    bad = htonl(2);
    stream_feed(&s, &bad, 4);
    stream_feed(&s, "[]", 2);
    CHECK(stream_next(&s, &parsed) == -1);

    s.size = 0;
    bad = htonl(4);
    stream_feed(&s, &bad, 4);
    stream_feed(&s, "{}\0x", 4);
    CHECK(stream_next(&s, &parsed) == -1);

    s.size = 0;
    CHECK(stream_feed(&s, "", STREAM_CAP + 1) == -1);

    /* Kiem tra phan giai dia chi va gui/nhan datagram UDP loopback */
    CHECK(net_init() == 0);
    struct sockaddr_in dst;
    CHECK(net_resolve_ipv4(&dst, "localhost", 5555) == 0);
    CHECK(net_resolve_ipv4(&dst, "", 5555) == -1);

    socket_t srv = net_udp_bind("127.0.0.1", 0);
    socket_t cli = net_udp_open();
    CHECK(srv != NET_INVALID && cli != NET_INVALID);

    struct sockaddr_in bound;
#ifdef _WIN32
    int blen = sizeof(bound);
#else
    socklen_t blen = sizeof(bound);
#endif
    CHECK(getsockname(srv, (struct sockaddr *)&bound, &blen) == 0);
    CHECK(net_udp_sendto(cli, "UDP_OK", 6, &bound) == 6);

    net_pollfd p = {0};
    p.fd = srv;
    p.events = POLLIN;
    CHECK(net_poll(&p, 1, 500) == 1);
    char buf[16] = {0};
    struct sockaddr_in from;
    CHECK(net_udp_recvfrom(srv, buf, sizeof(buf) - 1, &from) == 6);
    CHECK(!strcmp(buf, "UDP_OK"));
    net_close(cli);
    net_close(srv);
}

static void test_storage(void) {
    Storage s;
    CHECK(storage_open(&s, ":memory:"));

    /* Tao tai khoan, tim kiem va chong trung username */
    int u1 = storage_create_user(&s, "Viet", "hash_v", 1200);
    int u2 = storage_create_user(&s, "Khanh", "hash_k", 1250);
    CHECK(u1 > 0 && u2 > 0);
    CHECK(storage_create_user(&s, "Viet", "dup", 1200) == 0);

    StorageUser user;
    CHECK(storage_find_user(&s, "Viet", &user));
    CHECK(user.id == u1 && user.elo == 1200 && !strcmp(user.password_hash, "hash_v"));

    /* Luu van dau, rollback khi duplicate ply hoac van da ket thuc */
    int id = storage_start_ex(&s, u1, u2, "Viet", "Khanh", "pvp", "5+0", 1200, 1250, "start");
    CHECK(id > 0);
    CHECK(storage_move(&s, id, 1, "e2e4", "after_e4", NULL, NULL));
    CHECK(!storage_move(&s, id, 1, "d2d4", "bad", NULL, NULL));

    sqlite3_stmt *q = NULL;
    CHECK(sqlite3_prepare_v2(s.db, "SELECT current_fen FROM games WHERE id=?", -1, &q, NULL) == SQLITE_OK);
    sqlite3_bind_int(q, 1, id);
    CHECK(sqlite3_step(q) == SQLITE_ROW);
    CHECK(!strcmp((const char *)sqlite3_column_text(q, 0), "after_e4"));
    sqlite3_finalize(q);

    CHECK(storage_move(&s, id, 2, "e7e5", "after_e5", "1-0", "checkmate"));
    CHECK(!storage_finish(&s, id, "0-1", "resign"));
    CHECK(!storage_move(&s, id, 3, "g1f3", "invalid", NULL, NULL));

    CHECK(sqlite3_prepare_v2(s.db, "SELECT count(*) FROM moves WHERE game_id=?", -1, &q, NULL) == SQLITE_OK);
    sqlite3_bind_int(q, 1, id);
    CHECK(sqlite3_step(q) == SQLITE_ROW);
    CHECK(sqlite3_column_int(q, 0) == 2);
    sqlite3_finalize(q);

    /* Cap nhat Elo + truy van leaderboard, lich su van va replay nuoc di */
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

    int tid = storage_tournament_create(&s, "Weekend Cup", 4, "3+2");
    CHECK(tid > 0);
    CHECK(storage_game_set_tournament(&s, id, tid));
    CHECK(storage_tournament_save_match(&s, tid, 1, 0, u1, u2, id, 0, "playing"));
    CHECK(storage_tournament_save_match(&s, tid, 1, 0, u1, u2, id, u1, "done"));
    CHECK(storage_tournament_finish(&s, tid, u1, "finished"));

    storage_close(&s);
}

static void test_ai_and_rating(void) {
    /* Kiem tra cong thuc Elo can bang, truong hop lech trinh do va nguong san ELO_FLOOR */
    int nw = 0, nb = 0;
    rating_calc_elo(1200, 1200, 1.0, 32, &nw, &nb);
    CHECK(nw == 1216 && nb == 1184);
    rating_calc_elo(1200, 1200, 0.5, 32, &nw, &nb);
    CHECK(nw == 1200 && nb == 1200);
    rating_calc_elo(1000, 1400, 1.0, 32, &nw, &nb);
    CHECK(nw > 1025 && nb < 1375);
    rating_calc_elo(105, 1600, 0.0, 32, &nw, &nb);
    CHECK(nw >= ELO_FLOOR);

    /* Kiem tra K-factor dong va bac hang Rank theo Elo */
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

    /* Kiem tra bien do Elo mo rong theo thoi gian cho ghep tran */
    CHECK(rating_match_window(0) == 100);
    CHECK(rating_match_window(5) == 150);
    CHECK(rating_match_window(15) == 250);
    CHECK(rating_match_window(30) == 400);
    CHECK(rating_match_window(60) == 400);

    /* Kiem tra AI parser do kho, chieu het 1 nuoc, chieu het 2 nuoc, bat quan va ne mat hau */
    CHECK(ai_parse_difficulty("easy") == 1);
    CHECK(ai_parse_difficulty("medium") == 2);
    CHECK(ai_parse_difficulty("") == 2);
    CHECK(ai_parse_difficulty("hard") == 3);
    CHECK(ai_parse_difficulty("impossible") == 0);

    Chess g;
    char err[100], uci[6];
    int eval_cp = 0;
    CHECK(chess_from_fen(&g, "4k3/8/8/3q4/8/8/3Q4/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 1, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "d2d5") && eval_cp > 500);

    /* Chieu het 1 nuoc: Re8# */
    CHECK(chess_from_fen(&g, "6k1/5ppp/8/8/8/8/8/4R1K1 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 2, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "e1e8") && eval_cp > 29000);

    /* Chieu het 2 nuoc bat buoc: 1. Qe8+ Rxe8 2. Rxe8# */
    CHECK(chess_from_fen(&g, "3r2k1/5ppp/8/8/8/8/4Q1PP/4R1K1 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 3, uci, &eval_cp) == 1);
    CHECK(!strcmp(uci, "e2e8") && eval_cp > 29000);

    /* Khong lay Hau an tot co Ma bao ve (c3d5 -> Nxd5) */
    CHECK(chess_from_fen(&g, "4k3/8/5n2/3p4/8/2Q5/8/4K3 w - - 0 1", err, sizeof(err)));
    CHECK(ai_best_move(&g, 2, uci, &eval_cp) == 1);
    CHECK(strcmp(uci, "c3d5") != 0);
}

static void test_clock(void) {
    int timed = -1;
    int64_t base_ms = -1, inc_ms = -1;

    CHECK(clock_now_ms() > 0);
    CHECK(clock_parse_control("untimed", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 0 && base_ms == 0 && inc_ms == 0);

    CHECK(clock_parse_control("", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 0);

    CHECK(clock_parse_control("3+2", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 180000 && inc_ms == 2000);

    CHECK(clock_parse_control("10", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 600000 && inc_ms == 0);

    CHECK(clock_parse_control("sec:2+1", &timed, &base_ms, &inc_ms) == 1);
    CHECK(timed == 1 && base_ms == 2000 && inc_ms == 1000);

    CHECK(clock_parse_control("0+0", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("abc", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("sec:0+1", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_parse_control("3+2x", &timed, &base_ms, &inc_ms) == 0);
    CHECK(clock_epoch_ms() > 1700000000000LL);
}

static void test_crypto(void) {
    char tok1[65], tok2[65];
    CHECK(crypto_random_hex(tok1, 32) == 1);
    CHECK(crypto_random_hex(tok2, 32) == 1);
    CHECK(strlen(tok1) == 64 && strlen(tok2) == 64 && strcmp(tok1, tok2) != 0);

    char h1[CRYPTO_HASH_MAX], h2[CRYPTO_HASH_MAX];
    CHECK(crypto_hash_password("secret123", h1, sizeof(h1)) == 1);
    CHECK(crypto_hash_password("secret123", h2, sizeof(h2)) == 1);
    CHECK(strncmp(h1, "pbkdf2$100000$", 14) == 0);
    CHECK(strcmp(h1, h2) != 0); /* Salt ngau nhien moi lan bam */

    CHECK(crypto_verify_password("secret123", h1) == 1);
    CHECK(crypto_verify_password("wrong_pass", h1) == 0);
    CHECK(crypto_verify_password("secret123", "invalid_format") == 0);
    CHECK(crypto_hash_password("", h1, sizeof(h1)) == 0);
}

int main(void) {
    test_rules_and_draws();
    test_framing_and_udp();
    test_storage();
    test_ai_and_rating();
    test_clock();
    test_crypto();
    printf("PASS %d checks (rules + draws + FEN + perft + UDP/DNS + framing + SQLite + AI/Elo + clock + crypto)\n", checks);
    return 0;
}
