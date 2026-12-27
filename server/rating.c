/*
 * rating.c - Cài đặt công thức Elo, hệ số K động, phân bậc Rank và cửa sổ ghép trận
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: tính toán biến động điểm Elo theo công thức chuẩn Arpad Elo,
 *                  phân tầng K động (32/24/16), ánh xạ 5 bậc hạng (bronze -> master)
 *                  và tính cửa sổ ghép trận tự động mở rộng dần từ 100 lên 400 điểm.
 * Luồng xử lý chính: thuần toán học (-lm), không phụ thuộc socket hay DB để
 *                    dễ dàng unit test độc lập.
 */

#include "rating.h"
#include <math.h>

/**
 * @brief Tính xác suất thắng kỳ vọng của người chơi A trước đối thủ B theo công thức Elo.
 *
 * Công thức: E_A = 1 / (1 + 10^((R_B - R_A) / 400)).
 * Khi chênh lệch bằng 0 thì E_A = 0.5; khi A hơn B 400 điểm thì E_A xấp xỉ 0.909.
 *
 * @param elo_a Điểm Elo hiện tại của người chơi A.
 * @param elo_b Điểm Elo hiện tại của người chơi B.
 * @return Xác suất thắng kỳ vọng trong khoảng (0.0, 1.0).
 */
double rating_expected_score(int elo_a, int elo_b) {
    return 1.0 / (1.0 + pow(10.0, (double)(elo_b - elo_a) / 400.0));
}

/**
 * @brief Tính điểm Elo mới của hai người chơi sau ván đấu với hệ số K cố định.
 *
 * Dùng llround() để làm tròn về số nguyên gần nhất thay vì ép kiểu cắt phần thập phân
 * nhằm tránh làm sai lệch điểm tích lũy theo hướng thấp dần sau nhiều ván hòa/chênh ít.
 *
 * @param elo_white Elo hiện tại của bên Trắng.
 * @param elo_black Elo hiện tại của bên Đen.
 * @param white_score Kết quả của bên Trắng: 1.0 (thắng), 0.5 (hòa), 0.0 (thua).
 * @param k_factor Hệ số K cố định (mặc định 32 nếu truyền <= 0).
 * @param new_white Con trỏ nhận Elo mới của Trắng (có thể NULL).
 * @param new_black Con trỏ nhận Elo mới của Đen (có thể NULL).
 */
void rating_calc_elo(int elo_white, int elo_black, double white_score, int k_factor,
                     int *new_white, int *new_black) {
    /* Bước 1: Tính điểm kỳ vọng của Trắng và phần bù cho Đen (tổng E_w + E_b = 1). */
    int k = (k_factor > 0) ? k_factor : 32;
    double exp_w = rating_expected_score(elo_white, elo_black);
    double exp_b = 1.0 - exp_w;

    /* Bước 2: Cập nhật theo công thức R' = R + K * (S - E) và làm tròn gần nhất bằng llround(). */
    int next_w = (int)llround((double)elo_white + (double)k * (white_score - exp_w));
    int next_b = (int)llround((double)elo_black + (double)k * ((1.0 - white_score) - exp_b));

    /* Bước 3: Chặn dưới tại ELO_FLOOR để điểm không bao giờ rớt dưới ngưỡng sàn. */
    if (next_w < ELO_FLOOR) next_w = ELO_FLOOR;
    if (next_b < ELO_FLOOR) next_b = ELO_FLOOR;

    if (new_white) *new_white = next_w;
    if (new_black) *new_black = next_b;
}

/**
 * @brief Xác định hệ số K động dựa trên trình độ Elo hiện tại của người chơi.
 *
 * Phân tầng K động (32 / 24 / 16):
 *   - Elo < 1600      : K = 32 (người chơi mới/phổ thông, điểm biến động nhanh về đúng trình độ).
 *   - Elo 1600..1999  : K = 24 (trình độ khá, giảm dao động sau mỗi ván lẻ).
 *   - Elo >= 2000     : K = 16 (trình độ cao, giữ bảng xếp hạng ổn định trước nhiễu).
 *
 * @param elo Điểm Elo hiện tại của người chơi.
 * @return Hệ số K tương ứng (32, 24 hoặc 16).
 */
