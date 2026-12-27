/*
 * rating.c - Cai dat cong thuc tinh diem Elo chuan (Viet phu trach)
 */

#include "rating.h"
#include <math.h>

double rating_expected_score(int elo_a, int elo_b) {
    return 1.0 / (1.0 + pow(10.0, (double)(elo_b - elo_a) / 400.0));
}

void rating_calc_elo(int elo_white, int elo_black, double white_score, int k_factor,
                     int *new_white, int *new_black) {
    int k = (k_factor > 0) ? k_factor : 32;
    double exp_w = rating_expected_score(elo_white, elo_black);
    double exp_b = 1.0 - exp_w;

    int next_w = (int)llround((double)elo_white + (double)k * (white_score - exp_w));
    int next_b = (int)llround((double)elo_black + (double)k * ((1.0 - white_score) - exp_b));

    if (next_w < ELO_FLOOR) next_w = ELO_FLOOR;
    if (next_b < ELO_FLOOR) next_b = ELO_FLOOR;

    if (new_white) *new_white = next_w;
    if (new_black) *new_black = next_b;
}

int rating_k_factor(int elo) {
    if (elo >= 2000) return 16;
    if (elo >= 1600) return 24;
    return 32;
}

void rating_calc_elo_dynamic(int elo_white, int elo_black, double white_score,
                             int *new_white, int *new_black) {
    int kw = rating_k_factor(elo_white);
    int kb = rating_k_factor(elo_black);
    double exp_w = rating_expected_score(elo_white, elo_black);
    double exp_b = 1.0 - exp_w;

    int next_w = (int)llround((double)elo_white + (double)kw * (white_score - exp_w));
    int next_b = (int)llround((double)elo_black + (double)kb * ((1.0 - white_score) - exp_b));

    if (next_w < ELO_FLOOR) next_w = ELO_FLOOR;
    if (next_b < ELO_FLOOR) next_b = ELO_FLOOR;

    if (new_white) *new_white = next_w;
    if (new_black) *new_black = next_b;
}

const char *rating_tier_name(int elo) {
    if (elo >= 1700) return "master";
    if (elo >= 1500) return "platinum";
    if (elo >= 1300) return "gold";
    if (elo >= 1100) return "silver";
    return "bronze";
}

int rating_match_window(int wait_sec) {
    if (wait_sec < 0) wait_sec = 0;
    int range = 100 + 50 * (wait_sec / 5);
    return (range > 400) ? 400 : range;
}
