/*
 * rating.h - Giao diện tính toán điểm Elo, bậc hạng và biên độ ghép trận
 *
 * Người phụ trách: Tạ Hoàng Việt
 * Mục đích module: cung cấp công thức xác suất thắng kỳ vọng Elo, hệ số K động
 *                  (32/24/16), quy đổi 5 bậc hạng (bronze -> master) và cửa sổ
 *                  chênh lệch Elo khi ghép trận tự động (100 -> 400).
 * Luồng xử lý chính: match.c gọi khi kết thúc ván để cập nhật Elo; matchmake.c
 *                    gọi rating_match_window() để mở rộng dần phạm vi tìm đối thủ.
 */

#ifndef CHESS_RATING_H
#define CHESS_RATING_H

#define ELO_DEFAULT 1200    /* Điểm Elo khởi tạo cho tài khoản mới */
#define ELO_FLOOR   100     /* Ngưỡng điểm Elo thấp nhất để tránh điểm bị âm hoặc quá nhỏ */

/**
 * @brief Tính xác suất thắng kỳ vọng của người chơi A trước đối thủ B.
 * @param elo_a Điểm Elo hiện tại của người chơi A.
 * @param elo_b Điểm Elo hiện tại của người chơi B.
 * @return Xác suất thắng kỳ vọng trong khoảng (0.0, 1.0).
 */
double rating_expected_score(int elo_a, int elo_b);

/**
 * @brief Tính điểm Elo mới của hai người chơi với hệ số K cố định.
 * @param elo_white Elo hiện tại của bên Trắng.
 * @param elo_black Elo hiện tại của bên Đen.
 * @param white_score Kết quả của Trắng: 1.0 (thắng), 0.5 (hòa), 0.0 (thua).
 * @param k_factor Hệ số K (nếu <= 0 sẽ dùng mặc định 32).
 * @param new_white Con trỏ nhận Elo mới của Trắng (có thể NULL).
 * @param new_black Con trỏ nhận Elo mới của Đen (có thể NULL).
 */
void rating_calc_elo(int elo_white, int elo_black, double white_score, int k_factor,
                     int *new_white, int *new_black);

/**
 * @brief Tính hệ số K động theo trình độ Elo (K=32 nếu <1600, K=24 nếu 1600..1999, K=16 nếu >=2000).
 * @param elo Điểm Elo hiện tại của người chơi.
 * @return Hệ số K tương ứng.
 */
int rating_k_factor(int elo);

/**
 * @brief Tính điểm Elo mới của hai người chơi bằng hệ số K động riêng cho từng bên.
 * @param elo_white Elo hiện tại của bên Trắng.
 * @param elo_black Elo hiện tại của bên Đen.
 * @param white_score Kết quả của Trắng: 1.0 (thắng), 0.5 (hòa), 0.0 (thua).
 * @param new_white Con trỏ nhận Elo mới của Trắng (có thể NULL).
 * @param new_black Con trỏ nhận Elo mới của Đen (có thể NULL).
 */
void rating_calc_elo_dynamic(int elo_white, int elo_black, double white_score,
                             int *new_white, int *new_black);

/**
 * @brief Quy đổi điểm Elo sang một trong 5 bậc hạng (bronze, silver, gold, platinum, master).
 * @param elo Điểm Elo hiện tại.
 * @return Chuỗi tên bậc hạng ASCII cố định (không bao giờ NULL).
 */
const char *rating_tier_name(int elo);

/**
 * @brief Tính biên độ chênh lệch Elo tối đa cho phép khi ghép trận theo thời gian chờ.
 * @param wait_sec Số giây đã chờ trong hàng đợi (giá trị âm sẽ được ép về 0).
 * @return Ngưỡng chênh lệch Elo tối đa từ 100 đến 400: min(400, 100 + 50 * (wait_sec / 5)).
 */
int rating_match_window(int wait_sec);

#endif