int rating_k_factor(int elo) {
    if (elo >= 2000) return 16;
    if (elo >= 1600) return 24;
    return 32;
}

/**
 * @brief Tính điểm Elo mới cho hai bên bằng hệ số K động độc lập của từng người chơi.
 *
 * Mỗi bên lấy K riêng qua rating_k_factor() và làm tròn gần nhất bằng llround()
 * để vừa hội tụ nhanh cho người chơi Elo thấp vừa ổn định cho người chơi Elo cao.
 *
 * @param elo_white Elo hiện tại của bên Trắng.
 * @param elo_black Elo hiện tại của bên Đen.
 * @param white_score Kết quả của bên Trắng: 1.0 (thắng), 0.5 (hòa), 0.0 (thua).
 * @param new_white Con trỏ nhận Elo mới của Trắng (có thể NULL).
 * @param new_black Con trỏ nhận Elo mới của Đen (có thể NULL).
 */
void rating_calc_elo_dynamic(int elo_white, int elo_black, double white_score,
                             int *new_white, int *new_black) {
    /* Bước 1: Chọn hệ số K động (32/24/16) riêng cho từng người chơi và tính điểm kỳ vọng. */
    int kw = rating_k_factor(elo_white);
    int kb = rating_k_factor(elo_black);
    double exp_w = rating_expected_score(elo_white, elo_black);
    double exp_b = 1.0 - exp_w;

    /* Bước 2: Cập nhật điểm mỗi bên rồi làm tròn về số nguyên gần nhất bằng llround(). */
    int next_w = (int)llround((double)elo_white + (double)kw * (white_score - exp_w));
    int next_b = (int)llround((double)elo_black + (double)kb * ((1.0 - white_score) - exp_b));

    /* Bước 3: Chặn dưới tại ELO_FLOOR và ghi kết quả ra con trỏ đích (nếu khác NULL). */
    if (next_w < ELO_FLOOR) next_w = ELO_FLOOR;
    if (next_b < ELO_FLOOR) next_b = ELO_FLOOR;

    if (new_white) *new_white = next_w;
    if (new_black) *new_black = next_b;
}

/**
 * @brief Ánh xạ điểm Elo sang tên bậc hạng trong 5 bậc (bronze -> master).
 *
 * Ngưỡng phân bậc:
 *   - bronze   : Elo < 1100
 *   - silver   : 1100 <= Elo < 1300
 *   - gold     : 1300 <= Elo < 1500
 *   - platinum : 1500 <= Elo < 1700
 *   - master   : Elo >= 1700
 *
 * @param elo Điểm Elo hiện tại.
 * @return Chuỗi tên bậc hạng ASCII cố định (không bao giờ NULL).
 */
const char *rating_tier_name(int elo) {
    if (elo >= 1700) return "master";
    if (elo >= 1500) return "platinum";
    if (elo >= 1300) return "gold";
    if (elo >= 1100) return "silver";
    return "bronze";
}

/**
 * @brief Tính cửa sổ chênh lệch Elo tối đa khi ghép trận tự động theo thời gian chờ.
 *
 * Mới vào hàng đợi chỉ ghép trong phạm vi 100 điểm để trận đấu cân bằng; cứ mỗi
 * 5 giây chờ cửa sổ mở rộng thêm 50 điểm và chặn trần ở 400 điểm để tránh chờ quá lâu
 * mà vẫn không ghép hai người chênh lệch quá lớn.
 *
 * @param wait_sec Số giây đã chờ trong hàng đợi (tự ép về 0 nếu âm).
 * @return Biên độ chênh lệch Elo tối đa trong đoạn [100, 400].
 */
int rating_match_window(int wait_sec) {
    if (wait_sec < 0) wait_sec = 0;
    int range = 100 + 50 * (wait_sec / 5);
    return (range > 400) ? 400 : range;
}
